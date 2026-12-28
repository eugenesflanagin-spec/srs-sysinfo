/* gui_gtk.c - srs-gui: native Linux GUI (plain C + GTK3).
 *
 * Main window (1.2, see "the main window" below): a header bar with search and menu, a sidebar
 * of categories, an Overview page with a health check and summary cards, and one page per
 * category with a plain-words summary on top of the same section panels.
 * Classic view (--gui-classic, Menu -> Classic view): laid out the way SIV64X is. Its main window
 * shows [overview] with SIV's button row; every SIV item (538, see sec.h / CHECKLIST.tsv) opens
 * as a panel with SIV's own sub-button row, and Menu lists them all.
 * Tool windows: Stress & Burnin (CPU / GPU), Benchmark, IPI Delay, Latency, Device ID Lookup, Find.
 * With command-line arguments the same binary runs the CLI ("SIV64X -save" style).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include "srs.h"
#include "lists.h"
#include "sec.h"
#include "burner.h"
#include "bench.h"
#include "bench_cachemem.h"
#include "x3d_cache.h"   /* 4.3 Task 33: Run on (x3d_read, x3d_run_choices) */
#include "bench_os.h"
#include "bench_compute.h"
#include "bench_work.h"
#include "bench_net.h"
#include "bench_gpu.h"
#include "bench_gpuburn.h"
#include "bench_gpucompare.h"
#include "power.h"
#include "gpu_top_gui.h"
#include "gpu_tune_gui.h"
#include "gpu_tune_quick_gui.h"
#include "explain_gui.h"
#include "cycler_gui.h"
#include "co_search_gui.h"   /* 4.0 chain A: the CO Search tab */
#include "co_run.h"          /* cor_active: one load at a time */
#include "memtest_gui.h"
#include "memtest.h"   /* mtest_active: one load at a time */
#include "load_gate.h"   /* lg_ask(LG_MEMTEST): another SRS's benchmark is asked about */
#include "cpu_tuning_gui.h"   /* 4.0: the CPU Tuning window */
#include "load_terms_gui.h"   /* the load test terms, shared read-only with chain D's Check this CO */
void cpw_shutdown(void) __attribute__((weak));   /* 4.0 D (cpw_gui.h): weak, so C's test builds without D's pages link */
int cpw_check_active(void) __attribute__((weak));   /* 4.0 D (cpw_gui.h): weak, as cpw_shutdown (C's test builds have no D pages) */
#include "cycler.h"   /* cc_active: one load at a time */
#include <glib-unix.h>   /* g_unix_signal_add: SIGTERM / SIGHUP / SIGINT end a Core Cycler run as Stop does */
#include "gpu_tune_run.h"   /* gtr_running: an SRS Burner search (the Core Cycler waits for it) */
#include "explain.h"
#include "mce_monitor.h"   /* 4.0.1: the Machine Checks item's journal reading (srs_mce_async) */
#include "reset_hist.h"    /* 4.2.1: the Reset history item's journal reading (srs_resets_async) */
#include "burner_search.h"
#include "gui_ir.h"
#include "ir.h"
#include "perf_autostart.h"   /* srs_spawn_bounded / srs_spawn_pumped */
#include "perf_tray.h"
#include "tblsort.h"
#include "perf_view.h"
#include "cuda_toolkit.h"
#include "runenv.h"
#include "sensor_log_gui.h"   /* 4.2.1: the Sensors tab's CSV sensor log */
#include "bootcheck_gui.h"   /* 4.3: Boot Check (its page, its Overview row, the no-window notification mode) */

#include <dlfcn.h>
#include <malloc.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <spawn.h>
#include <errno.h>
#include <pthread.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* optional hooks provided by sec_sensors.c (SIV's Zero and Hide buttons) */
void sensors_zero(void) __attribute__((weak));
void sensors_set_hide_unused(int on) __attribute__((weak));

static const char *const g_pal_light[C_NCOL] = { "#000000", "#3399FF", "#0000CC", "#9C0FB8", "#009999", "#FF8800", "#00A000", "#E00000", "#000000", "#808080" };
/* dark mode: same hues as SIV's palette, lifted so they read on a dark panel */
static const char *const g_pal_dark[C_NCOL] = { "#E6E6E6", "#5CB0FF", "#8FB4FF", "#D88CF0", "#3CD0D0", "#FFA64D", "#5AD65A", "#FF6B6B", "#E6E6E6", "#9A9A9A" };
static const char *const *g_pal = g_pal_light;
/* theme: 0 light (SIV classic), 1 dark, 2 follow the desktop */
enum { TH_LIGHT, TH_DARK, TH_SYSTEM };
static int g_theme = TH_LIGHT, g_dark, g_portal_scheme = -1, g_theme_set;
/* Menu -> Options -> Update interval: 0 = each panel's own rate, -1 = paused, else ms */
static int g_update_ms = 0;
static char g_env_theme[256];
static GDBusProxy *g_portal;
static void theme_apply(void);
static int text_size_key(GdkEventKey *ev);   /* 2.7: Text size keys */
static void on_text_size(GtkCheckMenuItem *mi, gpointer d);
/* Stress & Burnin window choices, kept in SRSDEF.ini: GPU Burnin on, its minutes, sync, back end (0 = Auto), FP64, limit, Until Stop */
static int g_tray_notice_off;   /* SRSDEF.ini "Tray Close Notice Off": the one-time close-to-tray notice was seen */
static int g_terms;   /* load test terms: the version agreed (SRSDEF.ini "Accepted Load Test Terms"), 0 = not yet */
static int g_hot_ok;  /* 2.4: stop limits over 100 °C accepted once (SRSDEF.ini "Accepted High Temperature Limits") */
static int g_sb_cpulimit = 90;   /* 2.4: the CPU stop limit is remembered too ("Stress CPU Limit") */
#define LIMIT_SAFE 100   /* stop limits up to this need no extra question */
#define LIMIT_MAX 110    /* the most either limit can be set to (GPU hotspot / junction critical on most cards) */
static int g_sb_gpu, g_sb_gpumin = 15, g_sb_sync = 1, g_sb_back, g_sb_prec, g_sb_limit = 100, g_sb_until, g_sb_gpuopts;
static int g_gc_large;   /* 4.1: GPU Compute's "Large matrices" drop-down: 0 off, 1 = 4096, 2 = 8192, 3 = auto (SRSDEF "GPU Compare Large Matrices") */
/* 2.7: the CPU load (BURN_WL_*) and the memory / sync / disk side loads, remembered too */
static int g_sb_load, g_sb_mem, g_sb_memmb = 256, g_sb_syncw, g_sb_disk, g_sb_diskmb = 1024, g_sb_sideopts;
static char g_sb_diskdir[512];
static char g_findcol[16] = "#FFFF00", g_ini[1100], g_host[256] = "localhost", g_image[64] = "srs-gui", g_gpucmd[512];
static int g_highlight = 1, g_hide_unused;
/* SIV lives in the Icon Tray: tray options (SRSDEF.ini) */
static int g_opt_tray = 1, g_opt_close_tray = 0, g_opt_min_tray = 1, g_opt_start_tray = 0;
/* Options > Redact identifiers in saved reports and copied text. 3.0 (owner): on by default. Every SRSDEF.ini that an
   earlier SRS wrote holds "Redact Reports=0" (all options are saved together), so the stored value only counts once
   "Redact Reports Default" (written by 3.0 on) is in the file too: the new default reaches existing settings once */
static int g_opt_redact = 1;
#define REDACT_DEFAULT_MARK 3
/* 2.7: Options > Text size (SRSDEF.ini "Text Size", percent): every text in SRS's windows, Ctrl + Plus / Minus / 0 */
static const int g_text_steps[] = { 50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200, 250, 300 };
#define TEXT_NSTEPS ((int)(sizeof g_text_steps / sizeof g_text_steps[0]))
static int g_text_pct = 100;
static int g_text_base_dpi;   /* the desktop's gtk-xft-dpi when SRS started (1024ths of a dot per inch) */
static int text_px(int px) { return (int)((double)px * g_text_pct / 100.0 + 0.5); }
static int g_opt_pmic = 0;
static int g_acpi_ok;           /* 2.4: ACPI method evaluation accepted ("Accepted ACPI Evaluation") */
static int g_opt_ec;            /* 2.4: Options > Read the embedded controller ("Read EC"; srs-root reads it) */     /* 2.4: Options > Read DIMM voltages (PMIC); srs-root reads SRSDEF.ini "Read DIMM PMIC" */
static int g_opt_classic = 0;  /* Options > Start in classic view (SRSDEF.ini "Classic View") */
static int g_classic_session;  /* this run started in the classic (SIV-style) main window */

#define TS_MAXBLK 16
static int g_opt_sort = 1;     /* Options > Sortable tables (SRSDEF.ini "Sortable Tables") */
/* 4.3: Options > Check each boot and tell me what changed (SRSDEF.ini "Boot Check At Login"): 1 / 0 as last set; -1 = not
   decided yet (bootcheck_login_default). The default is for NEW installs only (4.3 final review A4): g_bc_fresh = this is
   one, i.e. there was no SRSDEF.ini when SRS started, or it holds "Boot Check At Login=-1" (how a new install that has not
   decided yet is remembered: settings_save and bootcheck_login_default write it). An SRSDEF.ini without the key is an
   install from before 4.3: off, decided, and told once on the Boot Check page (g_opt_bc_hint, SRSDEF.ini "Boot Check Login
   Hint": 1 = show "Check at login is off." with its button, 0 = answered or closed; -1 = absent, never shown) */
static int g_opt_bootcheck = -1, g_bc_fresh, g_opt_bc_hint = -1;
/* 4.3 Task 33: the Run on choice of the CPU Benchmark / Cache & Memory pages (SRSDEF.ini "Benchmark Run On" / "Cache Memory
   Run On": all / ccd0 / ccd1); "" = never chosen (the whole CPU), and settings_save leaves the key out */
static char g_runon_bench[8], g_runon_cm[8];

typedef enum { W_SECTION, W_IDLOOKUP, W_FIND, W_BURN, W_BENCH, W_HOME, W_CYCLER, W_COSEARCH, W_MEMTEST } wkind;   /* W_CYCLER: the Core Cycler tab (cycler_gui.c); W_COSEARCH (4.0 A): the CO Search tab (co_search_gui.c); W_MEMTEST (4.0 B): the Memory Test tab (memtest_gui.c) */
enum { BK_BENCH, BK_IPI, BK_LAT, BK_PI, BK_CRYPTO, BK_PRIME, BK_CACHEMEM, BK_STORAGE, BK_OSLAT, BK_COMPUTE, BK_WORK, BK_NET, BK_GPU, BK_GPUBURN, BK_GPUCOMPARE, BK_LAST = BK_GPUCOMPARE };
/* BK_GPUBURN stays for its result file and guide item: since 2.3.1 GPU Burnin is part of the Stress & Burnin window (W_BURN) */
/* --gui-open / menu / launcher names of the 2.2 benchmark windows (the older ones are listed where they are used) */
static int bench_tool_sub(const char *t)
{
    if (!strcmp(t, "oslatency")) return BK_OSLAT;
    if (!strcmp(t, "compute")) return BK_COMPUTE;
    if (!strcmp(t, "work")) return BK_WORK;
    if (!strcmp(t, "netbench")) return BK_NET;
    if (!strcmp(t, "gpubench")) return BK_GPU;
    if (!strcmp(t, "gpuburn")) return BK_GPUBURN;
    if (!strcmp(t, "gpucompare")) return BK_GPUCOMPARE;
    return -1;
}

typedef struct swin {
    wkind kind;
    char id[160];
    int is_main, sub;                     /* sub: W_BURN always 0 (one Stress & Burnin window); W_BENCH BK_* */
    int embedded, shown, paused, cat;     /* a panel shown as a tab in the main window (not its own window) */
    int rendered;                         /* embedded: drawn at least once (static items are not redrawn on every show) */
    GtkWidget *page;                      /* embedded: the tab's page widget */
    GtkWidget *win, *view, *plot;
    GtkTextBuffer *buf;
    GtkTextBuffer *scratch;  /* live refresh is drawn here, then only changed lines are copied over */
    guint commit_id;
    guint timer;
    int own_ms;              /* the panel's own refresh period (0 = static) */
    /* id lookup */
    GtkWidget *l_id, *l_mode, *l_modelbl, *l_pci, *l_usb;
    int l_state;
    /* find */
    GtkWidget *f_pat, *f_icase, *f_fixed, *f_hl, *f_max, *f_report;
    srs_findres fr;
    int have_fr, fr_rc, busy, curmatch;
    char fr_pattern[512], fr_err[1400];
    GPtrArray *marks;
    /* burn */
    GtkWidget *b_time, *b_hours, *b_cool, *b_cycles, *b_limit, *b_same, *b_gpu, *b_gpucmd, *b_start, *b_stop;
    GtkWidget *b_cpuon, *b_timed, *b_until, *b_timedrow, *b_cpurow, *b_selall, *b_deselall;   /* Stress & Burnin: the CPU part */
    GtkWidget *b_gb, *b_gbrow, *b_gbtime, *b_gbsync;   /* the built-in GPU Burnin: on, its options, minutes, sync to the CPU time */
    GtkWidget *b_load, *b_side, *b_mem, *b_memmb, *b_sync, *b_disk, *b_diskmb, *b_diskdir;   /* 2.7: CPU load, side loads */
    char gb_arg[18][720], gb_live[700];                /* its command line (srs-gui --gpu-burn-child ...) and live-status file */
    const char *gb_argv[19];
    int gb_used;                                       /* this window started a built-in GPU Burnin: show its live page / result */
    GtkWidget *b_cpu[BURN_MAXCPU];
    int nb_cpu;
    double hist[4][600];
    int nhist;
    burn_status st;
    /* bench */
    GtkWidget *bm_mode, *bm_secs, *bm_run, *bm_cpus, *bm_rounds, *bm_max, *bm_status;
    GtkWidget *bm_digits, *bm_algo, *bm_threads, *bm_limit, *bm_stop, *bm_superpi;
    GtkWidget *st_dir, *st_dirbox, *st_size, *st_profile, *st_usb, *st_info;
    GtkWidget *st_mode, *st_size_l, *st_secs_l;   /* 4.2: Test (0 read / write speed, 1 SLC cache size) and the labels it greys out */
    GtkWidget *cp_isa, *cp_single;
    GtkWidget *bm_runall;  /* Run All (Everyday Work, GPU Compute comparison): every test / back end ticked, then Run */
    GtkWidget *bm_runon;   /* 4.3 Run on (CPU Benchmark, Cache & Memory; two-CCD AMD chips only, else NULL): runon_ccd[i] per entry */
    int runon_ccd[4], runon_n;
    GtkWidget *allcores;   /* All Cores (Ma_x) toggle (benchmark threads / Stress CPU threads): this run only, the page's own values come back */
    GtkWidget *wk_grp[WK_NGROUP], *wk_lib[WK_NLIB], *wk_row;
    GtkWidget *nt_local, *nt_inet, *nt_ipv, *nt_info;
    GtkWidget *gp_dev, *gp_mem;   /* GPU windows: device list (filled when opened), GPU benchmark buffer size */
    GtkWidget *gb_back, *gb_prec, *gb_limit, *gb_info;   /* GPU Burnin: back end, precision, temperature limit, what is installed */
    GtkWidget *gc_back[GB_N];                  /* GPU Compute comparison: back ends to compare */
    GtkWidget *gc_large;                       /* 4.1: its "Large matrices" drop-down (g_gc_large) */
    int gp_filled;
    struct swin **avw;    /* the same for the "which GPU back ends are installed" check of the GPU windows */
    struct swin **jobw;   /* the running worker job's pointer to this window: cleared when the window closes, so a job
                             that ends later never touches a new window that got the same memory */
    char gp_pci[GPU_MAXDEV][16];   /* GPU Burnin: PCI address of each listed (Vulkan) device, "" when the driver does not say */
    int running;
    volatile int *cancelp;   /* the running job's cancel flag (SRS Pi, Prime sieve) */
    double run_t0;
    /* 4.3 Task 33b (benchmark pages): the last run's result op by op with its colours, and its result name
       ("cachemem", "storage-slc"): shown again when the Storage page switches back to it */
    GArray *bm_rec;
    char bm_rec_name[32];
    /* sortable tables (main-window tabs, 2.2): the last render op by op, replayed in the chosen order */
    GArray *rec;
    char *plain;             /* the text in the item's own order: what Copy copies, so it stays as before */
    int nblk, blk_line[TS_MAXBLK], blk_cols[TS_MAXBLK], sort_col[TS_MAXBLK], sort_dir[TS_MAXBLK];
    char *blk_head[TS_MAXBLK];   /* header cells, tab-separated (tooltips) */
    GtkWidget *reset_btn;
    /* main-window tab (2.2): a temporary tab is not kept in the page's tab list */
    int temp;
    GtkWidget *tablbl, *tabtxt;
    int absent;     /* IR Blaster tab: no dongle plugged in, the tab is greyed */
    guint hot_id;   /* Stress & Burnin: the pending "over 100 °C?" check (2.4) */
    GtkWidget *tool;   /* 3.0: the SRS Burner tab's Try a setting page (gpu_tune_gui.c) */
    int modded;        /* 3.0: the card is "Modified from stock": an orange dot on the tab's label */
    int copy_wait;     /* 3.1: Copy was pressed while Problems and errors' report was still being read: copy when it ends */
    GtkWidget *stack;  /* 3.1: the Problems and errors tab's two pages (Problems, Report) */
    int show_all;      /* 4.3: the Where Interrupts Land tab's Show all: the item is drawn with its argument "all" */
} swin;

static GPtrArray *g_wins;
static swin *g_main;
static swin *g_classic;   /* the classic main window when it was opened from the new one */
static int g_home_open;   /* the new main window exists */

static void open_item(const char *id);   /* new main window: show the item's page, else a classic panel */
static void open_explain(void);          /* 3.1: Explain an error... - Problems and errors, the Explain a line box */
static void open_expert_vrm(void);   /* 3.0: the expert VRM page in the tab open_item raised */
static void home_open(int as_main);
static void home_refresh_data(void);
static int item_retired(const char *id);
static int home_key(swin *w, GdkEventKey *ev);
static void home_destroyed(swin *w);
static void open_main(int as_main);

static swin *open_section(const char *id);
static void open_guide(swin *w);
static void render(swin *w);
static void open_tool(wkind k, int sub);
/* tool tabs of the new main window (2.3.1) */
static int tool_inline_ok(void);
static int home_close_guard(GtkWidget *win);
static int srs_quit_ok(void);
static void tray_close_notice(void);
static int tool_open_tab(wkind k, int sub, int preset);
static struct swin *bench_running_tab(void);
static int tool_leave_guard(struct swin *t, const char *where);
static void item_title(const char *id, char *out, size_t n);
static void home_go(int cat);
static struct swin *tab_add_at(int cat, const char *id, int select, int temp, int pos);
static void tabs_options(GtkWidget *menu);   /* gui_tabs.inc */
static void lineup_menu(GtkWidget *m);
static int scan_empty_main(void);
static void empty_scan(int force);
/* Options > Check daily for items with nothing to show (SRSDEF.ini "Check Empty Items"): off unless the user turns it on */
static int g_opt_autoscan;

/* ======================================================================
 * GTK text backend for srs_out
 * ====================================================================== */
typedef struct {
    swin *w; GtkTextBuffer *buf; GtkTextIter end; const char *tabtag;
    /* 2.3.1: every block of tab stops gets columns as wide as their longest cell (at least the item's own stops, at most
       COL_CAP); a longer cell ends in "..." and keeps its full text for Copy and the tooltip (tag "trunc<n>", data "full") */
    int n, px[32], maxw[33], col, cell_off, cell_bold, cell_mono, nblk, ntrunc;
    char tagname[24];
} gctx;

/* (re)colour a buffer's palette tags for the current theme; find highlight keeps dark text in dark mode */
static void theme_tags(GtkTextBuffer *b)
{
    GtkTextTagTable *tt = gtk_text_buffer_get_tag_table(b);
    GtkTextTag *t;
    char n[8];
    int i;
    for (i = 0; i < C_NCOL; i++) {
        snprintf(n, sizeof n, "c%d", i);
        if ((t = gtk_text_tag_table_lookup(tt, n))) g_object_set(t, "foreground", g_pal[i], NULL);
    }
    if ((t = gtk_text_tag_table_lookup(tt, "hl"))) {
        if (g_dark) g_object_set(t, "foreground", "#000000", NULL);
        else g_object_set(t, "foreground-set", FALSE, NULL);
    }
}

static void ensure_tags(GtkTextBuffer *b)
{
    GtkTextTagTable *tt = gtk_text_buffer_get_tag_table(b);
    char n[8];
    int i;
    if (gtk_text_tag_table_lookup(tt, "c1")) return;
    for (i = 0; i < C_NCOL; i++) {
        snprintf(n, sizeof n, "c%d", i);
        gtk_text_buffer_create_tag(b, n, "foreground", g_pal[i], NULL);
    }
    gtk_text_buffer_create_tag(b, "b", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(b, "m", "family", "Courier New", NULL);
    gtk_text_buffer_create_tag(b, "hl", "background", g_findcol, NULL);
    gtk_text_buffer_create_tag(b, "sorthdr", "underline", PANGO_UNDERLINE_SINGLE, NULL);
    theme_tags(b);
}

#define COL_GAP 14    /* pixels between a column's longest cell and the next column */
#define COL_CAP 380   /* the widest a column gets; a longer cell is cut with "..." */

/* set a tag's tab stops (pixels) */
static void tag_set_tabs(GtkTextTag *t, const int *px, int n)
{
    PangoTabArray *ta = pango_tab_array_new(n ? n : 1, TRUE);
    int i;
    for (i = 0; i < n; i++) pango_tab_array_set_tab(ta, i, PANGO_TAB_LEFT, px[i]);
    g_object_set(t, "tabs", ta, NULL);
    pango_tab_array_free(ta);
}

/* the pixel width of a cell's text in the view's font */
static int cell_px(GtkWidget *view, const char *t, int bold, int mono)
{
    PangoLayout *l = gtk_widget_create_pango_layout(view, t);
    PangoAttrList *a = pango_attr_list_new();
    int w = 0;
    if (bold) pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    if (mono) pango_attr_list_insert(a, pango_attr_family_new("Monospace"));
    pango_layout_set_attributes(l, a);
    pango_layout_get_pixel_size(l, &w, NULL);
    pango_attr_list_unref(a);
    g_object_unref(l);
    return w;
}

/* a cell ends (at a tab, bounded = 1, or at the end of the line): measure it, cut it with "..." when it is wider than
   its column may get, and widen the block's tab stops when it is wider than its column is */
static void cell_end(gctx *g, int bounded)
{
    GtkTextIter a;
    char *t;
    int w, lim, i, st[32], changed = 0;
    static int fixed = -1;   /* tests: SRS_TEST_FIXED_COLS=1 = the fixed tab stops of 2.3.0 (to compare) */
    if (fixed < 0) fixed = getenv("SRS_TEST_FIXED_COLS") != NULL;
    /* only a cell followed by a tab can push the next column: the last cell of a row (and a line without tabs) never counts */
    if (fixed || !bounded || !g->n || !g->w || !g->w->view || g->col >= g->n) return;
    gtk_text_buffer_get_iter_at_offset(g->buf, &a, g->cell_off);
    t = gtk_text_buffer_get_text(g->buf, &a, &g->end, FALSE);
    if (!*t) { g_free(t); return; }
    w = cell_px(g->w->view, t, g->cell_bold, g->cell_mono);
    if (bounded && g->col < g->n) {
        int own = g->px[g->col] - (g->col ? g->px[g->col - 1] : 0);
        lim = (own > COL_CAP ? own : COL_CAP) - COL_GAP;
        if (w > lim) {   /* the longest prefix that fits with "..." */
            glong nc = g_utf8_strlen(t, -1), lo = 0, hi = nc;
            GtkTextIter cut;
            GSList *tags, *l;
            char tn[24];
            GtkTextTag *tr;
            while (lo < hi) {
                glong mid = (lo + hi + 1) / 2;
                char *pre = g_utf8_substring(t, 0, mid), *x = g_strconcat(pre, "\u2026", NULL);
                if (cell_px(g->w->view, x, g->cell_bold, g->cell_mono) <= lim) lo = mid; else hi = mid - 1;
                g_free(pre);
                g_free(x);
            }
            gtk_text_buffer_get_iter_at_offset(g->buf, &cut, g->cell_off + (int)lo);
            tags = gtk_text_iter_get_tags(&cut);
            gtk_text_buffer_delete(g->buf, &cut, &g->end);
            gtk_text_buffer_get_end_iter(g->buf, &g->end);
            gtk_text_buffer_insert(g->buf, &g->end, "\u2026", -1);
            gtk_text_buffer_get_iter_at_offset(g->buf, &cut, g->cell_off + (int)lo);
            for (l = tags; l; l = l->next) gtk_text_buffer_apply_tag(g->buf, l->data, &cut, &g->end);
            g_slist_free(tags);
            snprintf(tn, sizeof tn, "trunc%d", g->ntrunc++);
            if (!(tr = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(g->buf), tn))) tr = gtk_text_buffer_create_tag(g->buf, tn, NULL);
            g_object_set_data_full(G_OBJECT(tr), "full", g_strdup(t), g_free);
            gtk_text_buffer_get_iter_at_offset(g->buf, &a, g->cell_off);
            gtk_text_buffer_apply_tag(g->buf, tr, &a, &g->end);
            w = lim;
        }
    }
    g_free(t);
    if (g->col < g->n && w > g->maxw[g->col]) { g->maxw[g->col] = w; changed = 1; }
    if (!changed) return;
    for (i = 0; i < g->n; i++) {
        int own = g->px[i] - (i ? g->px[i - 1] : 0), need = g->maxw[i] + COL_GAP;
        st[i] = (i ? st[i - 1] : 0) + (need > own ? need : own);
    }
    tag_set_tabs(gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(g->buf), g->tagname), st, g->n);
}

static char *clean(const char *s, gssize len)
{
    char *v = g_utf8_make_valid(s, len), *o = v, *i;
    for (i = v; *i; i++)
        if ((unsigned char)*i >= 0x20 || *i == '\t' || *i == '\n') *o++ = *i;
    *o = 0;
    return v;
}

static void ins(gctx *g, int col, int bold, int mono, int hl, const char *s, gssize len)
{
    char cn[8], *c = clean(s, len);
    GtkTextIter start;
    GtkTextBuffer *b = g->buf;
    int off = gtk_text_iter_get_offset(&g->end);
    snprintf(cn, sizeof cn, "c%d", col >= 0 && col < C_NCOL ? col : C_BLACK);
    gtk_text_buffer_insert(b, &g->end, c, -1);
    gtk_text_buffer_get_iter_at_offset(b, &start, off);
    gtk_text_buffer_apply_tag_by_name(b, cn, &start, &g->end);
    if (bold) gtk_text_buffer_apply_tag_by_name(b, "b", &start, &g->end);
    if (mono) gtk_text_buffer_apply_tag_by_name(b, "m", &start, &g->end);
    if (hl) gtk_text_buffer_apply_tag_by_name(b, "hl", &start, &g->end);
    if (g->tabtag) gtk_text_buffer_apply_tag_by_name(b, g->tabtag, &start, &g->end);
    if (*c && *c != '\t' && *c != '\n') { g->cell_bold |= bold; g->cell_mono |= mono; }
    g_free(c);
}
static void cell_next(gctx *g)
{
    g->cell_off = gtk_text_iter_get_offset(&g->end);
    g->cell_bold = g->cell_mono = 0;
}

static void gx_tab(srs_out *o);
static void gx_par(srs_out *o);
/* text with tabs or line ends in it (raw command output): those are cells and lines too, so the columns are sized right */
static void gx_text(srs_out *o, int c, int b, int m, const char *s)
{
    const char *p = s;
    if (!((gctx *)o->ctx)->n || !strpbrk(s, "\t\n")) { ins(o->ctx, c, b, m, 0, s, -1); return; }
    while (*p) {
        size_t k = strcspn(p, "\t\n");
        if (k) ins(o->ctx, c, b, m, 0, p, (gssize)k);
        if (!p[k]) break;
        if (p[k] == '\t') gx_tab(o); else gx_par(o);
        p += k + 1;
    }
}
static void gx_tab(srs_out *o)
{
    gctx *g = o->ctx;
    if (g->n && g->col >= g->n && g->n < 32) {   /* a row with more cells than the item gave stops for: one more column */
        g->px[g->n] = g->px[g->n - 1] + 80;
        g->maxw[g->n] = 0;
        g->n++;
    }
    cell_end(g, 1);
    ins(g, C_BLACK, 0, 0, 0, "\t", -1);
    g->col++;
    cell_next(g);
}
static void gx_par(srs_out *o) { gctx *g = o->ctx; cell_end(g, 0); ins(g, C_BLACK, 0, 0, 0, "\n", -1); g->col = 0; cell_next(g); }
/* a new block of tab stops: its own tag ("atabs<k>", the k-th block of this view's output), widened by cell_end */
static void gx_tabs(srs_out *o, const int *px, int n)
{
    gctx *g = o->ctx;
    GtkTextTag *t;
    int k;
    if (n > 32) n = 32;
    g->n = n;
    for (k = 0; k < n; k++) g->px[k] = text_px(px[k]);   /* 2.7: the columns grow and shrink with the text */
    memset(g->maxw, 0, sizeof g->maxw);
    snprintf(g->tagname, sizeof g->tagname, "atabs%d", g->nblk++);
    if (!(t = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(g->buf), g->tagname)))
        t = gtk_text_buffer_create_tag(g->buf, g->tagname, NULL);
    tag_set_tabs(t, g->px, n);
    g->tabtag = g->tagname;
}

static void out_setup(swin *w, srs_out *o, gctx *g, const char *arg, GtkTextBuffer *target)
{
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(target, &s, &e);
    gtk_text_buffer_delete(target, &s, &e);
    memset(g, 0, sizeof *g);
    g->w = w;
    g->buf = target;
    gtk_text_buffer_get_end_iter(target, &g->end);
    memset(o, 0, sizeof *o);
    o->text = gx_text; o->tab = gx_tab; o->par = gx_par; o->tabs = gx_tabs;
    o->ctx = g;
    o->gui = 1;
    o->arg = arg;
}

/* Draw straight into the visible buffer (one-off output: Find, ID lookup, benchmarks). */
static void out_begin(swin *w, srs_out *o, gctx *g, const char *arg) { out_setup(w, o, g, arg, w->buf); }

/* Split a buffer's text into lines (caller frees with g_strfreev). */
static char **buf_lines(GtkTextBuffer *b, int *n)
{
    GtkTextIter s, e;
    char *t, **v;
    gtk_text_buffer_get_bounds(b, &s, &e);
    t = gtk_text_buffer_get_text(b, &s, &e, FALSE);
    v = g_strsplit(t, "\n", -1);
    g_free(t);
    *n = (int)g_strv_length(v);
    return v;
}

static void line_iter(GtkTextBuffer *b, GtkTextIter *it, int line, int nlines)
{
    if (line >= nlines) gtk_text_buffer_get_end_iter(b, it);
    else gtk_text_buffer_get_iter_at_line(b, it, line);
}

/* Replace visible lines [va, vb) with scratch lines [sa, sb), text and tags. */
static void swap_lines(GtkTextBuffer *v, int va, int vb, int nv, GtkTextBuffer *sc, int sa, int sb, int ns)
{
    GtkTextIter a, b, c, d;
    line_iter(v, &a, va, nv);
    line_iter(v, &b, vb, nv);
    gtk_text_buffer_delete(v, &a, &b);
    line_iter(sc, &c, sa, ns);
    line_iter(sc, &d, sb, ns);
    {
        /* insert the text, then give it exactly the scratch copy's tags: text inserted next to
           tagged text can pick up its neighbour's colour, and a second colour tag wins over the
           right one (a re-sorted or refreshed line came out grey) */
        int off = gtk_text_iter_get_offset(&a), so = gtk_text_iter_get_offset(&c);
        GtkTextIter x, y, it = c;
        char *t = gtk_text_buffer_get_text(sc, &c, &d, FALSE);
        gtk_text_buffer_insert(v, &a, t, -1);
        g_free(t);
        gtk_text_buffer_get_iter_at_offset(v, &x, off);
        gtk_text_buffer_remove_all_tags(v, &x, &a);
        while (gtk_text_iter_compare(&it, &d) < 0) {
            GtkTextIter nx = it;
            GSList *tags, *l;
            if (!gtk_text_iter_forward_to_tag_toggle(&nx, NULL) || gtk_text_iter_compare(&nx, &d) > 0) nx = d;
            tags = gtk_text_iter_get_tags(&it);
            gtk_text_buffer_get_iter_at_offset(v, &x, off + gtk_text_iter_get_offset(&it) - so);
            gtk_text_buffer_get_iter_at_offset(v, &y, off + gtk_text_iter_get_offset(&nx) - so);
            for (l = tags; l; l = l->next) gtk_text_buffer_apply_tag(v, l->data, &x, &y);
            g_slist_free(tags);
            if (gtk_text_iter_equal(&nx, &it)) break;
            it = nx;
        }
    }
}

/* Copy only what changed from the scratch buffer to the visible one, so a live
 * refresh doesn't clear and re-lay-out the whole view (that was the flicker). */
static gboolean commit_idle(gpointer data)
{
    swin *w = data;
    char **vl, **sl;
    int nv, ns, p = 0, q = 0, i;
    w->commit_id = 0;
    if (!w->scratch || !w->buf) return G_SOURCE_REMOVE;
    vl = buf_lines(w->buf, &nv);
    sl = buf_lines(w->scratch, &ns);
    while (p < nv && p < ns && !strcmp(vl[p], sl[p])) p++;
    if (p == nv && p == ns) goto done; /* nothing changed: no redraw at all */
    while (q < nv - p && q < ns - p && !strcmp(vl[nv - 1 - q], sl[ns - 1 - q])) q++;
    if (nv - p - q == ns - p - q) {
        /* same shape: replace changed lines one at a time, bottom up so line numbers hold */
        for (i = nv - q - 1; i >= p; i--)
            if (strcmp(vl[i], sl[i])) swap_lines(w->buf, i, i + 1, nv, w->scratch, i, i + 1, ns);
    } else {
        swap_lines(w->buf, p, nv - q, nv, w->scratch, p, ns - q, ns);
    }
done:
    g_strfreev(vl);
    g_strfreev(sl);
    return G_SOURCE_REMOVE;
}

/* Draw a live refresh off screen; the diff is applied just before GTK paints. */
static void out_begin_live(swin *w, srs_out *o, gctx *g, const char *arg)
{
    if (!w->scratch) w->scratch = gtk_text_buffer_new(gtk_text_buffer_get_tag_table(w->buf));
    out_setup(w, o, g, arg, w->scratch);
    if (!w->commit_id) w->commit_id = g_idle_add_full(G_PRIORITY_HIGH_IDLE, commit_idle, w, NULL);
}

/* ======================================================================
 * sortable tables (2.2). A main-window tab records its item's output op by op, finds the tables
 * in it (a row of C_LABEL headings followed by rows on the same tab stops), and replays the ops
 * with the rows of each table in the order the user picked by clicking a heading. The text view,
 * its colours, Find, double-click lookup and the live refresh stay as they were; Copy copies the
 * item's own order (w->plain), so it is the same text as before. Save never goes through here.
 * ====================================================================== */
enum { RO_TEXT, RO_TAB, RO_PAR, RO_TABS };
typedef struct { int kind, c, b, m, n; char *s; int px[32]; } rop;

static void rop_clear(gpointer p) { g_free(((rop *)p)->s); }
static GArray *rec_new(void)
{
    GArray *a = g_array_new(FALSE, TRUE, sizeof(rop));
    g_array_set_clear_func(a, rop_clear);
    return a;
}
static void rc_text(srs_out *o, int c, int b, int m, const char *s) { rop r = { RO_TEXT, c, b, m, 0, g_strdup(s), { 0 } }; g_array_append_val((GArray *)o->ctx, r); }
static void rc_tab(srs_out *o) { rop r = { RO_TAB, 0, 0, 0, 0, NULL, { 0 } }; g_array_append_val((GArray *)o->ctx, r); }
static void rc_par(srs_out *o) { rop r = { RO_PAR, 0, 0, 0, 0, NULL, { 0 } }; g_array_append_val((GArray *)o->ctx, r); }
static void rc_tabs(srs_out *o, const int *px, int n)
{
    rop r = { RO_TABS, 0, 0, 0, n < 0 ? 0 : n > 32 ? 32 : n, NULL, { 0 } };
    memcpy(r.px, px, (size_t)r.n * sizeof(int));
    g_array_append_val((GArray *)o->ctx, r);
}

typedef struct {
    guint a, e;            /* ops [a, e): the row's ops, e = its RO_PAR (or the end) */
    int ncell, nl, alllabel, nonempty, tabsig;
    GPtrArray *cells;      /* cell texts */
} trow;

typedef struct { int first, last, idx; const char *key; int dir; } tgroup;   /* rows [first, last] */
static int tgroup_cmp(const void *x, const void *y)
{
    const tgroup *a = x, *b = y;
    int ma = ts_missing(a->key), mb = ts_missing(b->key), r;
    if (ma != mb) return ma - mb;   /* empty and "-" stay last both ways */
    r = ma ? 0 : ts_cmp(a->key, b->key) * a->dir;
    return r ? r : a->idx - b->idx;   /* stable */
}

static void replay_op(srs_out *o, const rop *r)
{
    switch (r->kind) {
    case RO_TEXT: o->text(o, r->c, r->b, r->m, r->s); break;
    case RO_TAB: o->tab(o); break;
    case RO_PAR: o->par(o); break;
    default: o->tabs(o, r->px, r->n); break;
    }
}

/* split the recorded ops into rows of cells */
static GArray *rec_rows(GArray *rec)
{
    GArray *rows = g_array_new(FALSE, TRUE, sizeof(trow));
    trow cur = { 0 };
    GString *cell = g_string_new(NULL);
    int sig = 0, cellcol = -1;
    guint i;
    cur.cells = g_ptr_array_new_with_free_func(g_free);
    cur.alllabel = 1;
    for (i = 0; i <= rec->len; i++) {
        rop *r = i < rec->len ? &g_array_index(rec, rop, i) : NULL;
        if (!r || r->kind == RO_TAB || r->kind == RO_PAR) {
            char *t = g_strstrip(g_string_free(cell, FALSE));
            if (*t) { cur.nonempty++; if (cellcol != C_LABEL) cur.alllabel = 0; }
            g_ptr_array_add(cur.cells, t);
            cell = g_string_new(NULL);
            cellcol = -1;
            cur.ncell++;
        }
        if (!r || r->kind == RO_PAR) {
            cur.e = i;
            cur.tabsig = sig;
            g_array_append_val(rows, cur);
            memset(&cur, 0, sizeof cur);
            cur.a = i + 1;
            cur.alllabel = 1;
            cur.cells = g_ptr_array_new_with_free_func(g_free);
            if (!r) break;
            continue;
        }
        if (r->kind == RO_TEXT) {
            if (strchr(r->s, '\n')) cur.nl = 1;
            if (cellcol < 0 && *r->s && strspn(r->s, " ") != strlen(r->s)) cellcol = r->c;
            g_string_append(cell, r->s);
        } else if (r->kind == RO_TABS) {
            int k;
            sig = 17;
            for (k = 0; k < r->n; k++) sig = sig * 31 + r->px[k];
            if (!sig) sig = 1;
        }
    }
    g_string_free(cell, TRUE);
    if (cur.cells) g_ptr_array_free(cur.cells, TRUE);
    return rows;
}

static void rows_free(GArray *rows)
{
    guint i;
    for (i = 0; i < rows->len; i++) g_ptr_array_free(g_array_index(rows, trow, i).cells, TRUE);
    g_array_free(rows, TRUE);
}

static int row_is_head(const trow *r) { return !r->nl && r->ncell >= 2 && r->nonempty >= 2 && r->alllabel; }

/* Replay w->rec into the tab's view with each table in its chosen order. */

static void tbl_replay(swin *w)
{
    GArray *rows;
    srs_out o;
    gctx g;
    GString *plain = g_string_new(NULL);
    int blk_first[TS_MAXBLK], blk_data[TS_MAXBLK], blk_end[TS_MAXBLK], nb = 0, line = 0, b;
    guint i, j;
    if (!w->rec) return;
    rows = rec_rows(w->rec);
    /* find the tables: heading row, optional blank row, then >= 2 rows on the same tab stops */
    for (i = 0; i < rows->len && nb < TS_MAXBLK; i++) {
        trow *h = &g_array_index(rows, trow, i);
        guint d, k;
        int groups = 0;
        if (!row_is_head(h)) continue;
        d = i + 1;
        if (d < rows->len && g_array_index(rows, trow, d).ncell == 1 && !*(char *)g_ptr_array_index(g_array_index(rows, trow, d).cells, 0)) d++;
        for (k = d; k < rows->len; k++) {
            trow *r = &g_array_index(rows, trow, k);
            const char *c0 = g_ptr_array_index(r->cells, 0);
            if (r->nl || r->ncell < 2 || r->tabsig != h->tabsig || row_is_head(r) || !r->nonempty) break;
            if (*c0 || !groups) groups++;
        }
        if (groups < 2) continue;
        blk_first[nb] = (int)i;
        blk_data[nb] = (int)d;
        blk_end[nb] = (int)k;
        nb++;
        i = k - 1;
    }
    /* a different table shape than last time (another item state): forget the sort */
    if (nb != w->nblk) for (b = 0; b < TS_MAXBLK; b++) w->sort_dir[b] = 0;
    for (b = 0; b < w->nblk; b++) { g_free(w->blk_head[b]); w->blk_head[b] = NULL; }
    w->nblk = nb;

    out_begin_live(w, &o, &g, NULL);
    b = 0;
    for (i = 0; i < rows->len; i++) {
        trow *r = &g_array_index(rows, trow, i);
        int inblk = b < nb && (int)i == blk_first[b];
        if (inblk) {
            /* the heading, with an arrow after the sorted column */
            int cellno = 0, sc = w->sort_dir[b] ? w->sort_col[b] : -1;
            GString *hd = g_string_new(NULL);
            for (j = 0; j < r->cells->len; j++) { if (j) g_string_append_c(hd, '\t'); g_string_append(hd, g_ptr_array_index(r->cells, j)); }
            w->blk_head[b] = g_string_free(hd, FALSE);
            w->blk_cols[b] = r->ncell;
            w->blk_line[b] = line;
            for (j = r->a; j <= r->e && j < w->rec->len; j++) {
                rop *x = &g_array_index(w->rec, rop, j);
                if ((x->kind == RO_TAB || x->kind == RO_PAR) && cellno == sc)
                    o.text(&o, C_LABEL, 1, 0, w->sort_dir[b] > 0 ? " ▲" : " ▼");
                if (x->kind == RO_TAB) cellno++;
                replay_op(&o, x);
            }
            line++;
            /* the rows between the heading and the data (a blank line), then the data in order */
            for (j = i + 1; (int)j < blk_data[b]; j++) {
                trow *y = &g_array_index(rows, trow, j);
                guint q;
                for (q = y->a; q <= y->e && q < w->rec->len; q++) replay_op(&o, &g_array_index(w->rec, rop, q));
                line++;
            }
            {
                int n = blk_end[b] - blk_data[b], ng = 0, k;
                tgroup *gv = g_new0(tgroup, n);
                for (k = blk_data[b]; k < blk_end[b]; k++) {
                    trow *y = &g_array_index(rows, trow, k);
                    const char *c0 = g_ptr_array_index(y->cells, 0);
                    if (*c0 || !ng) {
                        gv[ng].first = k;
                        gv[ng].idx = ng;
                        gv[ng].dir = w->sort_dir[b] < 0 ? -1 : 1;
                        gv[ng].key = w->sort_dir[b] && w->sort_col[b] < (int)y->cells->len ? g_ptr_array_index(y->cells, w->sort_col[b]) : "";
                        ng++;
                    }
                    gv[ng - 1].last = k;
                }
                if (w->sort_dir[b]) qsort(gv, (size_t)ng, sizeof *gv, tgroup_cmp);
                for (k = 0; k < ng; k++) {
                    int rr;
                    for (rr = gv[k].first; rr <= gv[k].last; rr++) {
                        trow *y = &g_array_index(rows, trow, rr);
                        guint q;
                        for (q = y->a; q <= y->e && q < w->rec->len; q++) replay_op(&o, &g_array_index(w->rec, rop, q));
                        line++;
                    }
                }
                g_free(gv);
            }
            i = (guint)blk_end[b] - 1;
            b++;
            continue;
        }
        for (j = r->a; j <= r->e && j < w->rec->len; j++) {
            rop *x = &g_array_index(w->rec, rop, j);
            replay_op(&o, x);
            if (x->kind == RO_TEXT) { const char *p; for (p = x->s; (p = strchr(p, '\n')); p++) line++; }
        }
        if (r->e < w->rec->len) line++;
    }
    /* underline the headings so they look clickable */
    for (b = 0; b < nb; b++) {
        GtkTextIter s0, e0;
        gtk_text_buffer_get_iter_at_line(g.buf, &s0, w->blk_line[b]);
        e0 = s0;
        gtk_text_iter_forward_to_line_end(&e0);
        {   /* each heading's text, not the gaps between them */
            GtkTextIter a0 = s0, c0;
            while (gtk_text_iter_compare(&a0, &e0) < 0) {
                while (gtk_text_iter_compare(&a0, &e0) < 0 && (gtk_text_iter_get_char(&a0) == '\t' || gtk_text_iter_get_char(&a0) == ' '))
                    gtk_text_iter_forward_char(&a0);
                c0 = a0;
                while (gtk_text_iter_compare(&c0, &e0) < 0 && gtk_text_iter_get_char(&c0) != '\t') gtk_text_iter_forward_char(&c0);
                if (gtk_text_iter_compare(&a0, &c0) < 0) gtk_text_buffer_apply_tag_by_name(g.buf, "sorthdr", &a0, &c0);
                a0 = c0;
            }
        }
    }
    /* Copy: the item's own order, exactly as the view had it before sorting existed */
    for (i = 0; i < w->rec->len; i++) {
        rop *x = &g_array_index(w->rec, rop, i);
        if (x->kind == RO_TEXT) { char *c = clean(x->s, -1); g_string_append(plain, c); g_free(c); }
        else if (x->kind == RO_TAB) g_string_append_c(plain, '\t');
        else if (x->kind == RO_PAR) g_string_append_c(plain, '\n');
    }
    g_free(w->plain);
    w->plain = g_string_free(plain, FALSE);
    rows_free(rows);
    if (w->reset_btn) {
        int sorted = 0;
        for (b = 0; b < nb; b++) sorted |= w->sort_dir[b] != 0;
        gtk_widget_set_visible(w->reset_btn, nb > 0);
        gtk_widget_set_sensitive(w->reset_btn, sorted);
    }
    gtk_widget_set_has_tooltip(w->view, TRUE);   /* also the full text of cells cut with "..." */
}

/* the table heading under a point of the view: block index and column, -1 if none */
static int tbl_hit(swin *w, int x, int y, int *colp)
{
    GtkTextIter it, ls;
    int bx, by, line, b;
    char *t;
    if (!w->nblk || !w->view) return -1;
    gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(w->view), GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
    gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(w->view), &it, bx, by);
    line = gtk_text_iter_get_line(&it);
    for (b = 0; b < w->nblk; b++) if (w->blk_line[b] == line) break;
    if (b == w->nblk) return -1;
    {   /* below the last line the iter snaps to it: make sure the point is on the heading's row */
        GdkRectangle r;
        gtk_text_view_get_iter_location(GTK_TEXT_VIEW(w->view), &it, &r);
        if (by < r.y || by > r.y + r.height) return -1;
    }
    ls = it;
    gtk_text_iter_set_line_offset(&ls, 0);
    t = gtk_text_buffer_get_text(w->buf, &ls, &it, FALSE);
    {
        int col = 0;
        const char *p;
        for (p = t; *p; p++) col += *p == '\t';
        if (col >= w->blk_cols[b]) col = w->blk_cols[b] - 1;
        *colp = col;
    }
    g_free(t);
    return b;
}

static const char *tbl_head_name(swin *w, int b, int col, char *out, size_t n)
{
    const char *p = w->blk_head[b] ? w->blk_head[b] : "";
    int k;
    for (k = 0; k < col && p; k++) { p = strchr(p, '\t'); if (p) p++; }
    snprintf(out, n, "%.*s", p ? (int)strcspn(p, "\t") : 0, p ? p : "");
    return out;
}

static void tbl_click(swin *w, int b, int col)
{
    char name[120];
    if (!*tbl_head_name(w, b, col, name, sizeof name)) return;   /* no heading over this column */
    if (w->sort_dir[b] && w->sort_col[b] == col) w->sort_dir[b] = -w->sort_dir[b];
    else { w->sort_col[b] = col; w->sort_dir[b] = 1; }
    tbl_replay(w);
}

static void tbl_reset(swin *w)
{
    int b;
    for (b = 0; b < TS_MAXBLK; b++) w->sort_dir[b] = 0;
    if (w->rec) tbl_replay(w);
}

static gboolean on_view_motion(GtkWidget *v, GdkEventMotion *ev, gpointer d)
{
    static GdkCursor *cur[2];   /* made once (one display), not on every mouse move */
    swin *w = d;
    int col, hit;
    GdkWindow *win = gtk_text_view_get_window(GTK_TEXT_VIEW(v), GTK_TEXT_WINDOW_TEXT);
    if (!w->embedded || !win) return FALSE;
    hit = tbl_hit(w, (int)ev->x, (int)ev->y, &col) >= 0;
    if (!cur[hit]) cur[hit] = gdk_cursor_new_from_name(gtk_widget_get_display(v), hit ? "pointer" : "text");
    if (gdk_window_get_cursor(win) != cur[hit]) gdk_window_set_cursor(win, cur[hit]);
    return FALSE;
}

static gboolean on_view_tooltip(GtkWidget *v, int x, int y, gboolean kb, GtkTooltip *tip, gpointer d)
{
    swin *w = d;
    int col, b;
    char name[120], s[500];
    (void)v;
    if (!kb && w->view) {   /* a cell cut with "...": its full text */
        GtkTextIter it;
        int bx, by;
        GSList *tags, *l;
        const char *full = NULL;
        gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(w->view), GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
        if (gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(w->view), &it, bx, by)) {
            tags = gtk_text_iter_get_tags(&it);
            for (l = tags; l && !full; l = l->next) {
                char *n = NULL;
                g_object_get(l->data, "name", &n, NULL);
                if (n && !strncmp(n, "trunc", 5)) full = g_object_get_data(G_OBJECT(l->data), "full");
                g_free(n);
            }
            g_slist_free(tags);
            if (full) { gtk_tooltip_set_text(tip, full); return TRUE; }
        }
    }
    if (kb || (b = tbl_hit(w, x, y, &col)) < 0 || !*tbl_head_name(w, b, col, name, sizeof name)) return FALSE;
    snprintf(s, sizeof s, "Click to sort by %s: smallest or A first (▲), click again for largest or Z first (▼).\n"
             "Numbers sort by value with their units (MB / GB, MHz, °C, RPM, %%), dates by date.\n"
             "Reset view puts the item's own order back.", name);
    gtk_tooltip_set_text(tip, s);
    return TRUE;
}

/* ======================================================================
 * settings (SIV keeps SIVDEF.txt; Linux: ~/.config/srs/SRSDEF.ini)
 * ====================================================================== */
static void settings_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char *dir = g_build_filename(g_get_user_config_dir(), "srs", NULL);
    snprintf(g_ini, sizeof g_ini, "%s/SRSDEF.ini", dir);
    g_free(dir);
    {   /* 4.3 final review A4: a new install = no SRSDEF.ini before this start (read here, before anything can save one) */
        static int seen;
        if (!seen) { seen = 1; g_bc_fresh = !g_file_test(g_ini, G_FILE_TEST_EXISTS); }
    }
    if (g_key_file_load_from_file(kf, g_ini, G_KEY_FILE_KEEP_COMMENTS, NULL)) {
        char *c = g_key_file_get_string(kf, "SRSDEF", "Colour Find Text", NULL);
        char *gc = g_key_file_get_string(kf, "SRSDEF", "GPU Load Command", NULL);
        GError *e = NULL;
        int h = g_key_file_get_integer(kf, "SRSDEF", "Highlight Matches", &e);
        if (c && strlen(c) == 6) snprintf(g_findcol, sizeof g_findcol, "#%s", c);
        if (!e) g_highlight = h; else g_error_free(e);
        if (gc) snprintf(g_gpucmd, sizeof g_gpucmd, "%s", gc);
        {   /* Stress & Burnin (2.3.1) */
            static const char *const keys[] = { "Stress GPU Burnin", "Stress GPU Minutes", "Stress GPU Sync", "Stress GPU Backend",
                                                "Stress GPU Precision", "Stress GPU Limit", "Stress Until Stop", "Stress GPU Options Open",
                                                "Accepted Load Test Terms", "Tray Close Notice Off", "Accepted High Temperature Limits",
                                                "Stress CPU Limit", "Stress CPU Load", "Stress Memory Workers", "Stress Memory MB",
                                                "Stress Sync Workers", "Stress Disk Workers", "Stress Disk MB", "Stress Side Loads Open" };
            int *vars[] = { &g_sb_gpu, &g_sb_gpumin, &g_sb_sync, &g_sb_back, &g_sb_prec, &g_sb_limit, &g_sb_until, &g_sb_gpuopts, &g_terms,
                            &g_tray_notice_off, &g_hot_ok, &g_sb_cpulimit, &g_sb_load, &g_sb_mem, &g_sb_memmb, &g_sb_syncw,
                            &g_sb_disk, &g_sb_diskmb, &g_sb_sideopts };
            int k;
            char *dd = g_key_file_get_string(kf, "SRSDEF", "Stress Disk Folder", NULL);
            if (dd) { snprintf(g_sb_diskdir, sizeof g_sb_diskdir, "%s", dd); g_free(dd); }
            for (k = 0; k < 19; k++) {
                GError *e4 = NULL;
                int v = g_key_file_get_integer(kf, "SRSDEF", keys[k], &e4);
                if (!e4) *vars[k] = v; else g_error_free(e4);
            }
            /* a limit over 100 °C without the yes (an older or hand-edited SRSDEF.ini) goes back to 100 */
            if (g_sb_cpulimit < 50 || g_sb_cpulimit > LIMIT_MAX) g_sb_cpulimit = 90;
            if (g_sb_load < 0 || g_sb_load >= BURN_NWL) g_sb_load = BURN_WL_WHETSTONE;
            if (g_sb_mem < 0 || g_sb_mem > 32) g_sb_mem = 0;
            if (g_sb_memmb < 16 || g_sb_memmb > BURN_MEM_MB_MAX) g_sb_memmb = 256;
            if (g_sb_syncw < 0 || g_sb_syncw > 16) g_sb_syncw = 0;
            if (g_sb_disk < 0 || g_sb_disk > 16) g_sb_disk = 0;
            if (g_sb_diskmb < 16 || g_sb_diskmb > BURN_DISK_MB_MAX) g_sb_diskmb = 1024;
            if (g_sb_limit < 50 || g_sb_limit > LIMIT_MAX) g_sb_limit = 100;
            if (!g_hot_ok) { if (g_sb_cpulimit > LIMIT_SAFE) g_sb_cpulimit = LIMIT_SAFE; if (g_sb_limit > LIMIT_SAFE) g_sb_limit = LIMIT_SAFE; }
        }
        {   /* 4.1 */
            GError *eg = NULL;
            int v = g_key_file_get_integer(kf, "SRSDEF", "GPU Compare Large Matrices", &eg);
            if (!eg) g_gc_large = v >= 0 && v <= 3 ? v : 0; else g_error_free(eg);
        }
        {
            GError *e3 = NULL;
            int u = g_key_file_get_integer(kf, "SRSDEF", "Update Interval", &e3);
            if (!e3) g_update_ms = u < -1 ? 0 : u; else g_error_free(e3);
        }
        {
            GError *et = NULL;
            int ts = g_key_file_get_integer(kf, "SRSDEF", "Text Size", &et);
            if (!et) {   /* a hand-edited value snaps to the nearest step of the Text size menu */
                int k, best = 100;
                if (ts >= 50 && ts <= 300)
                    for (k = 0; k < TEXT_NSTEPS; k++) if (abs(g_text_steps[k] - ts) < abs(best - ts)) best = g_text_steps[k];
                g_text_pct = best;
            } else g_error_free(et);
        }
        {
            char *th = g_key_file_get_string(kf, "SRSDEF", "Theme", NULL);
            if (th) { g_theme = !g_ascii_strcasecmp(th, "Dark") ? TH_DARK : !g_ascii_strcasecmp(th, "System") ? TH_SYSTEM : TH_LIGHT; g_theme_set = 1; }
            g_free(th);
        }
        {
            static const char *const keys[] = { "Tray Icon", "Close To Tray", "Minimize To Tray", "Start In Tray", "Redact Reports", "Classic View", "Sortable Tables",
                                                "Read DIMM PMIC", "Accepted ACPI Evaluation", "Read EC" };
            int *vars[] = { &g_opt_tray, &g_opt_close_tray, &g_opt_min_tray, &g_opt_start_tray, &g_opt_redact, &g_opt_classic, &g_opt_sort, &g_opt_pmic,
                            &g_acpi_ok, &g_opt_ec };
            int k;
            for (k = 0; k < 10; k++) {
                GError *e2 = NULL;
                int v = g_key_file_get_integer(kf, "SRSDEF", keys[k], &e2);
                if (!e2) *vars[k] = v; else g_error_free(e2);
            }
            {   /* an SRSDEF.ini from before 3.0: its "Redact Reports=0" was never a choice for 3.0's default */
                GError *e2 = NULL;
                int m = g_key_file_get_integer(kf, "SRSDEF", "Redact Reports Default", &e2);
                if (e2 || m < REDACT_DEFAULT_MARK) g_opt_redact = 1;
                if (e2) g_error_free(e2);
            }
        }
        {   /* 4.3 */
            GError *eb = NULL;
            int v = g_key_file_get_integer(kf, "SRSDEF", "Boot Check At Login", &eb);
            if (eb) g_error_free(eb);
            else if (v < 0) g_bc_fresh = 2;   /* a new install that has not decided yet (2: the file says so already) */
            else g_opt_bootcheck = v != 0;
            eb = NULL;
            v = g_key_file_get_integer(kf, "SRSDEF", "Boot Check Login Hint", &eb);
            if (!eb) g_opt_bc_hint = v != 0; else g_error_free(eb);
        }
        {   /* 4.3 Task 33: Run on, per page (all / ccd0 / ccd1; anything else: never chosen) */
            static const char *const rk[] = { "Benchmark Run On", "Cache Memory Run On" };
            char *rv[] = { g_runon_bench, g_runon_cm };
            int k;
            for (k = 0; k < 2; k++) {
                char *r = g_key_file_get_string(kf, "SRSDEF", rk[k], NULL);
                if (r && (!strcmp(r, "all") || !strcmp(r, "ccd0") || !strcmp(r, "ccd1"))) snprintf(rv[k], sizeof g_runon_bench, "%s", r);
                g_free(r);
            }
        }
        memtest_settings_load(kf);   /* 4.0: [Memory Test] Profile, Recent TM5 1 .. 10 */
        g_free(c);
        g_free(gc);
    }
    g_key_file_free(kf);
}

static void settings_save(void)
{
    GKeyFile *kf = g_key_file_new();
    char *dir = g_path_get_dirname(g_ini);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    g_key_file_load_from_file(kf, g_ini, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_string(kf, "SRSDEF", "Colour Find Text", g_findcol + 1);
    g_key_file_set_integer(kf, "SRSDEF", "Highlight Matches", g_highlight);
    g_key_file_set_string(kf, "SRSDEF", "Font Name", "Tahoma");
    g_key_file_set_string(kf, "SRSDEF", "GPU Load Command", g_gpucmd);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Burnin", g_sb_gpu);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Minutes", g_sb_gpumin);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Sync", g_sb_sync);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Backend", g_sb_back);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Precision", g_sb_prec);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Limit", g_sb_limit);
    g_key_file_set_integer(kf, "SRSDEF", "GPU Compare Large Matrices", g_gc_large);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Until Stop", g_sb_until);
    g_key_file_set_integer(kf, "SRSDEF", "Stress GPU Options Open", g_sb_gpuopts);
    g_key_file_set_integer(kf, "SRSDEF", "Accepted Load Test Terms", g_terms);
    g_key_file_set_integer(kf, "SRSDEF", "Tray Close Notice Off", g_tray_notice_off);
    g_key_file_set_integer(kf, "SRSDEF", "Accepted High Temperature Limits", g_hot_ok);
    g_key_file_set_integer(kf, "SRSDEF", "Stress CPU Limit", g_sb_cpulimit);
    g_key_file_set_integer(kf, "SRSDEF", "Stress CPU Load", g_sb_load);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Memory Workers", g_sb_mem);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Memory MB", g_sb_memmb);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Sync Workers", g_sb_syncw);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Disk Workers", g_sb_disk);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Disk MB", g_sb_diskmb);
    g_key_file_set_string(kf, "SRSDEF", "Stress Disk Folder", g_sb_diskdir);
    g_key_file_set_integer(kf, "SRSDEF", "Stress Side Loads Open", g_sb_sideopts);
    g_key_file_set_integer(kf, "SRSDEF", "Tray Icon", g_opt_tray);
    g_key_file_set_integer(kf, "SRSDEF", "Close To Tray", g_opt_close_tray);
    g_key_file_set_integer(kf, "SRSDEF", "Minimize To Tray", g_opt_min_tray);
    g_key_file_set_integer(kf, "SRSDEF", "Start In Tray", g_opt_start_tray);
    g_key_file_set_integer(kf, "SRSDEF", "Redact Reports", g_opt_redact);
    g_key_file_set_integer(kf, "SRSDEF", "Redact Reports Default", REDACT_DEFAULT_MARK);
    g_key_file_set_integer(kf, "SRSDEF", "Read DIMM PMIC", g_opt_pmic);
    g_key_file_set_integer(kf, "SRSDEF", "Accepted ACPI Evaluation", g_acpi_ok);
    g_key_file_set_integer(kf, "SRSDEF", "Read EC", g_opt_ec);
    g_key_file_set_integer(kf, "SRSDEF", "Classic View", g_opt_classic);
    g_key_file_set_integer(kf, "SRSDEF", "Sortable Tables", g_opt_sort);
    g_key_file_set_string(kf, "SRSDEF", "Theme", g_theme == TH_DARK ? "Dark" : g_theme == TH_SYSTEM ? "System" : "Light");
    g_key_file_set_integer(kf, "SRSDEF", "Text Size", g_text_pct);
    g_key_file_set_integer(kf, "SRSDEF", "Update Interval", g_update_ms);
    /* 4.3: absent until decided - but a new install that has not decided yet is remembered as -1 (see g_bc_fresh) */
    if (g_opt_bootcheck >= 0 || g_bc_fresh) g_key_file_set_integer(kf, "SRSDEF", "Boot Check At Login", g_opt_bootcheck >= 0 ? g_opt_bootcheck : -1);
    if (g_opt_bc_hint >= 0) g_key_file_set_integer(kf, "SRSDEF", "Boot Check Login Hint", g_opt_bc_hint);
    if (g_runon_bench[0]) g_key_file_set_string(kf, "SRSDEF", "Benchmark Run On", g_runon_bench);   /* 4.3 Task 33: absent until chosen */
    if (g_runon_cm[0]) g_key_file_set_string(kf, "SRSDEF", "Cache Memory Run On", g_runon_cm);
    memtest_settings_save(kf);   /* 4.0: [Memory Test] */
    g_key_file_save_to_file(kf, g_ini, NULL);
    g_key_file_free(kf);
}

/* ======================================================================
 * Load test terms (2.3.1): asked once before the first stress test or benchmark, "I Agree" / "I Disagree";
 * SRSDEF.ini "Accepted Load Test Terms" = the version agreed (0 = not yet / withdrawn). Bump TERMS_VER when the
 * text changes in substance, so everybody is asked again. Options > Load test terms... reads them again.
 * ====================================================================== */
#define TERMS_VER 1
static const char g_terms_head[] = "Stress tests and benchmarks: use at your own risk";
static const char g_terms_text[] =
    "Stress tests and benchmarks push the processor, the graphics card, the memory, the drives and the power supply "
    "to their limits. That can bring out faults and cause crashes, freezes, lost or damaged data, or overheating - "
    "more so with an overclock or undervolt. Save your work and close other programs first.\n\n"
    "SRS is provided as is, WITHOUT ANY WARRANTY, as its licence (the GNU General Public License) says. The authors "
    "are not responsible for any damage, data loss or other harm that comes from using these tools.\n\n"
    "This is a plain-English summary, not legal advice; the licence text is what counts.";
static const char g_terms_ask[] = "\n\nDo you agree to use the stress tests and benchmarks on these terms? Nothing starts until you agree.";
const char *srs_load_terms_head(void) { return g_terms_head; }
const char *srs_load_terms_text(void) { return g_terms_text; }
int srs_load_terms_ok(void) { return g_terms >= TERMS_VER; }
/* 1 = agreed. from_menu: Options entry - "I Disagree" withdraws an earlier yes */
static int terms_dialog(GtkWindow *parent, int from_menu)
{
    const char *t = getenv("SRS_TEST_TERMS_ANSWER");   /* tests: answer without a click (agree / disagree) */
    int r;
    if (t && *t) {
        fprintf(stderr, "SRS-TEST: load test terms dialog shown\n");
        r = !strcmp(t, "agree") ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_REJECT;
    } else {
        GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", g_terms_head);
        gtk_window_set_title(GTK_WINDOW(d), "Load test terms");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s%s%s", g_terms_text, g_terms_ask,
            from_menu ? (g_terms >= TERMS_VER ? "\n\nYou agreed earlier. I Disagree withdraws it: the Start and Run buttons ask again."
                                              : "\n\nYou have not agreed yet.") : "");
        gtk_dialog_add_buttons(GTK_DIALOG(d), "I _Disagree", GTK_RESPONSE_REJECT, "I _Agree", GTK_RESPONSE_ACCEPT, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_REJECT);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
    }
    if (r == GTK_RESPONSE_ACCEPT) { g_terms = TERMS_VER; settings_save(); return 1; }
    if (r == GTK_RESPONSE_REJECT && (from_menu || g_terms)) { g_terms = 0; settings_save(); }
    return 0;
}
/* before any Start / Run: 1 = go on */
static int terms_ok(GtkWindow *parent) { return g_terms >= TERMS_VER || terms_dialog(parent, 0); }

/* 2.4: a stop limit over 100 °C (up to 110) is asked about once, Yes / No; No keeps 100. */
static int hot_dialog(GtkWindow *parent, const char *part, int val)
{
    const char *t = getenv("SRS_TEST_HOT_ANSWER");   /* tests: yes / no without a click */
    int r;
    if (t && *t) {
        fprintf(stderr, "SRS-TEST: high temperature limit question shown (%s %d)\n", part, val);
        r = !strcmp(t, "yes") ? GTK_RESPONSE_YES : GTK_RESPONSE_NO;
    } else {
        GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                              "Stop limits over %d °C: at your own risk", LIMIT_SAFE);
        gtk_window_set_title(GTK_WINDOW(d), "Temperature Limit");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "You set the %s stop limit to %d °C. Above %d °C the stress test keeps running where many processors and graphics "
            "cards are already at or near their own maximum (often 89-110 °C): the chip then slows itself down, and with poor "
            "cooling, worn-out thermal paste or an overclock, a fault becomes more likely. The chip's own protection stays on; "
            "SRS never changes clocks, voltages or fans.\n\n"
            "Do you accept the risk of stop limits up to %d °C? You are asked only once (both the CPU and the GPU limit); "
            "No sets the limit back to %d °C.", part, val, LIMIT_SAFE, LIMIT_MAX, LIMIT_SAFE);
        gtk_dialog_add_buttons(GTK_DIALOG(d), "_No", GTK_RESPONSE_NO, "_Yes, I accept the risk", GTK_RESPONSE_YES, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
    }
    if (r == GTK_RESPONSE_YES) { g_hot_ok = 1; settings_save(); return 1; }
    return 0;
}
static gboolean on_terms_link(GtkLabel *l, const char *uri, gpointer d)
{
    GtkWidget *top = gtk_widget_get_toplevel(GTK_WIDGET(l));
    (void)uri; (void)d;
    terms_dialog(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, 1);
    return TRUE;
}
/* the short notice under every stress test and benchmark's controls */
static void terms_notice(GtkWidget *box)
{
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), "<small>Use at your own risk - SRS comes without any warranty, and its authors are not responsible "
                                       "for any damage. <a href=\"terms\">Terms...</a></small>");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    g_signal_connect(l, "activate-link", G_CALLBACK(on_terms_link), NULL);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}
/* 2.3.1: the first time the window's close button only hides SRS to the tray (Options > Close to tray), say so once */
static void tray_close_notice(void)
{
    GtkWidget *d, *cb;
    if (g_tray_notice_off) return;
    if (getenv("SRS_TEST_TRAY_NOTICE")) { fprintf(stderr, "SRS-TEST: tray close notice shown\n"); g_tray_notice_off = 1; settings_save(); return; }
    d = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "SRS is still running in the tray");
    gtk_window_set_title(GTK_WINDOW(d), "SRS System Information");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Closing the window only hid it (Options > Close to tray is on). "
        "Click the tray icon to show SRS again; to quit, right-click the icon and choose Quit SRS, or use Menu > Quit (Ctrl+Q).");
    cb = gtk_check_button_new_with_mnemonic("_Don't show this again");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cb), TRUE);
    gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))), cb, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    gtk_dialog_run(GTK_DIALOG(d));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(cb))) { g_tray_notice_off = 1; settings_save(); }
    gtk_widget_destroy(d);
}
static void on_terms_menu(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; terms_dialog(g_main ? GTK_WINDOW(g_main->win) : NULL, 1); }
static gboolean terms_open_idle(gpointer d) { (void)d; on_terms_menu(NULL, NULL); return G_SOURCE_REMOVE; }

/* ======================================================================
 * 4.2 C: Report a Problem... (Menu, the About tab, the classic About panel): a short dialog with the two hints, then the
 * GitHub issue-form chooser in the web browser. Nothing is sent and nothing is added to the address (srs.h)
 * ====================================================================== */
enum { RP_COPY = 1, RP_OPEN = 2 };
static const char *g_rp_answers;   /* tests (SRS_TESTING=1): SRS_TEST_REPORT_ANSWER, what is left of it */
static GtkWidget *rp_label(const char *text)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 70);
    return l;
}
/* tests: the dialog's texts and buttons on standard error */
static void rp_dump_labels(GtkWidget *w)
{
    if (GTK_IS_LABEL(w)) { fprintf(stderr, "SRS-TEST: report dialog: text=%s\n", gtk_label_get_text(GTK_LABEL(w))); return; }
    if (GTK_IS_BUTTON(w)) return;
    if (GTK_IS_CONTAINER(w)) {
        GList *k = gtk_container_get_children(GTK_CONTAINER(w)), *l;
        for (l = k; l; l = l->next) rp_dump_labels(l->data);
        g_list_free(k);
    }
}
static gboolean rp_test_answer(gpointer d)
{
    GtkDialog *dlg = d;
    GtkWidget *area = gtk_dialog_get_action_area(dlg);
    GList *k = gtk_container_get_children(GTK_CONTAINER(area)), *l;
    GString *b = g_string_new(NULL);
    const char *def = "-";
    char a[16];
    size_t n = strcspn(g_rp_answers, ",");
    snprintf(a, sizeof a, "%.*s", (int)n, g_rp_answers);
    g_rp_answers += n + (g_rp_answers[n] == ',');
    fprintf(stderr, "SRS-TEST: report dialog: title=%s\n", gtk_window_get_title(GTK_WINDOW(dlg)));
    rp_dump_labels(gtk_dialog_get_content_area(dlg));
    for (l = k; l; l = l->next)
        if (GTK_IS_BUTTON(l->data)) {
            g_string_append_printf(b, "%s%s", b->len ? "|" : "", gtk_button_get_label(l->data));
            if (gtk_widget_has_default(l->data)) def = gtk_button_get_label(l->data);
        }
    fprintf(stderr, "SRS-TEST: report dialog: buttons=%s default=%s\n", b->str, def);
    g_string_free(b, TRUE);
    g_list_free(k);
    gtk_dialog_response(dlg, !strcmp(a, "copy") ? RP_COPY : !strcmp(a, "open") ? RP_OPEN : GTK_RESPONSE_CANCEL);
    return G_SOURCE_REMOVE;
}
static void report_problem(GtkWindow *parent)
{
    char ver[400], line[480], msg[1200];
    GtkWidget *d, *box, *h, *st;
    const char *tm = getenv("SRS_TESTING");
    int testing = tm && !strcmp(tm, "1"), r;
    if (testing && getenv("SRS_TEST_REPORT_ANSWER")) g_rp_answers = getenv("SRS_TEST_REPORT_ANSWER");
    srs_version_line(ver, sizeof ver);
    d = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(d), "Report a Problem - SRS");
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(d), parent);
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    box = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_set_spacing(GTK_BOX(box), 8);
    h = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(h), "<b>Report a problem on GitHub</b>");
    gtk_label_set_xalign(GTK_LABEL(h), 0);
    gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), rp_label("This opens the page on GitHub where you choose a form: a bug, a wrong hardware value, or an "
                                              "explanation for a log line. Sending it needs a free GitHub account. SRS sends nothing itself: "
                                              "only what you type or paste into the form leaves this PC."), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), rp_label(SRS_REPORT_HINT), FALSE, FALSE, 0);
    snprintf(line, sizeof line, "Your SRS version: %s", ver);
    h = rp_label(line);
    gtk_label_set_selectable(GTK_LABEL(h), TRUE);
    gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 0);
    st = rp_label("");
    gtk_style_context_add_class(gtk_widget_get_style_context(st), "dim-label");
    gtk_box_pack_start(GTK_BOX(box), st, FALSE, FALSE, 0);
    /* MNEMONIC-MENU: report-problem-dialog */
    gtk_widget_set_tooltip_text(gtk_dialog_add_button(GTK_DIALOG(d), "Copy _version", RP_COPY),
                                "Put the version line on the clipboard, to paste into the form's \"SRS version\" box");
    gtk_dialog_add_button(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL);
    gtk_widget_set_tooltip_text(gtk_dialog_add_button(GTK_DIALOG(d), "_Open the report form", RP_OPEN),
                                "Open " SRS_ISSUES_URL " in your web browser");
    /* MNEMONIC-END */
    gtk_dialog_set_default_response(GTK_DIALOG(d), RP_OPEN);
    gtk_widget_show_all(d);
    for (;;) {
        if (testing && g_rp_answers) g_timeout_add(300, rp_test_answer, d);   /* tests: answered without a click */
        r = gtk_dialog_run(GTK_DIALOG(d));
        if (r != RP_COPY) break;
        {   /* Copy version: the dialog stays open */
            GtkClipboard *cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
            gtk_clipboard_set_text(cb, ver, -1);
            gtk_clipboard_store(cb);
            gtk_label_set_text(GTK_LABEL(st), "Copied: the version line is on the clipboard.");
            if (testing) {
                char *c = gtk_clipboard_wait_for_text(cb);
                fprintf(stderr, "SRS-TEST: report dialog: answer copy -> clipboard=%s\n", c ? c : "(empty)");
                g_free(c);
            }
        }
    }
    gtk_widget_destroy(d);
    if (r != RP_OPEN || srs_open_url(SRS_ISSUES_URL, msg, sizeof msg)) return;
    if (testing) { fprintf(stderr, "SRS-TEST: report: not opened: %s\n", msg); return; }
    {
        GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", "The report form could not be opened");
        gtk_window_set_title(GTK_WINDOW(m), "Report a Problem - SRS");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", msg);
        {   /* the address can be selected and copied */
            GList *k = gtk_container_get_children(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(m)))), *l;
            for (l = k; l; l = l->next) if (GTK_IS_LABEL(l->data)) gtk_label_set_selectable(l->data, TRUE);
            g_list_free(k);
        }
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
}

/* ======================================================================
 * SIV button rows (transcribed from SIV64X's panels; "Windows" -> "Linux")
 * ====================================================================== */
typedef struct { const char *label, *target; } btn;

#define B(l, t) { l, t }
static const btn row_main[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("_Sensors", "sensors"), B("_USB Bus", "usb-bus"), B("_Processors", "processors"), B("_Volumes", "volumes"),
    B("_Adapters", "adapters"), B("_PCI Bus", "pci-bus"), B("A_bout", "about"), B("_Help", "help"), B("Me_nu", "!menu"), B(NULL, NULL) };
static const btn row_windows[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("_Sensors", "sensors"), B("_USB Bus", "usb-bus"), B("_Processors", "processors"), B("_Volumes", "volumes"),
    B("_PCI Bus", "pci-bus"), B("ALL _Dev", "all-dev"), B("_Graphics", "graphics"), B(NULL, NULL) };
static const btn row_machine[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("_DIMMs", "dimms"), B("_Status", "dimm-status"), B("_USB Bus", "usb-bus"), B("_Volumes", "volumes"),
    B("_PCI Bus", "pci-bus"), B("ALL D_ev", "all-dev"), B(NULL, NULL) };
static const btn row_sensors[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Zero", "!zero"), B("_Linux", "windows"),
    B("_Sensors", "sensors"), B("S_tatus", "hw-status"), B("C_ooling", "cooling"), B("_Power", "power"),
    B("_Volumes", "volumes"), B("_Hide", "!hide"), B(NULL, NULL) };
static const btn row_usb[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("L_ink Devices", "link-devices"), B("_USB Bus", "usb-bus"), B("USB _Disks", "usb-disks"), B("_HID Bus", "hid-bus"),
    B("_PCI Bus", "pci-bus"), B("USB _Info", "usb-info"), B(NULL, NULL) };
static const btn row_processors[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Processors", "processors"),
    B("_Features", "features"), B("_Hypervisor", "hypervisor"), B("_Groups", "group"), B("CPU-_0", "processor:0"),
    B("CPU-_1", "processor:1"), B("CPU-_4", "processor:4"), B("CPU-_8", "processor:8"), B("Cache-0", "cache:0"),
    B("Cache-1", "cache:1"), B("Cache-2", "cache:2"), B("Cache-3", "cache:3"), B("CPU _Stress", "!stress"),
    B("CPU _Burnin", "!burn"), B("Bench_mark", "!bench"), B(NULL, NULL) };
static const btn row_volumes[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("_Sensors", "sensors"), B("_USB Bus", "usb-bus"), B("_Volumes", "volumes"), B("Drive _/", "volumes:/"),
    B("_FS", "ntfs:/"), B("ALL _Dev", "all-dev"), B(NULL, NULL) };
static const btn row_adapters[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Adapters", "adapters"),
    B("Co_unters", "counters"), B("_Interface", "interface"), B("A_RP", "arp-table"), B("Rou_ting", "routing"),
    B("TCP V_4", "tcp-ip4-ports"), B("TCP V_6", "tcp-ip6-ports"), B("_Wi-Fi", "wi-fi"), B("_Bluetooth", "bluetooth"),
    B("Show _DNS", "dns-names"), B("_Ping", "ping"), B("_Main", "!main"), B(NULL, NULL) };
static const btn row_pci[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_Machine", "machine"),
    B("_USB Bus", "usb-bus"), B("P_roperties", "properties"), B("P_nP Dev", "pnp-dev"), B("_Volumes", "volumes"),
    B("_Drives", "drives"), B("_PCI Bus", "pci-bus"), B("PCI D_ev", "pci-dev"), B("U_AA Dev", "uaa-dev"),
    B("ALL De_v", "all-dev"), B(NULL, NULL) };
static const btn row_help[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_DNS Names", "dns-names"),
    B("_Lookup", "lookup"), B("_USB Dev", "usb-dev"), B("A_bout", "about"), B("_Help", "help"), B(NULL, NULL) };
static const btn row_about[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_DNS Names", "dns-names"),
    B("_Lookup", "lookup"), B("_USB Dev", "usb-dev"), B("A_bout", "about"), B("_Help", "help"),
    B("Report a _Problem...", "!report"), B(NULL, NULL) };   /* 4.2 C: Help's row and Report a Problem */
static const btn row_lookup[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Linux", "windows"), B("_DNS Names", "dns-names"),
    B("_Signature", "signing"), B("SRS _DLLs", "siv-dll"), B("_Lookup", "lookup"), B("_ID Lookup", "!idlookup"),
    B("A_bout", "about"), B("_Help", "help"), B(NULL, NULL) };
static const btn row_default[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Refresh", "!refresh"), B("Me_nu", "!menu"),
    B("_Help", "help"), B(NULL, NULL) };

static int is(const char *base, const char *const *list)
{
    for (; *list; list++) if (!strcmp(base, *list)) return 1;
    return 0;
}

static const btn *row_for(const char *id, int is_main)
{
    static const char *const l_mach[] = { "machine", "dimms", "dimm-status", NULL };
    static const char *const l_sens[] = { "sensors", "hw-status", "cooling", "power", NULL };
    static const char *const l_usb[] = { "usb-bus", "usb-info", "hid-bus", "usb-disks", "link-devices", NULL };
    static const char *const l_proc[] = { "processors", "processor", "features", "hypervisor", "group", "cache", NULL };
    static const char *const l_vol[] = { "volumes", "ntfs", "fat", NULL };
    static const char *const l_ad[] = { "adapters", "counters", "interface", "arp-table", "routing", "tcp-ip4-ports", "tcp-ip6-ports",
                                        "wi-fi", "bluetooth", "dns-names", "ping", NULL };
    static const char *const l_pci[] = { "pci-bus", "pci-dev", "pnp-dev", "properties", "uaa-dev", "drives", "all-dev", NULL };
    static const char *const l_help[] = { "help", NULL };
    static const char *const l_look[] = { "lookup", "siv-dll", "signing", NULL };
    char base[64];
    snprintf(base, sizeof base, "%.*s", (int)strcspn(id, ":"), id);
    if (is_main) return row_main;
    if (!strcmp(base, "windows")) return row_windows;
    if (is(base, l_mach)) return row_machine;
    if (is(base, l_sens)) return row_sensors;
    if (is(base, l_usb)) return row_usb;
    if (is(base, l_proc)) return row_processors;
    if (is(base, l_vol)) return row_volumes;
    if (is(base, l_ad)) return row_adapters;
    if (is(base, l_pci)) return row_pci;
    if (is(base, l_help)) return row_help;
    if (!strcmp(base, "about")) return row_about;
    if (is(base, l_look)) return row_lookup;
    return row_default;
}

/* ======================================================================
 * window bookkeeping
 * ====================================================================== */
static swin *find_win(wkind k, const char *id, int sub)
{
    guint i;
    for (i = 0; i < g_wins->len; i++) {
        swin *w = g_ptr_array_index(g_wins, i);
        if (w->kind == k && !w->is_main && !w->embedded && (k != W_SECTION || !strcmp(w->id, id)) && (k == W_SECTION || w->sub == sub)) return w;
    }
    return NULL;
}

static void burn_saved(swin *w);
/* memory back to the system: glibc keeps what closed tabs freed (a tab's text and tags are thousands of small pieces) for SRS's
   next needs, for as long as SRS runs. A few seconds after the last tab or window was closed it is given back. Not while a load runs: it must not disturb a measurement; asked again until the load is over */
static const char *load_running(void);
static guint g_giveback;
static gboolean mem_giveback_now(gpointer d)
{
    (void)d;
    if (load_running() || burn_gpu_running() || gtr_running(NULL, NULL, 0)) return G_SOURCE_CONTINUE;   /* gtr_running: an SRS Burner search */
    g_giveback = 0;
#ifdef __GLIBC__
    malloc_trim(0);
#endif
    return G_SOURCE_REMOVE;
}
static void mem_giveback(void)
{
    if (g_giveback) g_source_remove(g_giveback);
    g_giveback = g_timeout_add_seconds(4, mem_giveback_now, NULL);
}

static void on_destroy(GtkWidget *wid, gpointer data)
{
    swin *w = data;
    (void)wid;
    mem_giveback();
    if (w->timer) g_source_remove(w->timer);
    if (w->commit_id) g_source_remove(w->commit_id);
    if (w->hot_id) g_source_remove(w->hot_id);
    if (w->scratch) g_object_unref(w->scratch);
    if (w->kind == W_BURN && burn_active()) { burn_stop(); burn_tick(&w->st); burn_saved(w); }
    if (w->kind == W_CYCLER) cycler_tab_stop();   /* 3.2: closing the tab stops its run (in a thread: the window keeps answering) */
    if (w->kind == W_COSEARCH) co_search_tab_stop();   /* 4.0 A: the same (cor_stop returns at once; the tab's tick collects the end) */
    if (w->kind == W_MEMTEST) memtest_tab_stop();   /* 4.0: the same for Memory Test */
    if (w->kind == W_BURN && w->gb_live[0]) g_unlink(w->gb_live);   /* GPU Burnin's live-status file (the run is over) */
    if (w->kind == W_BENCH && w->running && w->cancelp) *w->cancelp = 1;   /* closing the window stops the run */
    if (w->jobw) *w->jobw = NULL;
    if (w->avw) *w->avw = NULL;   /* a run still going (Benchmark, IPI, Latency, Crypto, Find) ends without a window */
    if (w->have_fr) srs_find_free(&w->fr);
    if (w->marks) g_ptr_array_free(w->marks, TRUE);
    if (w->rec) g_array_free(w->rec, TRUE);
    if (w->bm_rec) g_array_free(w->bm_rec, TRUE);
    g_free(w->plain);
    { int b; for (b = 0; b < TS_MAXBLK; b++) g_free(w->blk_head[b]); }
    g_ptr_array_remove(g_wins, w);
    if (w == g_classic) g_classic = NULL;
    if (w->kind == W_HOME) home_destroyed(w);
    if (w->is_main) gtk_main_quit();
    g_free(w);
}

/* the text of [s, e) with every cell cut by "..." given in full again (cell_end keeps it in its "trunc<n>" tag) */
static char *text_full(GtkTextBuffer *b, const GtkTextIter *s, const GtkTextIter *e)
{
    GString *o = g_string_new(NULL);
    GtkTextIter it = *s;
    while (gtk_text_iter_compare(&it, e) < 0) {
        GtkTextIter nx = it;
        GSList *tags = gtk_text_iter_get_tags(&it), *l;
        GtkTextTag *ttag = NULL;
        const char *full = NULL;
        for (l = tags; l && !full; l = l->next) {
            char *n = NULL;
            g_object_get(l->data, "name", &n, NULL);
            if (n && !strncmp(n, "trunc", 5)) { ttag = l->data; full = g_object_get_data(G_OBJECT(ttag), "full"); }
            g_free(n);
        }
        g_slist_free(tags);
        if (!gtk_text_iter_forward_to_tag_toggle(&nx, NULL) || gtk_text_iter_compare(&nx, e) > 0) nx = *e;
        if (gtk_text_iter_equal(&nx, &it)) { gtk_text_iter_forward_char(&nx); }
        /* the full text once per cut cell: where ITS tag starts (a colour change inside the cell is another toggle),
           or at the copy's start when the selection begins inside the cell */
        if (full && (gtk_text_iter_starts_tag(&it, ttag) || gtk_text_iter_equal(&it, s))) g_string_append(o, full);
        else if (!full) { char *t = gtk_text_buffer_get_text(b, &it, &nx, FALSE); g_string_append(o, t); g_free(t); }
        it = nx;
    }
    return g_string_free(o, FALSE);
}

/* text to the clipboard as Copy gives it: masked like a saved report (Options > Redact), and kept after SRS quits */
/* review M-7: redaction ran out of memory, so the text was not checked: NOTHING is copied, and the user is told */
static void copy_failed_notice(void)
{
    const char *ts = getenv("SRS_TESTING");
    if (ts && !strcmp(ts, "1")) { fprintf(stderr, "SRS-TEST: Copy failed: out of memory while hiding identifiers; nothing was copied\n"); return; }
    {
        GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", "Copy failed");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "SRS ran out of memory while hiding identifiers, so nothing was copied.");
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
}
/* 0 = on the clipboard (masked when Options > Redact is on), -1 = nothing copied (redaction ran out of memory) */
static int clip_redacted_rc(const char *txt)
{
    char *r;
    srs_redact_refresh();
    srs_redact = g_opt_redact;   /* the copied text is masked like a saved report; the panel is not */
    errno = 0;
    r = srs_redact_text(txt);
    srs_redact = 0;
    if (!r && errno == ENOMEM) return -1;
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), r ? r : txt, -1);
    free(r);
    gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    return 0;
}
static void clip_redacted(const char *txt)
{
    if (clip_redacted_rc(txt)) copy_failed_notice();
}
/* 4.3 re-review: Copy on the Boot Check tab. The tab shows the item unmasked, and the masking a copy gets (clip_redacted)
   knows serials, MAC addresses, UUIDs and the host name only - so an IP address or the user's name in a journal line Boot
   Check quotes (the ending's sentence, the last warnings) stayed in the copied text, while the page, the command, a saved
   report and the notification hide them (4.3 final review, X3). With Options > Redact on, the item is drawn once more for
   the copy as a saved report draws it (srs_redact on: bc_render masks exactly its journal text, bc_redact_journal), into a
   record, never the view; an item's value (a dotted version such as 1.3.0.1) is not journal text and stays. With Redact
   off the tab's own text is copied, as before. This tab only: no IP rule for every Copy. NULL = copy the tab's text */
static char *bootcheck_copy_text(swin *w)
{
    const srs_item *it;
    GArray *rec;
    GString *plain;
    srs_out o;
    guint i;
    int was = srs_redact;
    if (!g_opt_redact || w->kind != W_SECTION || strcmp(w->id, "bootcheck") || !(it = srs_section_find(w->id))) return NULL;
    rec = rec_new();
    memset(&o, 0, sizeof o);
    o.text = rc_text; o.tab = rc_tab; o.par = rc_par; o.tabs = rc_tabs;
    o.ctx = rec;
    o.gui = 1;
    srs_redact = 1;
    srs_section_render(it, &o);
    srs_redact = was;
    plain = g_string_new(NULL);
    for (i = 0; i < rec->len; i++) {   /* (the text as a tab's Copy has it: tbl_replay) */
        rop *x = &g_array_index(rec, rop, i);
        if (x->kind == RO_TEXT) { char *c = clean(x->s, -1); g_string_append(plain, c); g_free(c); }
        else if (x->kind == RO_TAB) g_string_append_c(plain, '\t');
        else if (x->kind == RO_PAR) g_string_append_c(plain, '\n');
    }
    g_array_free(rec, TRUE);
    return g_string_free(plain, FALSE);
}
static void copy_all(swin *w)
{
    GtkTextIter s, e;
    char *txt;
    if (!w->buf) return;
    if ((txt = bootcheck_copy_text(w))) { clip_redacted(txt); g_free(txt); return; }
    gtk_text_buffer_get_bounds(w->buf, &s, &e);
    /* a sorted tab copies the item's own order: the same text as before sorting existed */
    txt = w->plain ? g_strdup(w->plain) : text_full(w->buf, &s, &e);
    clip_redacted(txt);
    g_free(txt);
}

/* ======================================================================
 * Menu (SIV's tray menu): every item, grouped
 * ====================================================================== */
static void save_dialog(int all);
static void build_options(GtkWidget *menu);
static void run_root(void);
static void acpi_eval_dialog(void);
static void lists_update_dialog(void);
static void on_menu_item(GtkMenuItem *mi, gpointer data) { (void)mi; open_section(data); }
static void on_menu_tool(GtkMenuItem *mi, gpointer data)
{
    const char *t = data;
    (void)mi;
    if (!strcmp(t, "burn")) open_tool(W_BURN, 0);
    else if (!strcmp(t, "stress")) open_tool(W_BURN, 1);
    else if (!strcmp(t, "stressburn")) open_tool(W_BURN, 3);
    else if (!strcmp(t, "bench")) open_tool(W_BENCH, BK_BENCH);
    else if (!strcmp(t, "ipi")) open_tool(W_BENCH, BK_IPI);
    else if (!strcmp(t, "lat")) open_tool(W_BENCH, BK_LAT);
    else if (!strcmp(t, "pi")) open_tool(W_BENCH, BK_PI);
    else if (!strcmp(t, "crypto")) open_tool(W_BENCH, BK_CRYPTO);
    else if (!strcmp(t, "prime")) open_tool(W_BENCH, BK_PRIME);
    else if (!strcmp(t, "cachemem")) open_tool(W_BENCH, BK_CACHEMEM);
    else if (!strcmp(t, "storagebench")) open_tool(W_BENCH, BK_STORAGE);
    else if (bench_tool_sub(t) >= 0) open_tool(W_BENCH, bench_tool_sub(t));
    else if (!strcmp(t, "guide")) open_guide(NULL);
    else if (!strcmp(t, "idlookup")) open_tool(W_IDLOOKUP, 0);
    else if (!strcmp(t, "find")) open_tool(W_FIND, 0);
    else if (!strcmp(t, "explain")) open_explain();   /* 3.1 */
    else if (!strcmp(t, "save")) save_dialog(0);
    else if (!strcmp(t, "saveall")) save_dialog(1);
    else if (!strcmp(t, "root")) run_root();
    else if (!strcmp(t, "acpieval")) acpi_eval_dialog();
    else if (!strcmp(t, "lists")) lists_update_dialog();
    else if (!strcmp(t, "gputop")) gpu_top_window_open(g_main ? GTK_WINDOW(g_main->win) : NULL);
    else if (!strcmp(t, "gputune")) open_item("gpu-tuning");   /* 2.6.0: GPU Tuning; 3.0: SRS Burner (GPU Tuning) */
    else if (!strcmp(t, "gputune-vrm")) open_expert_vrm();   /* 3.0: the expert VRM page (its warning first) */
    else if (!strcmp(t, "traysettings")) perf_tray_settings_dialog(g_main ? GTK_WINDOW(g_main->win) : NULL);
    else if (!strcmp(t, "home")) home_open(0);
    else if (!strcmp(t, "classic")) open_main(0);
    else if (!strcmp(t, "exit") && g_main) gtk_widget_destroy(g_main->win);
}

static void expert_menu_hook(const char *t) { on_menu_tool(NULL, (gpointer)t); }   /* 3.0: tests reach the real menu handler */

static GtkWidget *menu_add(GtkWidget *menu, const char *label)
{
    GtkWidget *it = gtk_menu_item_new_with_mnemonic(label);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    return it;
}

/* The classic Menu has more entries than there are letters, so the benchmarks and stress tests are in their own
   submenu (like the main window's Benchmarks & Stress page). Every entry of a menu has its own Alt+letter:
   tools/check-mnemonics.py checks the MNEMONIC-MENU regions. */
static void build_menu(GtkWidget *menu)
{
    /* MNEMONIC-MENU: classic-benchmarks */
    static const struct { const char *label, *tool; } bench[] = {
        { "Stress & B_urnin (CPU / GPU)...", "stressburn" }, { "_Benchmark...", "bench" }, { "_IPI Delay...", "ipi" },
        { "_Latency...", "lat" }, { "SRS _Pi...", "pi" }, { "C_rypto Benchmark...", "crypto" }, { "Prime Sie_ve...", "prime" },
        { "_Cache & Memory...", "cachemem" }, { "St_orage Benchmark...", "storagebench" }, { "OS La_tency...", "oslatency" },
        { "CPU Co_mpute...", "compute" }, { "_Everyday Work...", "work" },
        { "Net_work Benchmark...", "netbench" }, { "_GPU Benchmark...", "gpubench" },
        { "GPU Comp_arison (Vulkan, HIP, CUDA, OpenCL)...", "gpucompare" }, { "SRS Burner (GPU Tu_ning)...", "gputune" },
        { "SRS Burner: Power _stages (VRM), expert...", "gputune-vrm" }, { NULL, NULL } };
    /* MNEMONIC-END */
    /* MNEMONIC-MENU: classic-menu */
    static const struct { const char *group, *label; } groups[] = {
        { "cpu", "_Processors" }, { "machine", "_Machine / BIOS / Memory" }, { "sensors", "_Sensors / Cooling / Power" },
        { "storage", "_Volumes / Drives" }, { "network", "_Network" }, { "os", "_Linux (SIV Windows items)" },
        { "gpu", "_Graphics / Monitors / Audio" }, { "bus", "_Buses / Devices" }, { "tools", "_Tools" }, { "siv", "S_RS (SIV items)" },
        { NULL, NULL } };
    static const struct { const char *label, *tool; } tools[] = {
        { "Device _ID Lookup...", "idlookup" }, { "_Find in Report...", "find" }, { "The Big Top (Live GPU and System Activit_y)...", "gputop" },
        { "Explain an Error (_Kernel and Service Logs)...", "explain" }, { NULL, NULL } };
    int g, i, n = srs_section_count();
    {
        GtkWidget *sub = gtk_menu_new();
        for (i = 0; bench[i].label; i++) {
            GtkWidget *it = menu_add(sub, bench[i].label);
            g_signal_connect(it, "activate", G_CALLBACK(on_menu_tool), (gpointer)bench[i].tool);
            if (!strcmp(bench[i].tool, "gputune-vrm")) { gtune_expert_track(it); gtune_expert_menu_hook(expert_menu_hook); }   /* 3.0: only while the expert GPU pages are on */
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu_add(menu, "Ben_chmarks & Stress")), sub);
    }
    for (i = 0; tools[i].label; i++) g_signal_connect(menu_add(menu, tools[i].label), "activate", G_CALLBACK(on_menu_tool), (gpointer)tools[i].tool);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    if (g_classic_session && (!g_main || g_main->kind != W_HOME))   /* classic start: the new window one click away */
        g_signal_connect(menu_add(menu, "Open t_he new main window (sidebar, overview)"), "activate", G_CALLBACK(on_menu_tool), (gpointer)"home");
    else
        g_signal_connect(menu_add(menu, "Classic vie_w (SIV-style main window)"), "activate", G_CALLBACK(on_menu_tool), (gpointer)"classic");
    for (g = 0; groups[g].group; g++) {
        GtkWidget *sub = gtk_menu_new(), *top = menu_add(menu, groups[g].label);
        int cnt = 0;
        for (i = 0; i < n; i++) {
            const srs_item *s = srs_section_at(i);
            char lab[200];
            GtkWidget *it;
            if (!s || !s->group || strcmp(s->group, groups[g].group) || item_retired(s->id)) continue;
            snprintf(lab, sizeof lab, "%s  [%s]%s", s->title, s->id,
                     s->bucket == B_ABSENT ? "  (not present)" : s->bucket == B_WINONLY ? "  (Windows-only)" : "");
            it = gtk_menu_item_new_with_label(lab);
            g_signal_connect(it, "activate", G_CALLBACK(on_menu_item), (gpointer)s->id);
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), it);
            cnt++;
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), sub);
        if (!cnt) gtk_widget_set_sensitive(top, FALSE);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    {
        GtkWidget *opt = gtk_menu_new();
        build_options(opt);
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu_add(menu, "_Options")), opt);
    }
    g_signal_connect(menu_add(menu, "Sav_e Report..."), "activate", G_CALLBACK(on_menu_tool), (gpointer)"save");
    g_signal_connect(menu_add(menu, "Save _All Items..."), "activate", G_CALLBACK(on_menu_tool), (gpointer)"saveall");
    g_signal_connect(menu_add(menu, "R_un as root (srs-root)..."), "activate", G_CALLBACK(on_menu_tool), (gpointer)"root");
    g_signal_connect(menu_add(menu, "User Gui_de..."), "activate", G_CALLBACK(on_menu_tool), (gpointer)"guide");
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    g_signal_connect(menu_add(menu, "E_xit"), "activate", G_CALLBACK(on_menu_tool), (gpointer)"exit");
    /* MNEMONIC-END */
}

static void popup_menu(GtkWidget *anchor)
{
    GtkWidget *menu = gtk_menu_new();
    build_menu(menu);
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), anchor, GDK_GRAVITY_NORTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

/* ======================================================================
 * Save / Run as root
 * ====================================================================== */
static gboolean save_failed_ok(gpointer m) { gtk_dialog_response(GTK_DIALOG(m), GTK_RESPONSE_OK); return G_SOURCE_REMOVE; }
/* 4.3.2: until then the window closed the dialog as if the report had been saved */
static void save_failed_notice(const char *file, int err)
{
    GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "The report was not saved");
    char *shown = g_filename_display_name(file ? file : "");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s\n\n%s\n\nIf the file is there, it is not complete. Save the report again in another folder.",
                                             shown, err ? g_strerror(err) : "The file could not be written.");
    if (getenv("SRS_TEST_SAVE_REPORT") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) {   /* tests: say what it says, then press OK */
        char *a = NULL, *b = NULL;
        g_object_get(m, "text", &a, "secondary-text", &b, NULL);
        fprintf(stderr, "SRS-TEST: save failed: %s | %s\n", a ? a : "", g_strdelimit(b ? b : (b = g_strdup("")), "\n", ' '));
        g_free(a); g_free(b);
        g_timeout_add(300, save_failed_ok, m);
    }
    gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
    g_free(shown);
}

/* write the report; a failure is shown */
static void save_report(int all, const char *f)
{
    int rc, err;
    srs_redact = g_opt_redact;   /* only the saved file is masked; the panels keep showing everything */
    rc = srs_save(all ? "[all]" : NULL, f);
    err = errno;
    srs_redact = 0;
    if (rc == 2) save_failed_notice(f, err);   /* (1 = an item SRS does not know: the report is there) */
}
/* tests (SRS_TESTING=1, SRS_TEST_SAVE_REPORT=FILE): Save Report into FILE, without the file chooser, then SRS ends */
static gboolean save_report_test(gpointer data)
{
    (void)data;
    save_report(0, getenv("SRS_TEST_SAVE_REPORT"));
    fprintf(stderr, "SRS-TEST: save report: done\n");
    exit(0);
    return G_SOURCE_REMOVE;
}

static void save_dialog(int all)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(all ? "Save All Items" : "Save Report", g_main ? GTK_WINDOW(g_main->win) : NULL,
                                               GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel", GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, NULL);
    char name[300];
    snprintf(name, sizeof name, "srs-%s%s.txt", g_opt_redact ? "report" : g_host, all ? "-all" : "");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char *f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        gtk_widget_destroy(d);   /* first, or an error box would open behind it */
        save_report(all, f);
        g_free(f);
        return;
    }
    gtk_widget_destroy(d);
}

static void root_done(GPid pid, gint status, gpointer data)
{
    guint i;
    char *copy = data;
    g_spawn_close_pid(pid);
    if (copy) {   /* the AppImage's helper copy: remove it and its private folder */
        char *dir = g_path_get_dirname(copy);
        g_unlink(copy);
        g_rmdir(dir);
        g_free(dir);
        g_free(copy);
    }
    srs_redact_refresh();   /* the root data holds serial numbers that only root can read */
    for (i = 0; i < g_wins->len; i++) { swin *w = g_ptr_array_index(g_wins, i); if (w->kind == W_SECTION) render(w); }
    home_refresh_data();
    if (status == 0 && g_home_open && g_opt_autoscan) empty_scan(1);   /* items that were empty only for want of root data */
    if (g_main) {
        GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(g_main->win), GTK_DIALOG_MODAL, status == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING,
                                              GTK_BUTTONS_OK, "%s", status == 0 ? "Root data collected into ~/.cache/srs/root"
                                                                                : "srs-root did not complete (cancelled or failed)");
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
}

/* Inside an AppImage the helper is in the AppImage's FUSE mount, which only the user who
 * started it can read: root (pkexec) gets "permission denied". So, right before the prompt,
 * copy the helper into a new private folder (mode 0700) in $XDG_RUNTIME_DIR (a local tmpfs that
 * root can always read; ~/.cache/srs if there is none or it is mounted noexec) and pkexec that
 * copy. pkexec and polkit are used exactly as for the packaged helper: the administrator password
 * is asked for and the prompt names the file that runs. The copy is the same script as in the
 * AppImage, which the user can already change, so nothing new is trusted; other users cannot
 * read or change the folder. root_done() deletes it. Returns the copy's path (g_free) or NULL. */
static char *root_helper_copy(const char *helper)
{
    const char *rt = g_getenv("XDG_RUNTIME_DIR");
    char *bases[2], *copy = NULL, *txt = NULL;
    gsize len = 0;
    int i;
    if (!g_file_get_contents(helper, &txt, &len, NULL)) return NULL;
    bases[0] = rt && *rt && g_file_test(rt, G_FILE_TEST_IS_DIR) ? g_strdup(rt) : NULL;
    bases[1] = g_build_filename(g_get_user_cache_dir(), "srs", NULL);
    g_mkdir_with_parents(bases[1], 0700);
    for (i = 0; i < 2 && !copy; i++) {
        char *tmpl, *dir;
        if (!bases[i]) continue;
        tmpl = g_build_filename(bases[i], "srs-root-XXXXXX", NULL);
        if ((dir = g_mkdtemp_full(tmpl, 0700))) {
            copy = g_build_filename(dir, "srs-root", NULL);
            /* access(X_OK) also fails on a noexec mount: then try the next place */
            if (!g_file_set_contents(copy, txt, (gssize)len, NULL) || g_chmod(copy, 0700) || access(copy, X_OK)) {
                g_unlink(copy); g_rmdir(dir); g_free(copy); copy = NULL;
            }
        }
        g_free(tmpl);
    }
    g_free(txt);
    g_free(bases[0]);
    g_free(bases[1]);
    return copy;
}

static void run_root(void)
{
    char exe[1024] = "", helper[1100], *copy = NULL;
    ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    int appimage = g_getenv("APPIMAGE") != NULL;
    GtkWidget *m;
    GPid pid;
    if (srs_runenv_no_root()) {   /* Flatpak / strict Snap: no pkexec inside, and root there would see the sandbox, not the PC */
        const srs_runenv *e = srs_runenv_get();
        m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
                                   "Run as root is not available inside the %s sandbox.\n\n"
                                   "A sandboxed program cannot ask for the administrator password, so SRS cannot collect the "
                                   "root-only data here: drive health (SMART), memory stick details (SPD), serial numbers and "
                                   "BIOS tables (DMI), ACPI tables, CPU registers (MSRs) and the kernel log.\n\n"
                                   "Everything else works. For the root-only data, install the SRS package for your "
                                   "distribution or use the AppImage (see the user guide, chapter 3).", e->sb_name);
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
        return;
    }
    if (l > 0) { exe[l] = 0; if (strrchr(exe, '/')) *strrchr(exe, '/') = 0; }
    snprintf(helper, sizeof helper, "%s/srs-root", exe);
    if (access(helper, X_OK)) snprintf(helper, sizeof helper, "%s/.local/bin/srs-root", g_get_home_dir());
    m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL,
                               "Collect root-only data with one pkexec prompt?\n\n"
                               "dmidecode, decode-dimms, smartctl / nvme smart-log, ACPI table copies, MSR reads, "
                               "AMD memory-controller registers and the BIOS memory settings (Memory Timings), "
                               "lspci config space, ioports/iomem, dmesg.\nRead-only; results go to ~/.cache/srs/root.\n\n%s%s", helper,
                               appimage ? "\n\nAppImage: the administrator account cannot look inside the AppImage, so this "
                                          "script is first copied to a private folder of yours and run from there. "
                                          "The copy is deleted when it has finished." : "");
    if (gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_OK) {
        char *argv[] = { (char *)"pkexec", helper, NULL };
        if (appimage) {
            if (!(copy = root_helper_copy(helper))) {
                GtkWidget *e = gtk_message_dialog_new(GTK_WINDOW(m), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s",
                                                      "Could not copy the srs-root script out of the AppImage, so root-only data "
                                                      "cannot be collected this time. The SRS package for your distribution does "
                                                      "not need this step.");
                gtk_dialog_run(GTK_DIALOG(e));
                gtk_widget_destroy(e);
                gtk_widget_destroy(m);
                return;
            }
            argv[1] = copy;
        }
        if (g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, NULL))
            g_child_watch_add(pid, root_done, copy);
        else if (copy)
            root_done(0, -1, copy);
    }
    gtk_widget_destroy(m);
}

/* ======================================================================
 * Update hardware lists (2.4): pci.ids / usb.ids / pnp.ids from their official sources (lists.c), off the GUI thread
 * ====================================================================== */
typedef struct { char rep[2000]; int n; } lists_job;
static gboolean lists_done(gpointer d)
{
    lists_job *j = d;
    GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL,
                                          j->n > 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s",
                                          j->n > 0 ? "Hardware lists checked" : "The hardware lists could not be updated");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s\nSRS uses the newer of your copies (~/.local/share/srs/lists) and the "
                                             "system's. Pages show the new names the next time they are opened or refreshed.", j->rep);
    if (getenv("SRS_TEST_LISTS_ANSWER")) fprintf(stderr, "SRS-TEST: lists result: %s", j->rep);
    else gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
    g_free(j);
    return G_SOURCE_REMOVE;
}
static gpointer lists_thread_main(gpointer d)
{
    lists_job *j = d;
    j->n = srs_lists_update(-1, j->rep, sizeof j->rep);
    g_idle_add(lists_done, d);
    return NULL;
}
static void lists_update_dialog(void)
{
    GString *t = g_string_new("Download fresh device-name lists from their official sources?\n\n");
    GtkWidget *m;
    int i, r;
    for (i = 0; i < SRS_NLISTS; i++) {
        char p[1200], v[32] = "";
        const char *src = "";
        if (srs_ids_path(srs_lists[i].file, p, sizeof p, &src)) { srs_ids_version(p, v, sizeof v); if (!*v) snprintf(v, sizeof v, "%ld entries", srs_ids_entries(p)); }
        g_string_append_printf(t, "%s (%s): now %s, %s\n    from %s\n", srs_lists[i].file, srs_lists[i].name, *v ? v : "missing", src, srs_lists[i].url);
    }
    g_string_append(t, "\nThey go to ~/.local/share/srs/lists (no root). Each is checked before it is used; a failed download changes nothing.");
    if (getenv("SRS_TEST_LISTS_ANSWER")) r = !strcmp(getenv("SRS_TEST_LISTS_ANSWER"), "yes") ? GTK_RESPONSE_OK : GTK_RESPONSE_CANCEL;
    else {
        m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, "%s", "Update hardware lists");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", t->str);
        r = gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
    g_string_free(t, TRUE);
    if (r != GTK_RESPONSE_OK) return;
    g_thread_unref(g_thread_new("srs-lists", lists_thread_main, g_new0(lists_job, 1)));
}

/* ======================================================================
 * ACPI method evaluation (2.4): the user types one ACPI method and its arguments; srs-root evaluates it through the
 * acpi_call module (one pkexec prompt each time) and logs it to ~/.cache/srs/root/acpi-calls.txt. Unlike everything else
 * in SRS this runs BIOS code that can change hardware state, so it is accepted once with a warning (SRSDEF.ini
 * "Accepted ACPI Evaluation"); after that each Evaluate only asks for the root password. srs-root checks the input again.
 * ====================================================================== */
static int acpi_confirm(GtkWindow *parent, const char *head, const char *text, const char *yes)
{
    const char *t = getenv("SRS_TEST_ACPI_ANSWER");
    GtkWidget *m;
    int r;
    if (t && *t) return !strcmp(t, "yes");
    m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", head);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", text);
    gtk_dialog_add_buttons(GTK_DIALOG(m), "_Cancel", GTK_RESPONSE_CANCEL, yes, GTK_RESPONSE_YES, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_CANCEL);
    r = gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
    return r == GTK_RESPONSE_YES;
}
static void settings_save(void);
static void acpi_eval_dialog(void)
{
    GtkWindow *par = g_main ? GTK_WINDOW(g_main->win) : NULL;
    GtkWidget *d, *ca, *grid, *em, *ea, *out, *l;
    char exe[1024] = "", helper[1100];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (!g_acpi_ok) {
        if (!acpi_confirm(par, "ACPI method evaluation: for experts, at your own risk",
                "This runs code from your BIOS (an ACPI method) as root, through the acpi_call kernel module. Unlike the rest of SRS it "
                "is not just reading: a method can switch devices on or off, change fan, power or performance settings, write to the "
                "BIOS settings, or make the PC hang or reboot. Only evaluate methods you know, for example from the ACPI method list "
                "(acpi-methods) or your board's documentation.\n\nThe authors of SRS are not responsible for any damage or data loss "
                "(GNU GPL, no warranty). You are asked this once; every call is logged in ~/.cache/srs/root/acpi-calls.txt.\n\n"
                "Turn ACPI method evaluation on?", "_Yes, I understand")) return;
        g_acpi_ok = 1;
        settings_save();
    }
    if (n > 0) { exe[n] = 0; if (strrchr(exe, '/')) *strrchr(exe, '/') = 0; }
    snprintf(helper, sizeof helper, "%s/srs-root", exe);
    if (access(helper, X_OK)) snprintf(helper, sizeof helper, "%s/.local/bin/srs-root", g_get_home_dir());
    d = gtk_dialog_new_with_buttons("ACPI Method Evaluation", par, GTK_DIALOG_DESTROY_WITH_PARENT, "_Close", GTK_RESPONSE_CLOSE,
                                    "_Evaluate", GTK_RESPONSE_APPLY, NULL);
    ca = gtk_dialog_get_content_area(GTK_DIALOG(d));
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    g_object_set(grid, "margin", 12, NULL);
    l = gtk_label_new("Runs one ACPI method as root (acpi_call). Methods can change hardware state: evaluate only what you know.");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_width_chars(GTK_LABEL(l), 60);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 70);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_grid_attach(GTK_GRID(grid), l, 0, 0, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new_with_mnemonic("_Method"), 0, 1, 1, 1);
    em = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(em), "\\_SB.PCI0.GPP0._STA");
    gtk_widget_set_hexpand(em, TRUE);
    gtk_grid_attach(GTK_GRID(grid), em, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new_with_mnemonic("_Arguments"), 0, 2, 1, 1);
    ea = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ea), "none, or e.g. 0x1 \"text\" b0102 (numbers, \"strings\", bHEX buffers)");
    gtk_grid_attach(GTK_GRID(grid), ea, 1, 2, 1, 1);
    out = gtk_label_new("");
    gtk_label_set_selectable(GTK_LABEL(out), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(out), TRUE);
    gtk_label_set_xalign(GTK_LABEL(out), 0);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Result"), 0, 3, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), out, 1, 3, 1, 1);
    gtk_box_pack_start(GTK_BOX(ca), grid, TRUE, TRUE, 0);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_APPLY);
    gtk_entry_set_activates_default(GTK_ENTRY(em), TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(ea), TRUE);
    gtk_widget_show_all(d);
    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_APPLY) {
        const char *m = gtk_entry_get_text(GTK_ENTRY(em)), *a = gtk_entry_get_text(GTK_ENTRY(ea));
        char *argv[16], *so = NULL, *se = NULL, *copy = NULL;
        int na = 0, i, st = -1;
        const char *q = a;
        if (!*m) continue;   /* accepted once (above); no question per call */
        argv[0] = (char *)"pkexec"; argv[1] = helper; argv[2] = (char *)"--acpi-eval"; argv[3] = (char *)m;
        while (*q) {   /* split on spaces outside quotes; a "string" keeps its quotes (srs-root and acpi_call want them) */
            const char *st0;
            while (*q == ' ') q++;
            if (!*q) break;
            st0 = q;
            if (*q == '"') { q++; while (*q && *q != '"') q++; if (*q == '"') q++; }
            else while (*q && *q != ' ') q++;
            if (na == 7) { na = 8; break; }
            argv[4 + na++] = g_strndup(st0, (gsize)(q - st0));
        }
        argv[4 + (na > 7 ? 7 : na)] = NULL;
        if (na > 7) { for (i = 4; argv[i]; i++) g_free(argv[i]); gtk_label_set_text(GTK_LABEL(out), "At most 7 arguments."); continue; }
        if (g_getenv("APPIMAGE")) {   /* as for Run as root: root cannot read the AppImage's mount, so run a private copy */
            if (!(copy = root_helper_copy(helper))) { for (i = 4; argv[i]; i++) g_free(argv[i]); gtk_label_set_text(GTK_LABEL(out), "Could not copy srs-root out of the AppImage."); continue; }
            argv[1] = copy;
        }
        {   /* the password prompt may take a while: the main loop keeps turning (the GPU tuning session's heartbeat). Meanwhile
               this dialog cannot be used or closed; if the main window goes (the dialog is destroyed with it), nothing of
               it is touched afterwards */
            GtkWidget *alive = d;
            gulong del = g_signal_connect(d, "delete-event", G_CALLBACK(gtk_true), NULL);
            gboolean ran;
            g_object_add_weak_pointer(G_OBJECT(d), (gpointer *)&alive);
            gtk_widget_set_sensitive(d, FALSE);
            ran = srs_spawn_pumped(argv, G_SPAWN_SEARCH_PATH, &so, &se, &st, NULL);
            for (i = 4; argv[i]; i++) g_free(argv[i]);
            if (copy) { char *dir = g_path_get_dirname(copy); g_unlink(copy); g_rmdir(dir); g_free(dir); g_free(copy); }
            if (!alive) { g_free(so); g_free(se); return; }
            g_object_remove_weak_pointer(G_OBJECT(d), (gpointer *)&alive);
            g_signal_handler_disconnect(d, del);
            gtk_widget_set_sensitive(d, TRUE);
            if (ran) {
                char res[1200];
                snprintf(res, sizeof res, "%s%s", so && *so ? so : "", se && *se ? se : "");
                g_strstrip(res);
                gtk_label_set_text(GTK_LABEL(out), *res ? res : (st ? "cancelled or failed" : "(no result)"));
            } else gtk_label_set_text(GTK_LABEL(out), "pkexec could not be started");
        }
        g_free(so); g_free(se);
    }
    gtk_widget_destroy(d);
}

/* ======================================================================
 * section windows
 * ====================================================================== */

static void render(swin *w)
{
    srs_out o;
    gctx g;
    const srs_item *it;
    const char *colon, *arg;
    if (w->kind != W_SECTION) return;
    colon = strchr(w->id, ':');
    it = srs_section_find(w->id);
    arg = colon ? colon + 1 : w->show_all ? "all" : NULL;   /* 4.3: Show all ([irqmap]) = the item's argument "all" */
    if (w->embedded && g_opt_sort && it) {   /* main-window tab: record, then replay with the tables sorted */
        if (w->rec) g_array_free(w->rec, TRUE);
        w->rec = rec_new();
        memset(&o, 0, sizeof o);
        o.text = rc_text; o.tab = rc_tab; o.par = rc_par; o.tabs = rc_tabs;
        o.ctx = w->rec;
        o.gui = 1;
        o.arg = arg;
        srs_section_render(it, &o);
        tbl_replay(w);
        return;
    }
    if (w->rec) { g_array_free(w->rec, TRUE); w->rec = NULL; g_free(w->plain); w->plain = NULL; w->nblk = 0;
                  if (w->reset_btn) gtk_widget_hide(w->reset_btn); }
    out_begin_live(w, &o, &g, arg);
    if (!it) { so_err(&o, "No such item"); return; }
    srs_section_render(it, &o);
}

static gboolean live_tick(gpointer data) { render(data); return G_SOURCE_CONTINUE; }

/* ---- 3.1: Problems and errors' report (its Report tab, a classic panel, Copy): the logs are read in a worker thread,
   never on the main loop (journalctl may take seconds). The item (sec_os.c) asks srs_problems_async(): while a reading
   runs it shows "Reading ..."; when the reading ends every window with the item is drawn again from its result, and a
   Copy pressed meanwhile is done then. The Problems page itself has its own reading (explain_gui.c: its own filters). */
static struct { ex_report rep; int have, running, fresh; } g_pr;
typedef struct { const ex_set *set; ex_report rep; } prjob;
static int pr_is(const swin *w) { return w->kind == W_SECTION && !strcmp(w->id, "problems"); }
static int pr_waiting(const swin *w) { return pr_is(w) && g_pr.running; }
static void pr_test_dump(void);
static gboolean pr_done(gpointer d)
{
    prjob *j = d;
    guint i;
    if (g_pr.have) ex_report_free(&g_pr.rep);
    g_pr.rep = j->rep;
    g_pr.have = 1;
    g_pr.running = 0;
    g_free(j);
    g_pr.fresh = 1;   /* the renders below take this result; any later one (Refresh, a new panel) reads again */
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (!pr_is(x) || (x->embedded && !x->rendered && !x->copy_wait)) continue;   /* a Report not looked at yet: drawn when shown */
        render(x);
        x->rendered = 1;
        if (x->commit_id) { g_source_remove(x->commit_id); commit_idle(x); }
        if (x->copy_wait) { x->copy_wait = 0; copy_all(x); }
    }
    g_pr.fresh = 0;
    if (getenv("SRS_TEST_PROBLEMS_REPORT")) pr_test_dump();
    return G_SOURCE_REMOVE;
}
/* tests (SRS_TESTING=1, SRS_TEST_PROBLEMS_COPY=1): while the reading runs, press the Copy button (target "!copy") of every
   window with the item - the real button, so its own handler decides what happens */
static void pr_find_copy(GtkWidget *w, gpointer d)
{
    const char *t = GTK_IS_BUTTON(w) ? g_object_get_data(G_OBJECT(w), "target") : NULL;
    if (t && !strcmp(t, "!copy") && !*(GtkWidget **)d) *(GtkWidget **)d = w;
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), pr_find_copy, d);
}
static gboolean pr_test_copy(gpointer d)
{
    guint i;
    (void)d;
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        GtkWidget *b = NULL;
        if (!pr_is(x)) continue;
        pr_find_copy(x->embedded ? x->page : x->win, &b);
        fprintf(stderr, "SRS-TEST: problems copy pressed (%s, button %s) while reading=%d\n", x->embedded ? "tab" : "panel", b ? "found" : "missing", g_pr.running);
        if (b) gtk_button_clicked(GTK_BUTTON(b));
    }
    return G_SOURCE_REMOVE;
}
static gpointer pr_run(gpointer d)
{
    prjob *j = d;
    ex_collect(j->set, EX_P_BOOT, EX_W_BOTH, 0, &j->rep);   /* the item's own choice: this start-up, both, harmless hidden */
    g_idle_add(pr_done, j);
    return NULL;
}
static const ex_report *pr_async(void)
{
    prjob *j;
    GThread *th;
    if (g_pr.fresh) return &g_pr.rep;
    if (g_pr.running) return NULL;
    j = g_new0(prjob, 1);
    if (!(j->set = ex_builtin(NULL, 0))) { g_free(j); return NULL; }   /* (s_problems loaded it on this thread already) */
    g_pr.running = 1;
    if (!(th = g_thread_try_new("srs-problems", pr_run, j, NULL))) {
        snprintf(j->rep.note, sizeof j->rep.note, "The logs could not be read: no worker thread could be started.");
        g_idle_add(pr_done, j);
        return NULL;
    }
    g_thread_unref(th);
    if (getenv("SRS_TEST_PROBLEMS_COPY") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) g_timeout_add(300, pr_test_copy, NULL);
    return NULL;
}

/* ---- 4.0.1 (fix round 1, I-2): the Machine Checks item reads the systemd journal (when the kernel log has wrapped) in a worker
   thread, never on the main loop. The item (sec_cpu.c) asks srs_mce_async(): NULL while a reading runs (it shows the kernel log's
   counts and says the journal is being read); when the reading ends every window with the item is drawn again from its result. */
static struct { mcm_counts k; int running, fresh; } g_mc;
static int mc_is(const swin *w) { return w->kind == W_SECTION && !strcmp(w->id, "machine-checks"); }
static gboolean mc_done(gpointer d)
{
    guint i;
    g_mc.k = *(mcm_counts *)d;
    g_free(d);
    g_mc.running = 0;
    g_mc.fresh = 1;   /* the renders below take this result; any later one (Refresh, a new panel) reads again */
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (!mc_is(x) || (x->embedded && !x->rendered)) continue;
        render(x);
        x->rendered = 1;
        if (x->commit_id) { g_source_remove(x->commit_id); commit_idle(x); }
    }
    g_mc.fresh = 0;
    {   /* tests (SRS_TESTING=1, SRS_TEST_MCE_REPORT=FILE): the item's text once the worker's reading is in, then SRS ends */
        const char *t = getenv("SRS_TESTING"), *fn = getenv("SRS_TEST_MCE_REPORT");
        FILE *f;
        if (t && !strcmp(t, "1") && fn && (f = fopen(fn, "w"))) {
            for (i = 0; i < g_wins->len; i++) {
                swin *x = g_ptr_array_index(g_wins, i);
                GtkTextIter a, e;
                char *txt;
                if (!mc_is(x) || !x->buf || !x->rendered) continue;
                gtk_text_buffer_get_bounds(x->buf, &a, &e);
                txt = gtk_text_buffer_get_text(x->buf, &a, &e, FALSE);
                fprintf(f, "---report %s\n%s\n", x->embedded ? "tab" : "panel", txt);
                g_free(txt);
            }
            fprintf(f, "---end\n");
            fclose(f);
            exit(0);
        }
    }
    return G_SOURCE_REMOVE;
}
static gpointer mc_run(gpointer d)
{
    mcm_counts *k = d;
    ct_core c[CT_MAX_CORES];
    int n = ct_cores(c, CT_MAX_CORES);
    mcm_close(mcm_open_opts(c, n > 0 ? n : 0, k, MCM_OPEN_JOURNAL));
    g_idle_add(mc_done, k);
    return NULL;
}
static const mcm_counts *mc_async(void)
{
    mcm_counts *k;
    GThread *th;
    if (g_mc.fresh) return &g_mc.k;
    if (g_mc.running) return NULL;
    k = g_new0(mcm_counts, 1);
    g_mc.running = 1;
    if (!(th = g_thread_try_new("srs-mce-journal", mc_run, k, NULL))) {
        snprintf(k->why, sizeof k->why, "no worker thread could be started to read the systemd journal");
        g_idle_add(mc_done, k);
        return NULL;
    }
    g_thread_unref(th);
    return NULL;
}

/* ---- 4.2.1: the Reset history item reads the systemd journal (journalctl once per start-up, up to RH_TOTAL_SECS) in a worker
   thread, never on the main loop. The item (sec_os.c) asks srs_resets_async(): NULL while a reading runs ("Reading the systemd
   journal..." is shown); when it ends every window with the item is drawn again from its result. A later render (Refresh, a new
   panel) reads again */
static struct { rh_report *r; int running, fresh; } g_rh;
static int rh_is(const swin *w) { return w->kind == W_SECTION && !strcmp(w->id, "resets"); }
static gboolean rh_done(gpointer d)
{
    guint i;
    g_free(g_rh.r);
    g_rh.r = d;
    g_rh.running = 0;
    g_rh.fresh = 1;   /* the renders below take this result */
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (!rh_is(x) || (x->embedded && !x->rendered)) continue;
        render(x);
        x->rendered = 1;
        if (x->commit_id) { g_source_remove(x->commit_id); commit_idle(x); }
    }
    g_rh.fresh = 0;
    {   /* tests (SRS_TESTING=1, SRS_TEST_RESETS_REPORT=FILE): the item's text once the worker's reading is in, then SRS ends */
        const char *t = getenv("SRS_TESTING"), *fn = getenv("SRS_TEST_RESETS_REPORT");
        FILE *f;
        if (t && !strcmp(t, "1") && fn && (f = fopen(fn, "w"))) {
            for (i = 0; i < g_wins->len; i++) {
                swin *x = g_ptr_array_index(g_wins, i);
                GtkTextIter a, e;
                char *txt;
                if (!rh_is(x) || !x->buf || !x->rendered) continue;
                gtk_text_buffer_get_bounds(x->buf, &a, &e);
                txt = gtk_text_buffer_get_text(x->buf, &a, &e, FALSE);
                fprintf(f, "---report %s\n%s\n", x->embedded ? "tab" : "panel", txt);
                g_free(txt);
            }
            fprintf(f, "---end\n");
            fclose(f);
            exit(0);
        }
    }
    return G_SOURCE_REMOVE;
}
static gpointer rh_run(gpointer d)
{
    rh_collect(d, RH_DEFAULT_BOOTS);
    g_idle_add(rh_done, d);
    return NULL;
}
static const rh_report *rh_async(void)
{
    rh_report *r;
    GThread *th;
    if (g_rh.fresh) return g_rh.r;
    if (g_rh.running) return NULL;
    r = g_new0(rh_report, 1);
    g_rh.running = 1;
    if (!(th = g_thread_try_new("srs-resets", rh_run, r, NULL))) {
        snprintf(r->why, sizeof r->why, "no worker thread could be started to read the systemd journal");
        g_idle_add(rh_done, r);
        return NULL;
    }
    g_thread_unref(th);
    return NULL;
}

/* (Re)start a live panel's refresh timer at the chosen rate. */
static void live_start(swin *w)
{
    guint ms;
    if (w->timer) { g_source_remove(w->timer); w->timer = 0; }
    if (w->own_ms <= 0 || g_update_ms < 0) return;  /* static panel, or paused */
    if (w->embedded && (!w->shown || w->paused)) return;  /* main-window tab: only while on screen */
    ms = (guint)(g_update_ms > 0 ? g_update_ms : w->own_ms);
    w->timer = g_timeout_add(ms < 250 ? 250 : ms, live_tick, w);
}

static void on_btn(GtkButton *b, gpointer data);

static GtkWidget *button_row(swin *w, const btn *row)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    int i;
    for (i = 0; row[i].label; i++) {
        GtkWidget *b = gtk_button_new_with_mnemonic(row[i].label);
        gtk_widget_set_name(b, "sivbtn");
        gtk_widget_set_size_request(b, 66, -1);
        g_object_set_data(G_OBJECT(b), "target", (gpointer)row[i].target);
        g_signal_connect(b, "clicked", G_CALLBACK(on_btn), w);
        gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    }
    {   /* every panel: open the user guide at this item's section (also F1) */
        GtkWidget *b = gtk_button_new_with_mnemonic("Gu_ide");
        gtk_widget_set_name(b, "sivbtn");
        gtk_widget_set_size_request(b, 66, -1);
        gtk_widget_set_tooltip_text(b, "Open the user guide at this panel's section (F1)");
        g_object_set_data(G_OBJECT(b), "target", (gpointer)"!guide");
        g_signal_connect(b, "clicked", G_CALLBACK(on_btn), w);
        gtk_box_pack_end(GTK_BOX(box), b, FALSE, FALSE, 0);
    }
    return box;
}

/* double-click: open a device ID found on the line in Device ID Lookup */
static gboolean on_view_click(GtkWidget *view, GdkEventButton *ev, gpointer data)
{
    swin *w = data;
    GtkTextIter it, s, e, b0;
    int bx, by, usb;
    char *line, *above, *pu, *pp;
    if (ev->type == GDK_BUTTON_PRESS && ev->button == 1 && w->nblk) {   /* a table heading: sort by it */
        int col, b = tbl_hit(w, (int)ev->x, (int)ev->y, &col);
        if (b >= 0) { tbl_click(w, b, col); return TRUE; }
    }
    if (ev->type != GDK_2BUTTON_PRESS || ev->button != 1) return FALSE;
    gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(view), GTK_TEXT_WINDOW_WIDGET, (int)ev->x, (int)ev->y, &bx, &by);
    gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(view), &it, bx, by);
    s = it;
    gtk_text_iter_set_line_offset(&s, 0);
    e = s;
    gtk_text_iter_forward_to_line_end(&e);
    line = gtk_text_buffer_get_text(w->buf, &s, &e, FALSE);
    gtk_text_buffer_get_start_iter(w->buf, &b0);
    above = gtk_text_buffer_get_text(w->buf, &b0, &s, FALSE);
    pu = g_strrstr(above, "[USB]");
    pp = g_strrstr(above, "[PCI]");
    usb = pu && (!pp || pu > pp);
    g_free(above);
    {
        char tgt[100];
        if (srs_line_device_id(w->id, line, usb || strstr(line, "USB") != NULL, tgt, sizeof tgt)) {
            g_free(line);
            if (w->embedded) open_item(tgt); else open_section(tgt);
            return TRUE;
        }
    }
    g_free(line);
    return FALSE;
}

static void on_ctx_guide(GtkMenuItem *mi, gpointer data) { (void)mi; open_guide(data); }

/* Copy of a selection (right-click Copy, Ctrl+C): masked like the Copy button when Redact is on */
static void on_copy_clip(GtkTextView *v, gpointer data)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(v);
    GtkTextIter s, e;
    char *txt, *r;
    (void)data;
    if (!gtk_text_buffer_get_selection_bounds(b, &s, &e)) return;
    txt = text_full(b, &s, &e);   /* cells cut with "..." are copied in full */
    srs_redact_refresh();
    srs_redact = g_opt_redact;
    errno = 0;
    r = g_opt_redact ? srs_redact_text(txt) : strdup(txt);
    if (!r && g_opt_redact && errno == ENOMEM) {   /* review M-7: not checked, so not copied; the default copy must not run either */
        srs_redact = 0;
        g_signal_stop_emission_by_name(v, "copy-clipboard");
        copy_failed_notice();
        g_free(txt);
        return;
    }
    srs_redact = 0;
    if (r) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), r, -1);
        gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        g_signal_stop_emission_by_name(v, "copy-clipboard");
        free(r);
    }
    g_free(txt);
}

static void on_populate(GtkTextView *v, GtkWidget *popup, gpointer data)
{
    GtkWidget *sep = gtk_separator_menu_item_new(), *sub = gtk_menu_new(), *top, *gi;
    (void)v;
    gtk_menu_shell_append(GTK_MENU_SHELL(popup), sep);
    gi = gtk_menu_item_new_with_mnemonic("Open _guide for this item (F1)");
    g_signal_connect(gi, "activate", G_CALLBACK(on_ctx_guide), data);
    gtk_menu_shell_append(GTK_MENU_SHELL(popup), gi);
    top = gtk_menu_item_new_with_mnemonic("SRS _Menu");
    build_menu(sub);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), sub);
    gtk_menu_shell_append(GTK_MENU_SHELL(popup), top);
    gtk_widget_show_all(popup);
}

static gboolean on_key(GtkWidget *wid, GdkEventKey *ev, gpointer data);

/* the asked-for size, kept within about 90% of the monitor's work area (a small laptop screen, a window manager that does not shrink) */
static void fit_to_screen(int *width, int *height)
{
    GdkDisplay *dp = gdk_display_get_default();
    GdkMonitor *mon = dp ? gdk_display_get_primary_monitor(dp) : NULL;
    GdkRectangle wa;
    if (dp && !mon && gdk_display_get_n_monitors(dp) > 0) mon = gdk_display_get_monitor(dp, 0);
    if (!mon) return;
    gdk_monitor_get_workarea(mon, &wa);
    if (wa.width < 200 || wa.height < 200) return;
    if (*width > wa.width * 9 / 10) *width = wa.width * 9 / 10;
    if (*height > wa.height * 9 / 10) *height = wa.height * 9 / 10;
}

static GtkWidget *make_window(swin *w, const char *title, int width, int height)
{
    fit_to_screen(&width, &height);
    w->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_add_events(w->win, GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);   /* 2.7: Ctrl + wheel text size over every part of the window */
    gtk_window_set_title(GTK_WINDOW(w->win), title);
    gtk_window_set_default_size(GTK_WINDOW(w->win), width, height);
    gtk_window_set_icon_name(GTK_WINDOW(w->win), "srs");
    gtk_style_context_add_class(gtk_widget_get_style_context(w->win), "siv");   /* classic look (load_css) */
    if (!w->is_main && g_main) {
        gtk_window_set_transient_for(GTK_WINDOW(w->win), GTK_WINDOW(g_main->win));
        gtk_window_move(GTK_WINDOW(w->win), 40 + (int)(g_wins->len % 12) * 24, 40 + (int)(g_wins->len % 12) * 22);
    }
    g_signal_connect(w->win, "destroy", G_CALLBACK(on_destroy), w);
    g_signal_connect(w->win, "key-press-event", G_CALLBACK(on_key), w);
    g_ptr_array_add(g_wins, w);
    return w->win;
}

/* Startup programs > Manage: the one startup manager is The Big Top > Performance > Startup Apps (2.5) */
static void open_startup_apps(GtkWidget *from)
{
    GtkWidget *t = from ? gtk_widget_get_toplevel(from) : NULL;
    perf_view_request_page("startup");
    gpu_top_window_open_page(t && GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL, GPU_TOP_PAGE_PERFORMANCE);
}

static void on_open_startup_apps(GtkButton *b, gpointer d) { (void)d; open_startup_apps(GTK_WIDGET(b)); }

static void on_startup_stack(GObject *st, GParamSpec *ps, gpointer d)
{
    const char *n = gtk_stack_get_visible_child_name(GTK_STACK(st));
    (void)ps; (void)d;
    if (n && !strcmp(n, "manage") && gtk_widget_get_mapped(GTK_WIDGET(st))) open_startup_apps(GTK_WIDGET(st));
}

static GtkWidget *startup_manage_page(void)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *l, *btn;
    gtk_container_set_border_width(GTK_CONTAINER(b), 24);
    l = gtk_label_new("Startup programs are managed in The Big Top > Performance > Startup Apps: turn items on and off, add, "
                      "remove (restorable), Restore Default, Undo, and bring back items the old Startup manager saved.");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 80);
    btn = gtk_button_new_with_mnemonic("Open Startup _Apps");
    gtk_widget_set_halign(btn, GTK_ALIGN_START);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_open_startup_apps), NULL);
    gtk_box_pack_start(GTK_BOX(b), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b), btn, FALSE, FALSE, 0);
    return b;
}

static GtkWidget *make_view(swin *w)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    w->view = gtk_text_view_new();
    gtk_widget_set_name(w->view, "panel");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(w->view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(w->view), GTK_WRAP_NONE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(w->view), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(w->view), 4);
    w->buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->view));
    ensure_tags(w->buf);
    g_signal_connect(w->view, "button-press-event", G_CALLBACK(on_view_click), w);
    g_signal_connect(w->view, "populate-popup", G_CALLBACK(on_populate), w);
    g_signal_connect(w->view, "copy-clipboard", G_CALLBACK(on_copy_clip), w);
    g_signal_connect(w->view, "motion-notify-event", G_CALLBACK(on_view_motion), w);
    g_signal_connect(w->view, "query-tooltip", G_CALLBACK(on_view_tooltip), w);
    gtk_widget_set_has_tooltip(w->view, TRUE);   /* full text of cells cut with "..." (and the sortable headings) */
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), w->view);
    return sw;
}

static swin *open_section(const char *id)
{
    swin *w = find_win(W_SECTION, id, 0);
    const srs_item *it = srs_section_find(id);
    GtkWidget *vb;
    char title[300];
    if (w) { gtk_window_present(GTK_WINDOW(w->win)); render(w); return w; }
    w = g_new0(swin, 1);
    w->kind = W_SECTION;
    snprintf(w->id, sizeof w->id, "%s", id);
    if (it && strchr(id, ':')) snprintf(title, sizeof title, "%s - %s %s", g_image, it->title, strchr(id, ':') + 1);
    else snprintf(title, sizeof title, "%s - %s", g_image, it ? it->title : id);
    make_window(w, title, 1180, 600);
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(w->win), vb);
    gtk_box_pack_start(GTK_BOX(vb), make_view(w), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), button_row(w, row_for(id, 0)), FALSE, FALSE, 0);
    render(w);
    w->own_ms = it && it->live_ms > 0 ? (it->live_ms < 500 ? 500 : it->live_ms) : 0;
    live_start(w);
    gtk_widget_show_all(w->win);
    return w;
}

/* ======================================================================
 * Device ID Lookup tool (tri-state Tree / Scan / Info like SIV's Port Names box)
 * ====================================================================== */
static srs_db g_db[2];
static int g_dbok[2];

static const char *mode_text(int m)
{
    return m == MODE_TREE ? "Tree Lookup mode - Do bsearch() of a sorted table" :
           m == MODE_SCAN ? "Scan Lookup mode - Scan the .ids file" : "Info Lookup mode - Use the OS device database";
}

static void render_idlookup(swin *w)
{
    static const int tabs[] = { 24, 200, 700 }, t2[] = { 110 };
    srs_out o;
    gctx g;
    char buf[1400], recs[32];
    const char *id = gtk_entry_get_text(GTK_ENTRY(w->l_id));
    int mode = w->l_state, i;
    enum srs_bus bus = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->l_usb)) ? BUS_USB : BUS_PCI;
    out_begin(w, &o, &g, NULL);
    so_tabs(&o, tabs, 3);
    snprintf(buf, sizeof buf, "Lookup %s on the %s bus", id, bus == BUS_USB ? "USB" : "PCI");
    so_b(&o, C_VALUE, buf); so_t(&o, C_GRAY, "   "); so_t(&o, C_TEAL, mode_text(mode)); so_par(&o); so_par(&o);
    if (mode == MODE_INFO) {
        srs_info in;
        int rc = srs_info_lookup(bus, id, &in);
        so_tabs(&o, t2, 1);
        so_kv(&o, "Query", C_PURPLE, in.query);
        if (in.err[0]) so_kv(&o, "Error", C_RED, in.err);
        so_kv(&o, "Vendor", C_VALUE, in.vendor[0] ? in.vendor : "-");
        so_kv(&o, "Resolved", rc == 0 ? C_BLACK : C_RED, in.model[0] ? in.model : "-");
        snprintf(buf, sizeof buf, "info mode (systemd-hwdb) in %.2f ms", in.ms);
        so_par(&o); so_note(&o, buf);
        return;
    }
    if (!g_dbok[bus] && srs_db_load(&g_db[bus], bus) == 0) g_dbok[bus] = 1;
    if (!g_dbok[bus]) { so_err(&o, "cannot find the .ids file"); return; }
    {
        srs_result r;
        char err[256];
        if (srs_resolve(&g_db[bus], id, mode, &r, err, sizeof err)) { so_err(&o, err); return; }
        so_tab(&o); so_t(&o, C_LABEL, "Key"); so_tab(&o); so_t(&o, C_LABEL, "Entry"); so_par(&o);
        for (i = 0; i < r.nchain; i++) {
            so_t(&o, C_ORANGE, i == r.matched ? "<" : ""); so_tab(&o);
            so_t(&o, i == r.matched ? C_PURPLE : C_GRAY, r.chain[i]); so_tab(&o);
            so_t(&o, r.name[i][0] ? (i == r.matched ? C_BLACK : C_VALUE) : C_GRAY, r.name[i][0] ? r.name[i] : "(no entry)");
            so_par(&o);
        }
        so_par(&o);
        so_tabs(&o, t2, 1);
        so_kv(&o, "Vendor", C_VALUE, r.vendor[0] ? r.vendor : "-");
        if (r.subvendor[0]) so_kv(&o, "Subsystem", C_GREEN, r.subvendor);
        so_kv(&o, "Stock", C_TEAL, r.stock[0] ? r.stock : "-");
        if (r.resolved[0]) so_kv(&o, "Resolved", C_BLACK, r.resolved);
        else { snprintf(buf, sizeof buf, "No Matches for %s", id); so_kv(&o, "Resolved", C_RED, buf); }
        srs_thousands(g_db[bus].n, recs, sizeof recs);
        snprintf(buf, sizeof buf, "%s mode: %s records loaded in %.1f ms, lookup %.3f ms   (%s)", mode == MODE_TREE ? "tree" : "scan",
                 recs, g_db[bus].load_ms, r.lookup_ms, g_db[bus].path);
        so_par(&o); so_note(&o, buf);
    }
}

static void set_mode_box(swin *w)
{
    g_signal_handlers_block_matched(w->l_mode, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, w);
    gtk_toggle_button_set_inconsistent(GTK_TOGGLE_BUTTON(w->l_mode), w->l_state == MODE_SCAN);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->l_mode), w->l_state != MODE_INFO);
    g_signal_handlers_unblock_matched(w->l_mode, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, w);
    gtk_label_set_text(GTK_LABEL(w->l_modelbl), mode_text(w->l_state));
}

static void on_mode(GtkToggleButton *b, gpointer data)
{
    swin *w = data;
    (void)b;
    w->l_state = w->l_state == MODE_TREE ? MODE_SCAN : w->l_state == MODE_SCAN ? MODE_INFO : MODE_TREE;
    set_mode_box(w);
    render_idlookup(w);
}
static void on_bus(GtkToggleButton *b, gpointer data) { if (gtk_toggle_button_get_active(b)) render_idlookup(data); }
static void on_lookup_run(GtkWidget *x, gpointer data) { (void)x; render_idlookup(data); }

static GtkWidget *lbl(const char *s) { GtkWidget *l = gtk_label_new_with_mnemonic(s); gtk_widget_set_name(l, "lbl"); return l; }
static GtkWidget *sbtn(const char *s) { GtkWidget *b = gtk_button_new_with_mnemonic(s); gtk_widget_set_name(b, "sivbtn"); return b; }

/* ======================================================================
 * Find tool (worker thread, highlight, F3 navigation)
 * ====================================================================== */
typedef struct { swin *w; char report[1100], pattern[512]; int icase, fixed, max; srs_findres fr; int rc; char err[1400]; } findjob;

static void goto_match(swin *w, int dir)
{
    int n = w->marks ? (int)w->marks->len / 2 : 0;
    GtkTextIter a, b;
    char title[300];
    if (!n) { gtk_widget_error_bell(w->win); return; }
    w->curmatch = (w->curmatch + dir + n) % n;
    gtk_text_buffer_get_iter_at_mark(w->buf, &a, g_ptr_array_index(w->marks, 2 * w->curmatch));
    gtk_text_buffer_get_iter_at_mark(w->buf, &b, g_ptr_array_index(w->marks, 2 * w->curmatch + 1));
    gtk_text_buffer_select_range(w->buf, &a, &b);
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(w->view), g_ptr_array_index(w->marks, 2 * w->curmatch), 0.1, FALSE, 0, 0);
    snprintf(title, sizeof title, "%s - Find - Match %d of %d shown (%d total)", g_image, w->curmatch + 1, n, w->fr.total);
    gtk_window_set_title(GTK_WINDOW(w->win), title);
}

static void render_find(swin *w)
{
    srs_out o;
    gctx g;
    char buf[1600], title[300];
    int i, j, k, maxshow = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->f_max));
    out_begin(w, &o, &g, NULL);
    g_ptr_array_set_size(w->marks, 0);
    w->curmatch = -1;
    if (w->busy) { snprintf(buf, sizeof buf, "Searching for \"%s\" ...", w->fr_pattern); so_t(&o, C_TEAL, buf); so_par(&o); return; }
    if (!w->have_fr) {
        so_note(&o, "Enter a pattern (Python-style regex, or tick Literal) and press Enter or Find.");
        so_note(&o, "Searches every section (*.txt, lshw.html) of the selected sysreport folder.");
        return;
    }
    if (w->fr_rc) { so_err(&o, w->fr_err); return; }
    snprintf(buf, sizeof buf, "Searching %s for \"%s\"", w->fr.report, w->fr_pattern);
    so_t(&o, C_TEAL, buf); so_par(&o);
    for (i = 0; i < w->fr.nsec; i++) {
        const srs_section *s = &w->fr.secs[i];
        so_par(&o);
        snprintf(buf, sizeof buf, "== %s - %d Match%s", s->file, s->count, s->count != 1 ? "es" : "");
        so_b(&o, C_VALUE, buf); so_par(&o);
        for (j = 0; j < s->nshown; j++) {
            const srs_hit *h = &s->hits[j];
            int at = 0;
            snprintf(buf, sizeof buf, "%7d: ", h->lineno);
            ins(&g, C_GRAY, 0, 1, 0, buf, -1);
            for (k = 0; k < h->nspan; k++) {
                ins(&g, C_BLACK, 0, 1, 0, h->text + at, h->spans[k].so - at);
                g_ptr_array_add(w->marks, gtk_text_buffer_create_mark(w->buf, NULL, &g.end, TRUE));
                ins(&g, C_BLACK, 0, 1, g_highlight, h->text + h->spans[k].so, h->spans[k].eo - h->spans[k].so);
                g_ptr_array_add(w->marks, gtk_text_buffer_create_mark(w->buf, NULL, &g.end, TRUE));
                at = h->spans[k].eo;
            }
            ins(&g, C_BLACK, 0, 1, 0, h->text + at, -1);
            so_par(&o);
        }
        if (s->count > s->nshown && s->count > maxshow) { snprintf(buf, sizeof buf, "         ... %d more (raise Max)", s->count - s->nshown); so_note(&o, buf); }
    }
    so_par(&o);
    if (!w->fr.total) { snprintf(buf, sizeof buf, "No Matches for %s", w->fr_pattern); so_err(&o, buf); }
    else { snprintf(buf, sizeof buf, "%d Matches in %d of %d sections  (%.1f ms)", w->fr.total, w->fr.nsec, w->fr.nfiles, w->fr.ms); so_t(&o, C_GREEN, buf); so_par(&o); }
    snprintf(title, sizeof title, "%s - Find - %d Matches", g_image, w->fr.total);
    gtk_window_set_title(GTK_WINDOW(w->win), title);
}

static gboolean find_done(gpointer data)
{
    findjob *j = data;
    swin *w = j->w;
    if (w && g_ptr_array_find(g_wins, w, NULL)) {
        w->jobw = NULL;
        if (w->have_fr) srs_find_free(&w->fr);
        w->fr = j->fr;
        w->fr_rc = j->rc;
        snprintf(w->fr_err, sizeof w->fr_err, "%s", j->err);
        w->have_fr = 1;
        w->busy = 0;
        render_find(w);
        if (w->marks->len) goto_match(w, +1);
    } else if (!j->rc) srs_find_free(&j->fr);
    g_free(j);
    return G_SOURCE_REMOVE;
}

static gpointer find_worker(gpointer data)
{
    findjob *j = data;
    j->rc = srs_find(j->report[0] ? j->report : NULL, j->pattern, j->icase, j->fixed, j->max, &j->fr, j->err, sizeof j->err);
    g_idle_add(find_done, j);
    return NULL;
}

static void start_find(swin *w)
{
    findjob *j;
    GThread *th;
    if (w->busy) return;
    j = g_new0(findjob, 1);
    j->w = w;
    w->jobw = &j->w;
    gtk_spin_button_update(GTK_SPIN_BUTTON(w->f_max));
    snprintf(j->pattern, sizeof j->pattern, "%s", gtk_entry_get_text(GTK_ENTRY(w->f_pat)));
    snprintf(j->report, sizeof j->report, "%s", gtk_entry_get_text(GTK_ENTRY(w->f_report)));
    j->max = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->f_max));
    j->icase = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->f_icase));
    j->fixed = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->f_fixed));
    snprintf(w->fr_pattern, sizeof w->fr_pattern, "%s", j->pattern);
    w->busy = 1;
    render_find(w);
    th = g_thread_try_new("srs-find", find_worker, j, NULL);
    if (!th) { w->jobw = NULL; w->busy = 0; w->fr_rc = 2; w->have_fr = 1; snprintf(w->fr_err, sizeof w->fr_err, "Failed to Create Worker Thread"); g_free(j); render_find(w); return; }
    g_thread_unref(th);
}

static void on_find_run(GtkWidget *x, gpointer data) { (void)x; start_find(data); }

static void toggle_highlight(void)
{
    guint i;
    g_highlight = !g_highlight;
    settings_save();
    for (i = 0; i < g_wins->len; i++) {
        swin *w = g_ptr_array_index(g_wins, i);
        if (w->kind == W_FIND) {
            g_signal_handlers_block_matched(w->f_hl, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, w);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->f_hl), g_highlight);
            g_signal_handlers_unblock_matched(w->f_hl, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, w);
            render_find(w);
        }
    }
}
static void on_hl_check(GtkToggleButton *b, gpointer data) { (void)data; if (gtk_toggle_button_get_active(b) != g_highlight) toggle_highlight(); }

static void choose_colour(swin *w)
{
    GtkWidget *d = gtk_color_chooser_dialog_new("Colour Find Text", GTK_WINDOW(w->win));
    GdkRGBA c;
    guint i;
    gdk_rgba_parse(&c, g_findcol);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d), &c);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d), &c);
        snprintf(g_findcol, sizeof g_findcol, "#%02X%02X%02X", (int)(c.red * 255 + .5), (int)(c.green * 255 + .5), (int)(c.blue * 255 + .5));
        settings_save();
        for (i = 0; i < g_wins->len; i++) {
            swin *x = g_ptr_array_index(g_wins, i);
            GtkTextTag *t = x->buf ? gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(x->buf), "hl") : NULL;
            if (t) g_object_set(t, "background", g_findcol, NULL);
        }
    }
    gtk_widget_destroy(d);
}

static void on_browse(GtkWidget *x, gpointer data)
{
    swin *w = data;
    GtkWidget *d = gtk_file_chooser_dialog_new("Select a sysreport folder", GTK_WINDOW(w->win), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                               "_Cancel", GTK_RESPONSE_CANCEL, "_Select", GTK_RESPONSE_ACCEPT, NULL);
    (void)x;
    if (srs_reports_root()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), srs_reports_root());
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char *f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        gtk_entry_set_text(GTK_ENTRY(w->f_report), f);
        g_free(f);
    }
    gtk_widget_destroy(d);
}

static void on_latest(GtkWidget *x, gpointer data)
{
    swin *w = data;
    char rep[1100] = "";
    (void)x;
    srs_latest_report(rep, sizeof rep);
    gtk_entry_set_text(GTK_ENTRY(w->f_report), rep);
}

/* ======================================================================
 * Stress & Burnin window (CPU Burnin, CPU Stress and GPU Burnin in one)
 * ====================================================================== */
static void gb_live_render(const gpuburn_snap *s, srs_out *o);
#define GB_LIVE_MAGIC 0x53524231u
typedef struct gb_live_s {
    unsigned magic, size;
    int done, rc;                 /* rc: bench_gpuburn's return (0 PASS, 1 stopped, 2 FAIL, -1 not started, -2 ended early) */
    char why[1024];               /* (fix round 3, F-2: the ROCm refusal is about 570 bytes; the reader checks size == sizeof) */
    gpuburn_snap snap;
} gb_live;

static int gb_live_read(const char *path, gb_live *l)
{
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    int ok;
    if (!f) return 0;
    ok = fread(l, sizeof *l, 1, f) == 1 && l->magic == GB_LIVE_MAGIC && l->size == sizeof *l;
    fclose(f);
    if (ok) l->why[sizeof l->why - 1] = 0;
    return ok;
}

static void burn_sens(swin *w);
static int g_bench_busy;
static void load_ui_update(void);
static const char *gate_why(int kind);   /* 4.0: lg_blocked's reason for a page of that kind, NULL = free */
static int load_lock_ok(GtkWindow *parent);
/* the summary, then (when this window started the built-in GPU Burnin) its live page or its result */
static void render_burn(swin *w)
{
    srs_out o;
    gctx g;
    out_begin_live(w, &o, &g, NULL);
    burn_render(&o, &w->st);
    if (w->gb_used) {
        struct gb_live_s l;
        int have = gb_live_read(w->gb_live, &l);
        so_par(&o);
        if (have && !l.done && w->st.gpu_running) gb_live_render(&l.snap, &o);
        else if (w->st.gpu_running) so_note(&o, "GPU Burnin is starting...");
        else if (have && l.done && l.rc == -1) {
            char b[1100];
            snprintf(b, sizeof b, "GPU Burnin did not start: %s", l.why[0] ? l.why : "see ~/.cache/srs/gpu-load.log");
            so_err(&o, b);
        } else {
            if (have && l.done && l.why[0]) so_err(&o, l.why);
            if (!bench_show_last("gpuburn", &o)) so_note(&o, "No GPU Burnin result yet (see ~/.cache/srs/gpu-load.log).");
        }
    }
}

/* A run has just ended (Pass, Fail or Stopped): keep its summary in ~/.cache/srs/burnin-*.txt. */
static void burn_saved(swin *w)
{
    char path[1100];
    if (w->st.state != BURN_PASS && w->st.state != BURN_FAIL && w->st.state != BURN_STOPPED) return;
    if (burn_save_summary(&w->st, path, sizeof path) == 0 && !strstr(w->st.status, "saved to")) {
        const char *base = strrchr(path, '/');
        size_t n = strlen(w->st.status);
        snprintf(w->st.status + n, sizeof w->st.status - n, " - saved to ~/.cache/srs/%s", base ? base + 1 : path);
    }
}

/* the Stress & Burnin page as w->st has it: the text, the buttons, the chart */
static void burn_page_update(swin *w)
{
    render_burn(w);
    gtk_widget_set_sensitive(w->b_start, !burn_active() && !g_bench_busy && !cc_active() && !cor_active() && !mtest_active() && !gate_why(LG_STRESS));   /* as load_ui_update: no flicker beside a heavy load */
    gtk_widget_set_sensitive(w->b_stop, burn_active());
    burn_sens(w);
    gtk_widget_queue_draw(w->plot);
}
static void on_burn_map(GtkWidget *x, gpointer data) { (void)x; burn_page_update(data); }

static gboolean burn_timer(gpointer data)
{
    swin *w = data;
    int k, was = w->st.state;
    burn_tick(&w->st);
    if (was == BURN_RUNNING || was == BURN_COOLING) burn_saved(w);
    if (w->nhist == 600) { for (k = 0; k < 4; k++) memmove(w->hist[k], w->hist[k] + 1, sizeof(double) * 599); w->nhist--; }
    w->hist[0][w->nhist] = w->st.cur.cpu_load;
    w->hist[1][w->nhist] = w->st.cur.cpu_temp;
    w->hist[2][w->nhist] = w->st.cur.sio_temp;
    w->hist[3][w->nhist] = w->st.cur.gpu_temp;
    w->nhist++;
    /* idle and not on screen: the readings above go on (the chart shows the last ten minutes), the page itself is brought up
       to date when it comes on screen (on_burn_map) */
    if (gtk_widget_get_mapped(w->view) || burn_active() || burn_gpu_running() || was == BURN_RUNNING || was == BURN_COOLING) burn_page_update(w);
    return G_SOURCE_CONTINUE;
}

static gboolean draw_plot(GtkWidget *wid, cairo_t *cr, gpointer data)
{
    swin *w = data;
    int W = gtk_widget_get_allocated_width(wid), H = gtk_widget_get_allocated_height(wid), k, i;
    static const double col[4][3] = { { 0, .63, 0 }, { .88, 0, 0 }, { 1, .53, 0 }, { 0, .2, .8 } };
    double lift = g_dark ? .35 : 0;   /* dark mode: lines mixed toward white so they stay visible */
#define PLOT_RGB(r, g, b) cairo_set_source_rgb(cr, (r) + (1 - (r)) * lift, (g) + (1 - (g)) * lift, (b) + (1 - (b)) * lift)
    if (g_dark) cairo_set_source_rgb(cr, .12, .12, .12); else cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (g_dark) cairo_set_source_rgb(cr, .3, .3, .3); else cairo_set_source_rgb(cr, .85, .85, .85);
    for (i = 1; i < 4; i++) { cairo_move_to(cr, 0, H * i / 4.0); cairo_line_to(cr, W, H * i / 4.0); }
    cairo_stroke(cr);
    if (w->kind == W_BURN) {
        for (k = 0; k < 4; k++) {
            PLOT_RGB(col[k][0], col[k][1], col[k][2]);
            for (i = 0; i < w->nhist; i++) {
                double x = W - (w->nhist - 1 - i) * 2.0, y = H - w->hist[k][i] / 100.0 * H;
                if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
            }
            cairo_stroke(cr);
        }
        if (g_dark) cairo_set_source_rgb(cr, .75, .75, .75); else cairo_set_source_rgb(cr, .3, .3, .3);
        cairo_move_to(cr, 6, 14);
        cairo_show_text(cr, "green CPU load %   red hottest core C   orange SIO C   blue GPU C   (scale 0-100)");
    } else if (w->sub == BK_IPI) {
        int n;
        const double *m = bench_ipi_last(&n);
        double mx = 1;
        if (m) {
            for (i = 0; i < n * n; i++) if (m[i] > mx) mx = m[i];
            for (i = 0; i < n; i++)
                for (k = 0; k < n; k++) {
                    double v = i == k ? 0 : m[i * n + k] / mx;
                    cairo_set_source_rgb(cr, v, 1 - v * 0.8, 0.2);
                    cairo_rectangle(cr, k * (double)W / n, i * (double)H / n, (double)W / n - 1, (double)H / n - 1);
                    cairo_fill(cr);
                }
        }
    } else if (w->sub == BK_LAT) {
        const long *sz;
        const double *ns, *n2 = bench_latency_last_2m();   /* 4.2: the 2 MiB-page column; < 0 = not measured */
        int n = bench_latency_last(&sz, &ns), pen = 0;
        double mx = 1;
        for (i = 0; i < n; i++) { if (ns[i] > mx) mx = ns[i]; if (n2[i] > mx) mx = n2[i]; }   /* one scale for both lines */
        PLOT_RGB(0, .2, .8);
        for (i = 0; i < n; i++) {
            double x = n > 1 ? i * (W - 20.0) / (n - 1) + 10 : 10, y = H - 10 - ns[i] / mx * (H - 20);
            if (i == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
        }
        cairo_stroke(cr);
        PLOT_RGB(1, .53, 0);   /* orange: 2 MiB pages, sizes not measured left out */
        for (i = 0; i < n; i++) {
            double x = n > 1 ? i * (W - 20.0) / (n - 1) + 10 : 10, y = H - 10 - n2[i] / mx * (H - 20);
            if (n2[i] < 0) { pen = 0; continue; }
            if (!pen) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
            pen = 1;
        }
        cairo_stroke(cr);
        if (n > 0) {
            if (g_dark) cairo_set_source_rgb(cr, .75, .75, .75); else cairo_set_source_rgb(cr, .3, .3, .3);
            cairo_move_to(cr, 6, 14);
            cairo_show_text(cr, "blue 4 KiB pages   orange 2 MiB pages");
        }
    }
#undef PLOT_RGB
    return FALSE;
}

/* before starting: the GPU load command's program must exist (a typo otherwise fails silently) */
static int gpu_cmd_ok(swin *w, const char *cmd)
{
    static const char *const builtins[] = { "exec", "command", "time", "nohup", "env", "cd", ".", "source", "{", "(", NULL };
    char **argv = NULL, *path = NULL, prog[512] = "";
    int argc = 0, ok = 1, i;
    if (!g_shell_parse_argv(cmd, &argc, &argv, NULL) || argc < 1) {
        snprintf(prog, sizeof prog, "%s", cmd);
        ok = 0;
    } else {
        int a = 0;
        while (a < argc && strchr(argv[a], '=') && argv[a][0] != '=') a++;   /* VAR=value prefixes */
        if (a < argc) {
            snprintf(prog, sizeof prog, "%s", argv[a]);
            for (i = 0; builtins[i]; i++) if (!strcmp(prog, builtins[i])) break;
            if (!builtins[i]) {
                if (strchr(prog, '/')) ok = g_file_test(prog, G_FILE_TEST_IS_EXECUTABLE) && !g_file_test(prog, G_FILE_TEST_IS_DIR);
                else ok = (path = g_find_program_in_path(prog)) != NULL;
            }
        }
    }
    g_free(path);
    g_strfreev(argv);
    if (!ok) {
        GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "GPU load command not found:\n\n    %s\n\nCheck the spelling, or untick \"GPU Load command\" to run without it. "
            "Nothing was started.", prog);
        gtk_window_set_title(GTK_WINDOW(m), "GPU load command");
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
    return ok;
}

/* one benchmark at a time across all windows, and no burner while one runs: two loads at once
   would spoil each other's results */
static void gb_val(char *b, size_t n, double v, const char *fmt)
{
    if (v < 0) snprintf(b, n, "not available");
    else snprintf(b, n, fmt, v);
}
/* the live page while GPU Burnin runs: per GPU speed, errors and sensors (-1 = not available) */
static void gb_live_render(const gpuburn_snap *s, srs_out *o)
{
    static const int tabs[] = { 260 };
    int i;
    so_head(o, "GPU Burnin - running");
    so_tabs(o, tabs, 1);
    so_kvf(o, "Time", C_VALUE, "%.0f s of %.0f s", s->elapsed, s->total);
    for (i = 0; i < s->ndev; i++) {
        const gpuburn_dev *d = &s->dev[i];
        char t[64], m[64];
        so_par(o);
        so_b(o, C_LABEL, d->device[0] ? d->device : "GPU");
        so_par(o);
        so_kvf(o, "Back end", C_VALUE, "%s", d->label);
        so_kvf(o, "Errors", d->errors ? C_RED : C_GREEN, "%ld wrong result%s%s", d->errors, d->errors == 1 ? "" : "s",
               d->errors ? " - the GPU computed something wrong" : "");
        so_kvf(o, "Speed", C_VALUE, "%.1f GFLOPS now, %.1f GFLOPS average, %.1f multiplications/s (%d x %d)", d->gflops, d->gflops_avg,
               d->iter_per_s, d->n, d->n);
        gb_val(t, sizeof t, d->now.edge_c, "%.0f °C"); gb_val(m, sizeof m, d->max.edge_c, "%.0f °C");
        so_kvf(o, "Temperature (edge)", C_VALUE, "%s (highest %s)", t, m);
        gb_val(t, sizeof t, d->now.junction_c, "%.0f °C"); gb_val(m, sizeof m, d->max.junction_c, "%.0f °C");
        so_kvf(o, "Hotspot / junction", C_VALUE, "%s (highest %s)", t, m);
        gb_val(t, sizeof t, d->now.mem_c, "%.0f °C"); gb_val(m, sizeof m, d->max.mem_c, "%.0f °C");
        so_kvf(o, "Memory temperature", C_VALUE, "%s (highest %s)", t, m);
        if (d->no_temp) so_kv(o, "Temperature limit", C_ORANGE, "no temperature sensor: limit not active");
        gb_val(t, sizeof t, d->now.power_w, "%.0f W"); gb_val(m, sizeof m, d->max.power_w, "%.0f W");
        so_kvf(o, "Power", C_VALUE, "%s (highest %s)", t, m);
        gb_val(t, sizeof t, d->now.clock_mhz, "%.0f MHz");
        so_kvf(o, "GPU clock", C_VALUE, "%s", t);
        gb_val(t, sizeof t, d->now.fan_rpm, "%.0f RPM");
        so_kvf(o, "Fan", C_VALUE, "%s", t);
        if (d->note[0]) so_err(o, d->note);
    }
    so_par(o);
    so_note(o, "Stop ends the run at once. SRS never changes clocks, voltages or fans. The full result is shown when the run ends.");
}

static int g_gpu_software_only;   /* SRS_GPU_SOFTWARE_ONLY=1 (tests): the GPU windows refuse every device that is not a software renderer */

/* Stress & Burnin (2.3.1): one window for the CPU load (timed burn / cool cycles with Pass or Fail, or until Stop) and
   the GPU load (the built-in GPU Burnin, or a custom command). The built-in GPU Burnin runs as a separate process
   (srs-gui --gpu-burn-child): a GPU driver that hangs cannot freeze this window, Stop reaches it at once, and it ends
   when SRS ends. It reports live through a small file (gb_live) and writes its result like the CLI gpu-burn. */

static void on_gpu_back(GtkWidget *x, gpointer data);
static void gpu_device_combo(swin *w, GtkWidget *row);
static void gpu_av_start(swin *w);
static void ctk_maybe_ask(GtkWindow *parent, int force);   /* the NVIDIA CUDA toolkit question (below) */
static void settings_save(void);

/* which controls can be used: follows CPU load / Timed / GPU Burnin / Sync / custom command, all off while a run is on */
static void on_gb_expander(GtkWidget *x, GParamSpec *ps, gpointer data)
{
    (void)ps; (void)data;
    g_sb_gpuopts = gtk_expander_get_expanded(GTK_EXPANDER(x));
    settings_save();
}
static void on_load_changed(GtkComboBox *cb, gpointer data)   /* the CPU load's tooltip says what the chosen one does */
{
    const char *const *tips = data;
    int k = gtk_combo_box_get_active(cb);
    if (k >= 0 && k < BURN_NWL) gtk_widget_set_tooltip_text(GTK_WIDGET(cb), tips[k]);
}
static void on_side_expander(GtkWidget *x, GParamSpec *ps, gpointer data)
{
    (void)ps; (void)data;
    g_sb_sideopts = gtk_expander_get_expanded(GTK_EXPANDER(x));
    settings_save();
}
/* 2.4: the closed "GPU options" line shows what it holds, so the GPU's own stop limit is never hidden */
static void gb_opts_label(swin *w)
{
    char t[200];
    gchar *b;
    if (!w->b_gbrow || !w->gb_back || !w->gb_prec || !w->gb_limit) return;
    b = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(w->gb_back));
    snprintf(t, sizeof t, "GPU optio_ns: %s, %s, stop at %d °C", b ? b : "Auto (Vulkan)",
             gtk_combo_box_get_active(GTK_COMBO_BOX(w->gb_prec)) == 1 ? "FP64" : "FP32", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->gb_limit)));
    g_free(b);
    gtk_expander_set_label(GTK_EXPANDER(w->b_gbrow), t);
}
static void on_gb_label(GtkWidget *x, gpointer data) { (void)x; gb_opts_label(data); }
/* a limit over 100 °C: asked once, a moment after the change (not inside the spin button's own click) */
static gboolean hot_check(gpointer data)
{
    swin *w = data;
    GtkWidget *sp[2] = { w->b_limit, w->gb_limit };
    static const char *const nm[2] = { "CPU", "GPU" };
    int i, v, no = 0;
    w->hot_id = 0;
    for (i = 0; i < 2; i++) {   /* one question for both: after a No the other limit goes back to 100 too, unasked */
        if (!sp[i] || g_hot_ok || (v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp[i]))) <= LIMIT_SAFE) continue;
        if (no || !hot_dialog(GTK_WINDOW(w->win), nm[i], v)) { no = 1; gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp[i]), LIMIT_SAFE); }
    }
    if (no && w->hot_id) { g_source_remove(w->hot_id); w->hot_id = 0; }   /* the reset itself fired value-changed */
    return G_SOURCE_REMOVE;
}
static void on_limit(GtkWidget *x, gpointer data)
{
    swin *w = data;
    gb_opts_label(w);
    if (!g_hot_ok && !w->hot_id && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(x)) > LIMIT_SAFE) w->hot_id = g_timeout_add(250, hot_check, w);
}
static void burn_sens(swin *w)
{
    int idle = !burn_active(), cpu = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_cpuon));
    int timed = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_timed));
    int gb = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gb)), sync = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gbsync));
    int i, side = 0;   /* 2.7: Timed / Burn Time also apply when only the memory / sync / disk loads run */
    if (w->b_mem && w->b_sync && w->b_disk)
        side = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_mem)) > 0 || gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_sync)) > 0
            || gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_disk)) > 0;
    gtk_widget_set_sensitive(w->b_cpuon, idle);
    gtk_widget_set_sensitive(w->b_timed, idle && (cpu || side));
    gtk_widget_set_sensitive(w->b_until, idle && (cpu || side));
    gtk_widget_set_sensitive(w->b_timedrow, idle && (cpu || side) && timed);
    gtk_widget_set_sensitive(w->b_cpurow, idle && cpu);
    gtk_widget_set_sensitive(w->b_same, idle && cpu);
    gtk_widget_set_sensitive(w->b_limit, idle && cpu);
    if (w->b_load) gtk_widget_set_sensitive(w->b_load, idle && cpu);
    if (w->b_side) gtk_widget_set_sensitive(gtk_bin_get_child(GTK_BIN(w->b_side)), idle);
    if (w->b_selall) {   /* All Cores on: every CPU is ticked for this run, Select / Deselect All wait */
        int ac = w->allcores && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->allcores));
        gtk_widget_set_sensitive(w->b_selall, idle && cpu && !ac);
        gtk_widget_set_sensitive(w->b_deselall, idle && cpu && !ac);
    }
    if (w->allcores) gtk_widget_set_sensitive(w->allcores, idle && cpu);
    for (i = 0; i < w->nb_cpu; i++) gtk_widget_set_sensitive(w->b_cpu[i], idle && cpu);
    gtk_widget_set_sensitive(w->b_gb, idle);
    gtk_widget_set_sensitive(w->b_gbrow, idle && gb);
    gtk_widget_set_sensitive(w->b_gbsync, idle && gb && cpu);
    gtk_widget_set_sensitive(w->b_gbtime, idle && gb && !(sync && cpu));
    gtk_button_set_label(GTK_BUTTON(w->b_gbsync), timed ? "Sync to CPU burn time" : "Sync to CPU stress time");
    gtk_widget_set_sensitive(w->b_gpu, idle);
    gtk_widget_set_sensitive(w->b_gpucmd, idle && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gpu)));
}
static void on_burn_opt(GtkWidget *x, gpointer data)
{
    swin *w = data;
    /* the built-in GPU Burnin and the custom command are either-or */
    if (x == w->b_gb && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(x))) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_gpu), FALSE);
    if (x == w->b_gpu && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(x))) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_gb), FALSE);
    burn_sens(w);
}

/* the menu entries open this one window in a starting layout: 0 CPU Burnin (timed), 1 CPU Stress (until Stop),
   2 GPU Burnin (GPU only). Nothing changes while a run is on. */
static void burn_preset(swin *w, int p)
{
    if (burn_active() || p < 0 || p > 2) { burn_sens(w); return; }   /* 3 = as last used */
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_cpuon), p != 2);
    if (p == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_timed), TRUE);
    else if (p == 1) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_until), TRUE);
    else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_gb), TRUE);
    burn_sens(w);
}

/* 2.7: SRS's own program file for a child run, NULL = cannot be used (why says so). When the file was replaced
   while SRS runs (a package update, a rebuild), /proc/self/exe ends in " (deleted)": starting it failed with
   exit code 127 and an empty log; now it says to restart SRS (the new file may not match this running copy). */
static char *self_exe_for_child(char *why, size_t wn)
{
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) { snprintf(why, wn, "SRS could not find its own program file (/proc/self/exe)"); return NULL; }
    if (g_str_has_suffix(exe, " (deleted)") || !g_file_test(exe, G_FILE_TEST_IS_EXECUTABLE)) {
        snprintf(why, wn, "SRS was updated or rebuilt while it was running, so this copy cannot start a GPU test - "
                          "close SRS (Menu -> Quit) and start it again");
        g_free(exe);
        return NULL;
    }
    return exe;
}

/* the built-in GPU Burnin's command line: this same program in child mode, found through /proc/self/exe (also
   inside an AppImage, whose mount stays while SRS runs). Returns 0 and says why when it cannot be used. */
static int gb_child_argv(swin *w, int back, int dev, const char *pci, int prec, double secs, double limit, int rchoice, char *why, size_t wn)
{
    char *exe = self_exe_for_child(why, wn);
    const char *tb = getenv("SRS_TEST_GPU_BACKEND");   /* tests: the child must use this back end (vulkan + lavapipe only) */
    int n = 0;
    if (!exe) return 0;
    if (tb && *tb) {
        int k;
        for (k = 0; k < GB_N; k++) if (!g_ascii_strncasecmp(tb, gb_name[k], strlen(tb))) back = k;
    }
    snprintf(w->gb_live, sizeof w->gb_live, "%s/srs/gpuburn-live-%d.bin", g_get_user_cache_dir(), (int)getpid());
    {
        char *dir = g_path_get_dirname(w->gb_live);
        GDir *gd;
        const char *nm;
        g_mkdir_with_parents(dir, 0755);
        if ((gd = g_dir_open(dir, 0, NULL))) {   /* left behind by an SRS that crashed: its process is gone */
            while ((nm = g_dir_read_name(gd))) {
                int pid;
                char proc[64], *old;
                if (sscanf(nm, "gpuburn-live-%d.bin", &pid) != 1 || pid == (int)getpid()) continue;
                snprintf(proc, sizeof proc, "/proc/%d", pid);
                if (g_file_test(proc, G_FILE_TEST_EXISTS)) continue;
                old = g_build_filename(dir, nm, NULL);
                g_unlink(old);
                g_free(old);
            }
            g_dir_close(gd);
        }
        g_free(dir);
    }
    g_unlink(w->gb_live);
#define GBA(...) snprintf(w->gb_arg[n], sizeof w->gb_arg[n], __VA_ARGS__), w->gb_argv[n] = w->gb_arg[n], n++
    GBA("%s", exe);
    GBA("--gpu-burn-child");
    GBA("--backend"); GBA("%d", back);
    GBA("--device"); GBA("%d", dev);
    GBA("--pci"); GBA("%s", pci);
    GBA("--prec"); GBA("%d", prec);
    GBA("--seconds"); GBA("%.0f", secs);
    GBA("--limit"); GBA("%.0f", limit);
    GBA("--live"); GBA("%s", w->gb_live);
    if (rchoice != GB_ROCM_ASK) { GBA("--rocm-opencl-rdna4"); GBA("%s", rchoice == GB_ROCM_ALLOW ? "allow" : "skip"); }   /* this run's answer, never a global */
#undef GBA
    w->gb_argv[n] = NULL;
    g_free(exe);
    return 1;
}

static int rocm_ask_user(void);        /* 4.0: ROCm (HIP and OpenCL) on RDNA4: Skip ROCm on this card (0) / Carry on anyway (1) */
static int rocm_rdna4_listed(int autob, GtkWidget *win, swin *w);
/* 4.0: GPU Burnin's start: does the back end (back, -1 = Auto) reach ROCm on an RDNA4 card? HIP: from /sys alone (any AMD card in
   the PC: hipInit reaches all of them; pci is not used), no HIP start; CUDA: only when it is ZLUDA's (on ROCm's HIP), then as HIP; OpenCL and Auto: the bounded
   check child (rocm_rdna4_listed); others: 0. -1 = the window or tab was closed during the check */
static int rocm_burn_check(int back, const char *pci, GtkWidget *win, swin *w)
{
    (void)pci;   /* (fix round 3, F-1) HIP / ZLUDA start ROCm on every AMD card: any RDNA4 card in the PC counts, not only the picked one */
    if (gb_software_only(0)) return 0;   /* (fix round 5, I-2) the test mode never starts HIP, CUDA or a real OpenCL device: nothing to ask (as the check child) */
    if (back == GB_HIP) return gb_rocm_any_rdna4();
    if (back == GB_CUDA) {   /* CUDA through ZLUDA runs on ROCm's HIP: the same question (gb_cuda_probe: dlopen only, no cuInit) */
        return gb_cuda_zluda() && gb_rocm_any_rdna4();
    }
    if (back == GB_OPENCL || back < 0) return rocm_rdna4_listed(back < 0, win, w);
    return 0;
}
static void on_burn_start(GtkWidget *x, gpointer data)
{
    swin *w = data;
    burn_cfg c;
    int i, n = 0, cpu, timed, gb, cmd, side = 0;
    char gpuask[1600] = "";
    (void)x;
    if (g_bench_busy) { gtk_widget_error_bell(w->win); return; }
    if (cc_active() || mtest_active()) {   /* 3.2: the Core Cycler needs the other cores idle (4.0: and Memory Test the memory and every thread) */
        gtk_widget_error_bell(w->win);
        snprintf(w->st.status, sizeof w->st.status, "Not started: %s is running - wait for it or press Stop on its tab", cc_active() ? "the Core Cycler" : "Memory Test");
        render_burn(w);
        return;
    }
    if (cor_active()) {   /* 4.0 A: so does the CO search */
        gtk_widget_error_bell(w->win);
        snprintf(w->st.status, sizeof w->st.status, "Not started: the CO search is running - wait for it or press Stop on its tab");
        render_burn(w);
        return;
    }
    {   /* 4.0: a heavy load in any SRS process (a Memory Test or Core Cycler in another window, a CO search, a CPU check, a Burner search) */
        const char *hw = gate_why(LG_STRESS);
        if (hw) {
            gtk_widget_error_bell(w->win);
            snprintf(w->st.status, sizeof w->st.status, "Not started: %s", hw);
            render_burn(w);
            return;
        }
    }
    if (!terms_ok(GTK_WINDOW(w->win))) {
        snprintf(w->st.status, sizeof w->st.status, "Not started: the load test terms were not agreed (Terms... below the controls)");
        render_burn(w);
        return;
    }
    if (!load_lock_ok(GTK_WINDOW(w->win))) {
        snprintf(w->st.status, sizeof w->st.status, "Not started: another SRS benchmark is running (see bench.lock); wait for it");
        render_burn(w);
        return;
    }
    burn_cfg_default(&c);
    cpu = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_cpuon));
    timed = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_timed));
    gb = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gb));
    cmd = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gpu));
    for (i = 0; i < w->nb_cpu && i < BURN_MAXCPU; i++) {
        c.enabled[i] = cpu && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_cpu[i]));
        n += c.enabled[i];
    }
    c.mode = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_same)) ? BURN_SAME : BURN_SWAP;
    {   /* 2.7: the CPU load and the side loads */
        GtkWidget *sp[5] = { w->b_mem, w->b_memmb, w->b_sync, w->b_disk, w->b_diskmb };
        int k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->b_load));
        for (i = 0; i < 5; i++) gtk_spin_button_update(GTK_SPIN_BUTTON(sp[i]));
        c.workload = g_sb_load = k >= 0 && k < BURN_NWL ? k : BURN_WL_WHETSTONE;
        c.mem_workers = g_sb_mem = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_mem));
        c.mem_mb = g_sb_memmb = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_memmb));
        c.sync_workers = g_sb_syncw = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_sync));
        c.disk_workers = g_sb_disk = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_disk));
        c.disk_mb = g_sb_diskmb = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_diskmb));
        snprintf(g_sb_diskdir, sizeof g_sb_diskdir, "%s", gtk_entry_get_text(GTK_ENTRY(w->b_diskdir)));
        {   /* "~/" in the folder means the home folder */
            const char *h = g_get_home_dir();
            if (g_sb_diskdir[0] == '~' && (g_sb_diskdir[1] == '/' || !g_sb_diskdir[1]) && h) {
                char t[512];
                snprintf(t, sizeof t, "%s%s", h, g_sb_diskdir + 1);
                snprintf(g_sb_diskdir, sizeof g_sb_diskdir, "%s", t);
            }
        }
        c.disk_dir = g_sb_diskdir[0] ? g_sb_diskdir : NULL;
        side = c.mem_workers > 0 || c.sync_workers > 0 || c.disk_workers > 0;
        settings_save();
    }
    gtk_spin_button_update(GTK_SPIN_BUTTON(w->b_limit));
    gtk_spin_button_update(GTK_SPIN_BUTTON(w->gb_limit));
    if (w->hot_id) { g_source_remove(w->hot_id); w->hot_id = 0; }
    hot_check(w);   /* a limit over 100 °C typed in and Start pressed at once: asked here (No = 100) */
    c.temp_limit_c = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->b_limit));
    g_sb_cpulimit = (int)c.temp_limit_c;
    if ((cpu || side) && timed) {   /* 2.7: Timed also applies when only the side loads run */
        double t;
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->b_time));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->b_cool));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->b_cycles));
        t = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->b_time));
        c.burn_s = t * (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_hours)) ? 3600 : 60);
        c.cool_s = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->b_cool));
        c.cycles = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->b_cycles));
        if (c.burn_s <= 0) c.burn_s = 60;
    } else {
        c.burn_s = 0;   /* until stopped (capped); GPU only: until the GPU part ends */
        c.cool_s = 0;
    }
    if (cpu && !n) {
        gtk_widget_error_bell(w->win);
        snprintf(w->st.status, sizeof w->st.status, "Not started: tick at least one CPU, or untick CPU load to test only the GPU");
        render_burn(w);
        return;
    }
    if (!cpu && !gb && !cmd && !side) {
        gtk_widget_error_bell(w->win);
        snprintf(w->st.status, sizeof w->st.status, "Not started: tick CPU load, GPU Burnin, a custom GPU command, or set a memory / sync / disk load");
        render_burn(w);
        return;
    }
    if (cmd) {
        snprintf(g_gpucmd, sizeof g_gpucmd, "%s", gtk_entry_get_text(GTK_ENTRY(w->b_gpucmd)));
        settings_save();
        c.gpu_cmd = *g_gpucmd ? g_gpucmd : NULL;
        if (!c.gpu_cmd && !cpu) { gtk_widget_error_bell(w->win); return; }
        if (c.gpu_cmd && !gpu_cmd_ok(w, c.gpu_cmd)) return;
        c.gpu_follow = 1;   /* as before 2.3.1: the command pauses in each cool phase */
    }
    w->gb_used = 0;
    if (gb) {
        char hint[300], devname[300], bk[80], why[300], pci[16] = "", when[200];
        int rchoice = GB_ROCM_ASK;   /* 4.0: ROCm (HIP and OpenCL) on RDNA4: this run's answer */
        int sel = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gp_dev)), back = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gb_back)) - 1;
        int dev = sel <= 0 ? -1 : sel == 1 ? GPUBURN_ALL : sel - 2, prec = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gb_prec)) == 1 ? GP_FP64 : GP_FP32;
        int sync = cpu && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gbsync));
        double secs, limit, mins;
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->b_gbtime));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->gb_limit));
        mins = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->b_gbtime));
        limit = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->gb_limit));
        if (back >= 0 && !gb_table[back]->available(hint, sizeof hint)) {   /* dlopen only */
            snprintf(w->st.status, sizeof w->st.status, "Not started - not available: %s %.100s", gb_name[back], hint);
            render_burn(w);
            return;
        }
        if (back == GB_CUDA) ctk_maybe_ask(GTK_WINDOW(w->win), 0);   /* once: the optional NVIDIA CUDA toolkit */

        if (dev >= 0) {   /* a GPU picked from the (Vulkan) list */
            if (back < 0) back = GB_VULKAN;   /* Auto + a picked GPU: the list's own back end */
            if (back != GB_VULKAN) {   /* HIP / CUDA / OpenCL find the same card by its PCI address after Yes */
                if (dev >= GPU_MAXDEV || !w->gp_pci[dev][0]) {
                    snprintf(w->st.status, sizeof w->st.status, "Not started: the Vulkan driver does not report this GPU's PCI address - "
                                                                "choose \"The first GPU\" or the Vulkan back end");
                    render_burn(w);
                    return;
                }
                snprintf(pci, sizeof pci, "%s", w->gp_pci[dev]);
                dev = -1;
            }
        }
        /* 4.0 (owner): ROCm (HIP and OpenCL) on RDNA4 has hung the GPU: ask before anything is opened on it, whenever HIP or OpenCL could
           be used (picked, or Auto falling through to them). HIP is told from /sys alone (no HIP start); OpenCL from its platform list in a
           child. The answer belongs to this run (its child's command line) and to nothing else */
        {
            int rl = rocm_burn_check(back, pci, w->win, w);
            if (rl < 0) return;   /* the window was closed while the check ran: w is freed, touch nothing */
            if (rl) rchoice = rocm_ask_user() ? GB_ROCM_ALLOW : GB_ROCM_AVOID;
        }
        if (sync && timed) { secs = c.burn_s + 30; c.gpu_follow = 1; snprintf(when, sizeof when, "during each CPU burn phase (it pauses while the CPUs cool)"); }
        else if (sync) { secs = 86400; c.gpu_follow = 1; snprintf(when, sizeof when, "until you press Stop, like the CPU load"); }
        else {
            secs = mins * 60 < 1 ? 60 : mins * 60 > 86400 ? 86400 : mins * 60;
            c.gpu_follow = 0;
            snprintf(when, sizeof when, "for %.0f minute%s from Start%s", secs / 60, secs == 60 ? "" : "s",
                     cpu ? " (it ends with the CPU run at the latest)"
                         : side && timed ? " (it ends with the memory / sync / disk loads' burn time at the latest)" : "");
        }
        if (!gb_child_argv(w, back < 0 ? GPUBURN_AUTO : back, dev, pci, prec, secs, limit, rchoice, why, sizeof why)) {
            snprintf(w->st.status, sizeof w->st.status, "Not started: %.150s", why);
            render_burn(w);
            return;
        }
        c.gpu_argv = w->gb_argv;
        c.gpu_label = "GPU Burnin (built-in)";
        c.gpu_cmd = NULL;
        w->gb_used = 1;
        snprintf(bk, sizeof bk, "%s", back < 0 ? "Vulkan (or the first back end that has a GPU)" : gb_name[back]);
        if (dev == GPUBURN_ALL) snprintf(devname, sizeof devname, "every GPU of that back end");
        else if (sel >= 2) {
            gchar *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(w->gp_dev));
            snprintf(devname, sizeof devname, "%.250s", t ? t : "the chosen GPU");
            g_free(t);
        } else snprintf(devname, sizeof devname, "the first GPU");
        snprintf(gpuask, sizeof gpuask,
            "GPU Burnin keeps %s fully busy through %s %s with large %s matrix multiplications, and counts every wrong result. "
            "The GPU draws a lot of power and gets hot; close games and other GPU programs first. A bad GPU overclock or undervolt "
            "can crash the PC or the display driver under this load, and a weak power supply or poor cooling can make the PC shut "
            "down. It stops by itself at %.0f °C (hotspot / junction when the card reports it, else edge), on a driver error, when "
            "the GPU stops answering, and on Stop. SRS never changes clocks, voltages or fans.",
            devname, bk, when, prec == GP_FP64 ? "FP64" : "FP32", limit);
        g_sb_back = back < 0 ? 0 : back + 1;
        g_sb_prec = prec == GP_FP64;
        g_sb_limit = (int)limit;
        g_sb_gpumin = (int)mins;
        g_sb_sync = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->b_gbsync));
    }
    g_sb_gpu = gb;
    g_sb_until = !timed;
    settings_save();
    if (!getenv("SRS_TEST_NOCONFIRM")) {   /* SIV-style warning before making CPUs / the GPU 100% busy */
        char msg[2600];
        GtkWidget *m;
        int ok;
        if (cpu) snprintf(msg, sizeof msg, "This will make %d CPU%s 100%% busy %s. The CPU load stops automatically if the hottest CPU sensor "
                          "reaches %.0f°C, or on Stop / closing this window.", n, n == 1 ? "" : "s",
                          timed ? "for the configured burn time" : "until you press Stop", c.temp_limit_c);
        else if (gb || cmd) snprintf(msg, sizeof msg, side ? "No CPU load: only the GPU and the memory / sync / disk loads below are tested."
                                                          : "No CPU load: only the GPU is tested.");
        else snprintf(msg, sizeof msg, "No CPU or GPU load: only the memory / sync / disk loads below run, %s.",
                      timed ? "for the configured burn time" : "until you press Stop");
        if (side) {   /* 2.7: name every side load, and the disk wear they cause */
            size_t k = strlen(msg);
            k += snprintf(msg + k, sizeof msg - k, "\n\nAlso:");
            if (c.mem_workers > 0)
                k += snprintf(msg + k, sizeof msg - k, "\n- Memory load: %d x %d MB, written and read back over and over.", c.mem_workers, c.mem_mb);
            if (c.sync_workers > 0)
                k += snprintf(msg + k, sizeof msg - k, "\n- Sync load: %d worker%s flushing a small file to the disk over and over.",
                              c.sync_workers, c.sync_workers == 1 ? "" : "s");
            if (c.disk_workers > 0)
                k += snprintf(msg + k, sizeof msg - k, "\n- Disk write load: %d x %d MB written over and over in %.200s.\n  An SSD wears with every "
                              "write: a fast NVMe drive can take 1-2 TB in 15 minutes, a noticeable share of its rated life. Run it "
                              "briefly, or on a drive you do not mind wearing out.",
                              c.disk_workers, c.disk_mb, c.disk_dir ? c.disk_dir : "~/.cache/srs");
        }
        if (*gpuask) { size_t k = strlen(msg); snprintf(msg + k, sizeof msg - k, "\n\n%s", gpuask); }
        else if (c.gpu_cmd) { size_t k = strlen(msg); snprintf(msg + k, sizeof msg - k, "\n\nThe custom GPU command will run too: %.300s", c.gpu_cmd); }
        { size_t k = strlen(msg); snprintf(msg + k, sizeof msg - k, "\n\nStart now?"); }
        m = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "%s", msg);
        gtk_window_set_title(GTK_WINDOW(m), cpu && (gb || cmd) ? "Start CPU and GPU load?" : cpu ? "Start CPU load?" : (gb || cmd) ? "Start GPU load?" : "Start load?");
        ok = gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_OK;
        gtk_widget_destroy(m);
        if (!ok) { w->gb_used = 0; return; }
    }
    if (getenv("SRS_TEST_MAXSECS")) c.cap_s = atof(getenv("SRS_TEST_MAXSECS"));   /* test hook: hard cap */
    w->nhist = 0;
    if (burn_start(&c) != 0) w->gb_used = 0;
    else { bench_lock_take("Stress & Burnin"); load_ui_update(); }
    burn_timer(w);
}

static void on_burn_stop(GtkWidget *x, gpointer data) { (void)x; burn_stop(); burn_timer(data); }
/* tests: SRS_TEST_BURN_AUTOSTART=N presses Start once the window is up, with only the first N CPUs ticked (0 = none) */
static gboolean burn_autostart(gpointer data)
{
    swin *w = data;
    int i, n = atoi(getenv("SRS_TEST_BURN_AUTOSTART"));
    if (!g_ptr_array_find(g_wins, w, NULL)) return G_SOURCE_REMOVE;
    for (i = 0; i < w->nb_cpu; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_cpu[i]), i < n);
    if (getenv("SRS_TEST_LIMITS")) {   /* tests: "CPU,GPU" stop limits typed in just before Start */
        int lc = 0, lg = 0;
        if (sscanf(getenv("SRS_TEST_LIMITS"), "%d,%d", &lc, &lg) == 2) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->b_limit), lc);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->gb_limit), lg);
        }
    }
    on_burn_start(NULL, w);
    return G_SOURCE_REMOVE;
}
static void on_burn_all(GtkWidget *x, gpointer data)
{
    swin *w = data;
    int i, on = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(x), "on"));
    for (i = 0; i < w->nb_cpu; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_cpu[i]), on);
}

static GtkWidget *spin(double lo, double hi, double step, double val)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    return s;
}

/* All Cores: on = every logical CPU for this run (threads = all, "1 thread only" off; on Stress & Burnin every CPU ticked),
   off = the values the page had before. Nothing is saved: the page's own setting stays as it was. */
static void on_allcores(GtkToggleButton *tb, gpointer data)
{
    swin *w = data;
    int on = gtk_toggle_button_get_active(tb), i;
    if (w->kind == W_BURN) {
        for (i = 0; i < w->nb_cpu; i++) {
            GtkToggleButton *c = GTK_TOGGLE_BUTTON(w->b_cpu[i]);
            if (on) {
                g_object_set_data(G_OBJECT(c), "allcores-saved", GINT_TO_POINTER(gtk_toggle_button_get_active(c) + 1));
                gtk_toggle_button_set_active(c, TRUE);
            } else if (g_object_get_data(G_OBJECT(c), "allcores-saved"))
                gtk_toggle_button_set_active(c, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(c), "allcores-saved")) - 1);
        }
        if (w->b_selall) gtk_widget_set_sensitive(w->b_selall, !on);
        if (w->b_deselall) gtk_widget_set_sensitive(w->b_deselall, !on);
        return;
    }
    if (w->bm_threads) {
        GtkSpinButton *sp = GTK_SPIN_BUTTON(w->bm_threads);
        if (on) {
            gtk_spin_button_update(sp);
            g_object_set_data(G_OBJECT(sp), "allcores-saved", GINT_TO_POINTER(gtk_spin_button_get_value_as_int(sp)));
            gtk_spin_button_set_value(sp, burn_ncpu());
        } else if (g_object_get_data(G_OBJECT(sp), "allcores-saved"))
            gtk_spin_button_set_value(sp, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(sp), "allcores-saved")));
        gtk_widget_set_sensitive(w->bm_threads, !on);
    }
    if (w->cp_single) {
        GtkToggleButton *c = GTK_TOGGLE_BUTTON(w->cp_single);
        if (on) {
            g_object_set_data(G_OBJECT(c), "allcores-saved", GINT_TO_POINTER(gtk_toggle_button_get_active(c) + 1));
            gtk_toggle_button_set_active(c, FALSE);
        } else if (g_object_get_data(G_OBJECT(c), "allcores-saved"))
            gtk_toggle_button_set_active(c, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(c), "allcores-saved")) - 1);
        gtk_widget_set_sensitive(w->cp_single, !on);
    }
}

static int allcores_on(swin *w) { return w->allcores && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->allcores)); }

static GtkWidget *allcores_btn(swin *w)
{
    char tip[320];
    static GtkCssProvider *css;
    if (!css) {   /* pressed = the theme's selection colour, so "on" is plain to see in light and dark */
        css = gtk_css_provider_new();
        gtk_css_provider_load_from_data(css, "button.srs-allcores:checked { background-image: none; background-color: @theme_selected_bg_color; "
                                             "color: @theme_selected_fg_color; }", -1, NULL);
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    w->allcores = gtk_toggle_button_new_with_mnemonic("All Cores (Ma_x)");
    gtk_style_context_add_class(gtk_widget_get_style_context(w->allcores), "srs-allcores");
    snprintf(tip, sizeof tip, "Use every logical CPU (%d) for this run only (your saved thread count is kept)%s", burn_ncpu(),
             w->kind == W_BENCH && (w->sub == BK_CRYPTO || w->sub == BK_COMPUTE || w->sub == BK_WORK)
                 ? ". Only the all-threads pass runs: the 1-thread column is skipped, so it takes about half the time" : "");
    gtk_widget_set_tooltip_text(w->allcores, tip);
    gtk_widget_set_valign(w->allcores, GTK_ALIGN_CENTER);
    g_signal_connect(w->allcores, "toggled", G_CALLBACK(on_allcores), w);
    return w->allcores;
}

static void build_burn(swin *w, GtkWidget *vb)
{
    GtkWidget *grid = gtk_grid_new(), *cpus = gtk_flow_box_new(), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *b, *swap;
    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *grow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *gline = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *irow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    int i, ncpu = burn_ncpu(), k;
    gtk_grid_set_column_spacing(GTK_GRID(grid), w->embedded ? 6 : 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), w->embedded ? 1 : 4);
    /* row 0: the CPU part */
    w->b_cpuon = gtk_check_button_new_with_mnemonic("C_PU load");
    gtk_widget_set_tooltip_text(w->b_cpuon, "Make the ticked CPUs 100 % busy. Untick it to test only the GPU.");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_cpuon), TRUE);
    w->b_timed = gtk_radio_button_new_with_mnemonic(NULL, "T_imed (burn / cool, Pass or Fail)");
    w->b_until = gtk_radio_button_new_with_mnemonic_from_widget(GTK_RADIO_BUTTON(w->b_timed), "_Until Stop");
    gtk_widget_set_tooltip_text(w->b_timed, "CPU Burnin: run for the Burn Time, rest for the Cool Time, repeat for the Cycles, then Pass or Fail.");
    gtk_widget_set_tooltip_text(w->b_until, "CPU Stress: keep the CPUs busy until you press Stop (safety cap 750 hours).");
    if (g_sb_until) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_until), TRUE);
    gtk_grid_attach(GTK_GRID(grid), w->b_cpuon, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), w->b_timed, 1, 0, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), w->b_until, 3, 0, 1, 1);
    /* row 1: timed settings */
    gtk_box_pack_start(GTK_BOX(trow), lbl("Burn Time"), FALSE, FALSE, 0);
    w->b_time = spin(0, 750, 1, 15);
    gtk_box_pack_start(GTK_BOX(trow), w->b_time, FALSE, FALSE, 0);
    w->b_hours = gtk_check_button_new_with_label("Hours");
    gtk_widget_set_tooltip_text(w->b_hours, "Burn Time in hours (otherwise minutes)");
    gtk_box_pack_start(GTK_BOX(trow), w->b_hours, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(trow), lbl("Cool Time"), FALSE, FALSE, 0);
    w->b_cool = spin(0, 900, 5, 60);
    gtk_box_pack_start(GTK_BOX(trow), w->b_cool, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(trow), lbl("s   Cycles"), FALSE, FALSE, 0);
    w->b_cycles = spin(1, 99, 1, 1);
    gtk_box_pack_start(GTK_BOX(trow), w->b_cycles, FALSE, FALSE, 0);
    w->b_timedrow = trow;
    gtk_grid_attach(GTK_GRID(grid), trow, 1, 1, 6, 1);
    /* row 2: temperature and Same / Swap */
    gtk_grid_attach(GTK_GRID(grid), lbl("CPU temperature limit °C"), 0, 2, 1, 1);
    w->b_limit = spin(50, LIMIT_MAX, 1, g_sb_cpulimit);
    gtk_widget_set_tooltip_text(w->b_limit, "The CPU part stops by itself when the hottest CPU sensor reaches this temperature. "
                                            "SRS asks once before it accepts a limit over 100 °C (up to 110).");
    gtk_grid_attach(GTK_GRID(grid), w->b_limit, 1, 2, 1, 1);
    w->b_same = gtk_radio_button_new_with_label(NULL, "Same CPU");
    swap = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(w->b_same), "Swap CPU (affinity test)");
    gtk_grid_attach(GTK_GRID(grid), w->b_same, 2, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), swap, 3, 2, 2, 1);
    w->b_cpurow = swap;
    {   /* 2.7: what each CPU thread runs */
        GtkWidget *lrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        static const char *const tips[BURN_NWL] = {
            "Whetstone: the classic floating-point benchmark; the rating per thread is in MWIPS. It does not check its results.",
            "Matrix multiply: double-precision matrix multiplications with the CPU's widest vector units (AVX-512 or AVX2 with FMA, or SSE2) - "
            "the hottest load, the one to test a curve optimiser / undervolt or an overclock with. Every result is checked; a wrong "
            "one fails the run.",
            "SHA-256: hashing with the CPU's SHA instructions when it has them (integer units). Every digest is checked.",
            "Square root: square roots of whole-number squares, every result checked (the classic \"stress -c\" load)." };
        w->b_load = gtk_combo_box_text_new();
        for (k = 0; k < BURN_NWL; k++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->b_load), burn_wl_name[k]);
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->b_load), g_sb_load);
        gtk_widget_set_tooltip_text(w->b_load, tips[g_sb_load]);
        g_signal_connect(w->b_load, "changed", G_CALLBACK(on_load_changed), (gpointer)tips);
        gtk_box_pack_start(GTK_BOX(lrow), lbl("CPU load"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(lrow), w->b_load, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid), lrow, 5, 2, 2, 1);
    }
    /* row 3: the built-in GPU Burnin */
    w->b_gb = gtk_check_button_new_with_mnemonic("_GPU Burnin (built-in)");
    gtk_widget_set_tooltip_text(w->b_gb, "Load the graphics card too, with SRS's own GPU Burnin: large matrix multiplications that count every "
                                         "wrong result (Vulkan, ROCm / HIP, CUDA or OpenCL). It runs as its own process, so a GPU driver "
                                         "that hangs cannot freeze SRS.");
    gtk_grid_attach(GTK_GRID(grid), w->b_gb, 0, 3, 1, 1);
    gtk_box_pack_start(GTK_BOX(grow), lbl("Back end"), FALSE, FALSE, 0);
    w->gb_back = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_back), "Auto (Vulkan)");
    for (k = 0; k < GB_N; k++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_back), gb_name[k]);   /* gpu_av_start marks the missing ones */
    gtk_combo_box_set_active(GTK_COMBO_BOX(w->gb_back), g_sb_back >= 0 && g_sb_back <= GB_N ? g_sb_back : 0);
    gtk_widget_set_tooltip_text(w->gb_back, "Vulkan works with every modern GPU driver. ROCm / HIP is AMD's compute platform, CUDA NVIDIA's "
                                            "(or ZLUDA on AMD), OpenCL the older cross-vendor one. Auto = Vulkan when it has a GPU.");
    g_signal_connect(w->gb_back, "changed", G_CALLBACK(on_gpu_back), w);
    gtk_box_pack_start(GTK_BOX(grow), w->gb_back, FALSE, FALSE, 0);
    gpu_device_combo(w, grow);
    w->gb_prec = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_prec), "FP32");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_prec), "FP64");
    gtk_combo_box_set_active(GTK_COMBO_BOX(w->gb_prec), g_sb_prec ? 1 : 0);
    gtk_widget_set_tooltip_text(w->gb_prec, "FP32 (single precision) loads most GPUs hardest. FP64 checks the double-precision units, slow on most gaming cards.");
    gtk_box_pack_start(GTK_BOX(grow), w->gb_prec, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(grow), lbl("Stop at °C"), FALSE, FALSE, 0);
    w->gb_limit = spin(50, LIMIT_MAX, 1, g_sb_limit);
    gtk_widget_set_tooltip_text(w->gb_limit, "GPU Burnin ends by itself when the GPU reaches this temperature (hotspot / junction when the card reports it, else edge). "
                                             "SRS asks once before it accepts a limit over 100 °C (up to 110).");
    gtk_box_pack_start(GTK_BOX(grow), w->gb_limit, FALSE, FALSE, 0);
    /* row 4: device, back end, precision and limit sit in a "GPU options" expander, closed by default
       (Auto back end, the first GPU, FP32, 100 °C) */
    w->b_gbrow = gtk_expander_new_with_mnemonic("GPU optio_ns (back end, GPU, precision, temperature limit)");
    gtk_expander_set_expanded(GTK_EXPANDER(w->b_gbrow), g_sb_gpuopts);
    gtk_container_add(GTK_CONTAINER(w->b_gbrow), grow);
    g_signal_connect(w->b_gbrow, "notify::expanded", G_CALLBACK(on_gb_expander), NULL);
    gtk_grid_attach(GTK_GRID(grid), w->b_gbrow, 1, 4, 6, 1);
    /* row 3, beside the GPU Burnin box: how long the GPU part runs */
    gtk_box_pack_start(GTK_BOX(gline), lbl("Time (min)"), FALSE, FALSE, 0);
    w->b_gbtime = spin(1, 1440, 1, g_sb_gpumin >= 1 && g_sb_gpumin <= 1440 ? g_sb_gpumin : 15);
    gtk_widget_set_tooltip_text(w->b_gbtime, "How long the GPU part runs, from Start. 1 minute is a quick check; 10-30 minutes checks a GPU "
                                             "overclock or undervolt properly. It always ends with the CPU run at the latest.");
    gtk_box_pack_start(GTK_BOX(gline), w->b_gbtime, FALSE, FALSE, 0);
    w->b_gbsync = gtk_check_button_new_with_label("Sync to CPU stress time");
    gtk_widget_set_tooltip_text(w->b_gbsync, "Run the GPU exactly as long as the CPU load: Until Stop - until you press Stop; "
                                             "Timed - during each burn phase, pausing while the CPUs cool.");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_gbsync), g_sb_sync);
    gtk_box_pack_start(GTK_BOX(gline), w->b_gbsync, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), gline, 1, 3, 6, 1);
    /* row 5: the custom command (any GPU stress program) */
    w->b_gpu = gtk_check_button_new_with_mnemonic("Custo_m GPU command:");
    gtk_widget_set_tooltip_text(w->b_gpu, "Run your own GPU stress program instead of the built-in GPU Burnin (for example gpu-burn-rocm). "
                                          "It pauses in each cool phase and stops with the run.");
    w->b_gpucmd = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(w->b_gpucmd), g_gpucmd);
    gtk_entry_set_placeholder_text(GTK_ENTRY(w->b_gpucmd), "e.g. gpu-burn-rocm 600  (none by default)");
    gtk_widget_set_hexpand(w->b_gpucmd, TRUE);
    gtk_grid_attach(GTK_GRID(grid), w->b_gpu, 0, 5, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), w->b_gpucmd, 1, 5, 6, 1);
    w->gb_info = lbl("Checking which GPU back ends are installed...");
    gtk_box_pack_start(GTK_BOX(irow), w->gb_info, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), irow, 1, 6, 6, 1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_gb), g_sb_gpu);
    {   /* 2.7, row 7: the side loads, in an expander closed by default (all 0 = off) */
        GtkWidget *sb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4), *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(r1), lbl("Memory workers"), FALSE, FALSE, 0);
        w->b_mem = spin(0, 32, 1, g_sb_mem);
        gtk_widget_set_tooltip_text(w->b_mem, "Each memory worker writes its own block of memory and reads it back, over and over; a wrong "
                                              "value read back fails the run. All workers together may use up to 75 % of the free memory. "
                                              "Use blocks bigger than the CPU's cache (256 MB or more) so the data really goes to the RAM.");
        gtk_box_pack_start(GTK_BOX(r1), w->b_mem, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r1), lbl("x  MB"), FALSE, FALSE, 0);
        w->b_memmb = spin(16, BURN_MEM_MB_MAX, 16, g_sb_memmb);
        gtk_box_pack_start(GTK_BOX(r1), w->b_memmb, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r1), lbl("   Sync workers"), FALSE, FALSE, 0);
        w->b_sync = spin(0, 16, 1, g_sb_syncw);
        gtk_widget_set_tooltip_text(w->b_sync, "Each sync worker rewrites 64 KB of a file and flushes it to the disk, over and over "
                                               "(the file system's journal and the drive's cache flushes).");
        gtk_box_pack_start(GTK_BOX(r1), w->b_sync, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("Disk write workers"), FALSE, FALSE, 0);
        w->b_disk = spin(0, 16, 1, g_sb_disk);
        gtk_widget_set_tooltip_text(w->b_disk, "Each disk worker writes a file of this size over and over (data that cannot be compressed), "
                                               "flushed to the disk every 16 MB. It needs that much free space plus 1 GB. An SSD wears with "
                                               "every write: a fast NVMe drive can take 1-2 TB in 15 minutes, so run it briefly. A folder in "
                                               "/tmp (RAM) fills the memory instead of testing a drive.");
        gtk_box_pack_start(GTK_BOX(r2), w->b_disk, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("x  MB"), FALSE, FALSE, 0);
        w->b_diskmb = spin(16, BURN_DISK_MB_MAX, 64, g_sb_diskmb);
        gtk_box_pack_start(GTK_BOX(r2), w->b_diskmb, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("   in folder"), FALSE, FALSE, 0);
        w->b_diskdir = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(w->b_diskdir), g_sb_diskdir);
        gtk_entry_set_placeholder_text(GTK_ENTRY(w->b_diskdir), "~/.cache/srs");
        gtk_widget_set_tooltip_text(w->b_diskdir, "Where the sync and disk files go: the drive to test. The files have no name in the folder "
                                                  "and are gone when the run ends.");
        gtk_widget_set_hexpand(w->b_diskdir, TRUE);
        gtk_box_pack_start(GTK_BOX(r2), w->b_diskdir, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(sb), r1, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(sb), r2, FALSE, FALSE, 0);
        w->b_side = gtk_expander_new_with_mnemonic("Memory, s_ync and disk loads (run beside the CPU and GPU loads, or on their own)");
        gtk_expander_set_expanded(GTK_EXPANDER(w->b_side), g_sb_sideopts);
        gtk_container_add(GTK_CONTAINER(w->b_side), sb);
        g_signal_connect(w->b_side, "notify::expanded", G_CALLBACK(on_side_expander), NULL);
        g_signal_connect(w->b_mem, "value-changed", G_CALLBACK(on_burn_opt), w);    /* Timed follows the side loads too */
        g_signal_connect(w->b_sync, "value-changed", G_CALLBACK(on_burn_opt), w);
        g_signal_connect(w->b_disk, "value-changed", G_CALLBACK(on_burn_opt), w);
        gtk_grid_attach(GTK_GRID(grid), w->b_side, 0, 7, 7, 1);
    }
    gtk_box_pack_start(GTK_BOX(vb), grid, FALSE, FALSE, 0);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(cpus), 16);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(cpus), ncpu < 8 ? (ncpu < 1 ? 1 : ncpu) : 8);   /* its height is asked at the narrowest */
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(cpus), GTK_SELECTION_NONE);
    w->nb_cpu = ncpu;
    for (i = 0; i < ncpu; i++) {
        char nm[32];
        snprintf(nm, sizeof nm, "CPU-%d", i);
        w->b_cpu[i] = gtk_check_button_new_with_label(nm);
        gtk_widget_set_tooltip_text(w->b_cpu[i], "Make this CPU busy or idle");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->b_cpu[i]), TRUE);
        gtk_container_add(GTK_CONTAINER(cpus), w->b_cpu[i]);
    }
    gtk_box_pack_start(GTK_BOX(vb), cpus, FALSE, FALSE, 0);
    b = sbtn("_Select All"); g_object_set_data(G_OBJECT(b), "on", GINT_TO_POINTER(1)); g_signal_connect(b, "clicked", G_CALLBACK(on_burn_all), w);
    gtk_widget_set_tooltip_text(b, "Select all the Worker Threads");
    gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    w->b_selall = b;
    b = sbtn("_Deselect All"); g_object_set_data(G_OBJECT(b), "on", GINT_TO_POINTER(0)); g_signal_connect(b, "clicked", G_CALLBACK(on_burn_all), w);
    gtk_widget_set_tooltip_text(b, "Deselect all the Worker Threads");
    gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    w->b_deselall = b;
    gtk_box_pack_start(GTK_BOX(row), allcores_btn(w), FALSE, FALSE, 0);
    w->b_start = sbtn("S_tart");
    g_signal_connect(w->b_start, "clicked", G_CALLBACK(on_burn_start), w);
    gtk_box_pack_start(GTK_BOX(row), w->b_start, FALSE, FALSE, 0);
    w->b_stop = sbtn("St_op");
    g_signal_connect(w->b_stop, "clicked", G_CALLBACK(on_burn_stop), w);
    gtk_box_pack_start(GTK_BOX(row), w->b_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), lbl("  Nothing starts until you press Start and confirm. Stop ends all load (a disk write finishes its last flush first)."), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
    g_signal_connect(w->b_cpuon, "toggled", G_CALLBACK(on_burn_opt), w);
    g_signal_connect(w->b_timed, "toggled", G_CALLBACK(on_burn_opt), w);
    g_signal_connect(w->b_gb, "toggled", G_CALLBACK(on_burn_opt), w);
    g_signal_connect(w->b_gbsync, "toggled", G_CALLBACK(on_burn_opt), w);
    g_signal_connect(w->b_gpu, "toggled", G_CALLBACK(on_burn_opt), w);
    g_signal_connect(w->b_limit, "value-changed", G_CALLBACK(on_limit), w);
    g_signal_connect(w->gb_limit, "value-changed", G_CALLBACK(on_limit), w);
    g_signal_connect(w->gb_back, "changed", G_CALLBACK(on_gb_label), w);
    g_signal_connect(w->gb_prec, "changed", G_CALLBACK(on_gb_label), w);
    gb_opts_label(w);
    burn_sens(w);
    gpu_av_start(w);
}

/* ======================================================================
 * Benchmark / IPI / Latency window (runs on a worker thread, never automatically)
 * ====================================================================== */
typedef struct {
    swin *w;
    int sub, mode, cpus, rounds, threads, algo, rc, profile, allow_usb, stopped;
    int isa, single;                      /* CPU Compute: code path, 1 thread only (Everyday Work too) */
    int all_only;                         /* All Cores on: Crypto / Compute / Everyday Work run the all-threads pass only */
    unsigned groups, libs;                /* Everyday Work: test groups, compression libraries */
    int net_local, net_internet, ipv;     /* Network: loopback part, internet part (only after its own yes), IP version */
    int device;                           /* GPU windows: device index, -1 = default */
    double secs, limit, size_mb;
    int large;                            /* 4.1: GPU Compute: gpucmp_cfg.large_n */
    int slc;                              /* 4.2: Storage: the SLC cache size test instead of the speed test */
    int ccd;                              /* 4.3 Run on (CPU Benchmark, Cache & Memory): X3D_RUN_ALL = the whole CPU, 0 / 1 = that CCD */
    long max;
    size_t digits;
    char *dir, why[1024];   /* (fix round 3, F-2: the whole ROCm refusal) */
    volatile int cancel;
    GArray *rec;            /* 4.3 Task 33b: what the engine rendered, op by op with its colours (rec_new; NULL for the
                               GPU Compute comparison, whose engine runs in a child process); freed by bench_done */
} benchjob;

/* the result file (bench-<name>.txt), window title and guide item of each benchmark window */
static const char *bk_result(int sub, int mode)
{
    switch (sub) {
    case BK_IPI: return "ipi-delay";
    case BK_LAT: return "latency";
    case BK_PI: return "pi";
    case BK_CRYPTO: return "crypto";
    case BK_PRIME: return "prime";
    case BK_CACHEMEM: return "cachemem";
    case BK_STORAGE: return "storage";
    case BK_OSLAT: return "os-latency";
    case BK_COMPUTE: return "compute";
    case BK_WORK: return "work";
    case BK_NET: return "net";
    case BK_GPU: return "gpu";
    case BK_GPUBURN: return "gpuburn";
    case BK_GPUCOMPARE: return "gpucompare";
    default: return mode < 0 ? "benchmark" : bench_mode_id((bench_mode)mode);
    }
}
/* 4.2: the Storage window's result file follows its Test choice (only for BK_STORAGE: st_mode is NULL elsewhere) */
static const char *st_result(const swin *w)
{
    return w->st_mode && gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_mode)) == 1 ? "storage-slc" : "storage";
}
static const char *bk_title(int sub)
{
    static const char *const t[] = { "Benchmark", "IPI Delay", "Latency", "SRS Pi", "Crypto Benchmark", "Prime Sieve", "Cache & Memory", "Storage Benchmark",
                                       "OS Latency", "CPU Compute", "Everyday Work", "Network Benchmark", "GPU Benchmark", "GPU Burnin", "GPU Compute Comparison" };
    return sub >= 0 && sub <= BK_LAST ? t[sub] : "Benchmark";
}
static const char *bk_item(int sub)
{
    static const char *const t[] = { "benchmark", "ipi-delay", "latency", "srs-pi", "crypto-bench", "prime-sieve", "cache-memory", "storage-bench",
                                       "os-latency", "cpu-compute", "everyday-work", "net-bench", "gpu-bench", "gpu-burnin", "gpu-compare" };
    return sub >= 0 && sub <= BK_LAST ? t[sub] : "benchmark";
}

/* ---- one load at a time (2.5): while a benchmark or Stress & Burnin runs, every other page's Run / Start waits ---- */
static const char *g_load_name;   /* the running benchmark's title, NULL = none (Stress & Burnin: burn_active()) */

static const char *load_running(void)
{
    if (g_bench_busy) return g_load_name ? g_load_name : "A benchmark";
    if (burn_active()) return "Stress & Burnin";
    if (cc_active()) return "Core Cycler";   /* 3.2 */
    if (ctw_checks_busy()) return "A CPU check";   /* (4.0 integrator, named exception: a CPU check is a load, so bench.lock stays held) */
    if (cpw_check_active && cpw_check_active()) return "A CPU check";   /* (4.0 integrator, named exception: D's Check this CO run is a load, so bench.lock stays held) */
    if (cor_active()) return "CO Search";   /* 4.0 A */
    if (mtest_active()) return "Memory Test";   /* 4.0 */
    return NULL;
}

/* 4.0 (Task 11): is a heavy load running in ANY SRS process (this window's other pages, another window, the command line)?
   lg_blocked's plain reason for a page of that kind, first letter capital; NULL = free. This is a READ of the lock files:
   it never decides whether this process holds bench.lock (load_running, this process's own loads, does: L10) */
static const char *gate_why(int kind)
{
    static char b[320];
    if (!lg_blocked(kind, b, sizeof b)) return NULL;
    if (b[0] >= 'a' && b[0] <= 'z') b[0] = (char)(b[0] - 'a' + 'A');
    return b;
}
/* the load kind of a Benchmarks & Stress page: the GPU pages are GPU tests, every other one a benchmark */
static int bk_kind(int sub) { return sub == BK_GPU || sub == BK_GPUBURN || sub == BK_GPUCOMPARE ? LG_GPU : LG_BENCH; }

/* the Run / Start buttons of every page that is not the running one: greyed with the reason in the tooltip */
static void load_ui_update(void)
{
    const char *busy = load_running();
    char tip[320], kw[2][320];   /* gate_why for the benchmark (0) and GPU (1) pages: asked once in this pass, not once per page */
    int asked[2] = { 0, 0 };
    guint i;
    if (busy) snprintf(tip, sizeof tip, "%s is running - wait for it or press Stop on its page", busy);
    for (i = 0; g_wins && i < g_wins->len; i++) {
        swin *w = g_ptr_array_index(g_wins, i);
        const char *hw = NULL;   /* a heavy load somewhere else (4.0) */
        char wtip[320];
        if (w->kind == W_BENCH && w->bm_run && !w->running) {
            int kind = bk_kind(w->sub), k = kind == LG_GPU;
            if (!busy && !asked[k]) { const char *g = gate_why(kind); snprintf(kw[k], sizeof kw[k], "%s", g ? g : ""); asked[k] = 1; }
            if (!busy && kw[k][0]) { hw = kw[k]; snprintf(wtip, sizeof wtip, "%s", hw); }
            gtk_widget_set_sensitive(w->bm_run, !busy && !hw);
            gtk_widget_set_tooltip_text(w->bm_run, busy ? tip : hw ? wtip : NULL);
            if (w->bm_runall) { gtk_widget_set_sensitive(w->bm_runall, !busy && !hw); gtk_widget_set_tooltip_text(w->bm_runall, busy ? tip : hw ? wtip : NULL); }
        } else if (w->kind == W_BURN && w->b_start && !burn_active()) {
            int own = g_bench_busy || cc_active() || cor_active() || mtest_active();
            if (!own && (hw = gate_why(LG_STRESS))) snprintf(wtip, sizeof wtip, "%s", hw);
            gtk_widget_set_sensitive(w->b_start, !own && !hw);
            gtk_widget_set_tooltip_text(w->b_start, own ? tip : hw ? wtip : NULL);
        }
    }
    if (!busy) bench_lock_release();   /* this process's bench.lock, when its run is over (Stress & Burnin ends on its own) */
    if (getenv("SRS_TEST_BENCH_AUTO")) {   /* tests: how many other pages' Run / Start buttons can be pressed now */
        int pages = 0, live = 0;
        for (i = 0; g_wins && i < g_wins->len; i++) {
            swin *w = g_ptr_array_index(g_wins, i);
            GtkWidget *b = w->kind == W_BENCH ? w->bm_run : w->kind == W_BURN ? w->b_start : NULL;
            if (!b || w->running) continue;
            pages++;
            if (gtk_widget_get_sensitive(b)) live++;
            fprintf(stderr, "SRS-TEST: gate %s start=%d tip=%s\n", w->kind == W_BURN ? "stressburn" : bk_result(w->sub, -1),
                    gtk_widget_get_sensitive(b) ? 1 : 0, gtk_widget_get_tooltip_text(b) ? gtk_widget_get_tooltip_text(b) : "");
        }
        fprintf(stderr, "SRS-TEST: load %s other-pages=%d pressable=%d\n", busy ? busy : "none", pages, live);
    }
}

/* every second. While every window is hidden (in the tray) nobody sees the buttons: only this process's bench.lock is looked
   after then, and the buttons are brought up to date before a window shows again (srs_show_all, on_home_show). Starting a
   load never relies on a button's state: its own handler asks the gates again */
static gboolean load_ui_tick(gpointer d)
{
    guint i;
    (void)d;
    for (i = 0; g_wins && i < g_wins->len; i++) {
        swin *w = g_ptr_array_index(g_wins, i);
        if (w->win && gtk_widget_get_visible(w->win)) break;
    }
    if (g_wins && i < g_wins->len) load_ui_update();
    else if (!load_running()) bench_lock_release();
    return G_SOURCE_CONTINUE;
}
static void tray_shown(void);
static void on_home_show(GtkWidget *x, gpointer d) { (void)x; (void)d; load_ui_update(); tray_shown(); }

/* another SRS process (or sysreport-search) holds bench.lock: ask before a second load. 1 = go ahead */
static int load_lock_ok(GtkWindow *parent)
{
    char who[100], q[300];
    int pid = 0, r;
    GtkWidget *d;
    const char *t = getenv("SRS_TEST_LOCK_ANSWER");   /* tests: yes / no without a click */
    if (!bench_lock_other(who, sizeof who, &pid)) return 1;
    snprintf(q, sizeof q, "Another SRS benchmark (%s, PID %d) is running - start anyway?", who, pid);
    if (t) { fprintf(stderr, "SRS-TEST: lock ask: %s -> %s\n", q, t); return !strcmp(t, "yes"); }
    d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO, "%s", q);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Two loads at once skew each other's results (and add up the heat). "
                                             "Wait for the other one to finish, or start anyway.");
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_YES;
}

/* 4.3 Task 33b: a recording's text with every space, tab and line end left out - the window's columns (tab stops) and
   the file's (spaces) differ only there */
static GString *rec_bare(GArray *rec)
{
    GString *t = g_string_new(NULL);
    guint i;
    for (i = 0; rec && i < rec->len; i++) {
        const rop *x = &g_array_index(rec, rop, i);
        const char *p;
        if (x->kind != RO_TEXT || !x->s) continue;
        for (p = x->s; *p; p++) if (!g_ascii_isspace(*p)) g_string_append_c(t, *p);
    }
    return t;
}

/* bench_show_last(name, o) in colour (4.3 Task 33b): when rec - what the engine rendered as the run ended, op by op -
   holds the same text as bench-<name>.txt (spaces aside), rec is shown with the colours the engine gave it (in the
   page's monospace font, as the file always was); otherwise the file, exactly as before. An engine that refused or
   stopped before its result was saved left only a red line (or nothing) in rec, which never matches: the file's older
   result shows, in black. *found = 0: no result file at all (nothing shown). Returns 1 = shown in colour */
static int bench_show_rec(GArray *rec, const char *name, srs_out *o, int *found)
{
    GArray *f = rec_new();
    srs_out fo;
    int have, same = 0;
    guint i;
    memset(&fo, 0, sizeof fo);
    fo.text = rc_text; fo.tab = rc_tab; fo.par = rc_par; fo.tabs = rc_tabs;
    fo.ctx = f;
    fo.gui = 1;
    have = bench_show_last(name, &fo);   /* the file, recorded: compared, and shown as it is when rec does not match */
    if (have && rec && rec->len) {
        GString *a = rec_bare(rec), *b = rec_bare(f);
        same = a->len > 0 && a->len == b->len && !memcmp(a->str, b->str, a->len);
        g_string_free(a, TRUE);
        g_string_free(b, TRUE);
    }
    if (same)
        for (i = 0; i < rec->len; i++) {
            rop x = g_array_index(rec, rop, i);   /* (a copy: the kept recording is shown again later) */
            if (x.kind == RO_TEXT) x.m = 1;
            replay_op(o, &x);
        }
    else for (i = 0; i < f->len; i++) replay_op(o, &g_array_index(f, rop, i));
    g_array_free(f, TRUE);
    if (found) *found = have;
    return same;
}

/* the result of the run that just ended (bench_done): in colour when its recording matches the saved file; the page
   keeps that recording (w->bm_rec) for the Storage page's switch between its two tests. 0 = no result file */
static int bench_show_run(swin *w, benchjob *j, const char *name, srs_out *o)
{
    int found = 0, col = bench_show_rec(j->rec, name, o, &found);
    if (col) {
        if (w->bm_rec) g_array_free(w->bm_rec, TRUE);
        w->bm_rec = j->rec;
        j->rec = NULL;
        snprintf(w->bm_rec_name, sizeof w->bm_rec_name, "%s", name);
    }
    if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: bench %s colours=%d\n", name, col);
    return found;
}

/* tests (SRS_TESTING=1 and SRS_TEST_BENCH_VIEW_DUMP=FILE): a benchmark page's result view as text, each run of text
   after its colour and style, "{teal,b,m}Compared with earlier runs" (b bold, m monospace); spaces, tabs and line ends
   as they are */
static void bench_view_dump(swin *w)
{
    static const char *const cn[C_NCOL] = { "def", "label", "value", "purple", "teal", "orange", "green", "red", "black", "gray" };
    const char *t = getenv("SRS_TESTING"), *path = getenv("SRS_TEST_BENCH_VIEW_DUMP");
    GtkTextIter it, nx, end;
    FILE *f;
    if (!t || strcmp(t, "1") || !path || !*path || !w->buf || !(f = fopen(path, "w"))) return;
    gtk_text_buffer_get_bounds(w->buf, &it, &end);
    while (gtk_text_iter_compare(&it, &end) < 0) {
        GSList *tags = gtk_text_iter_get_tags(&it), *l;
        int col = -1, b = 0, m = 0;
        char *txt, *p;
        for (l = tags; l; l = l->next) {
            char *n = NULL;
            g_object_get(l->data, "name", &n, NULL);
            if (n && n[0] == 'c' && g_ascii_isdigit(n[1]) && !n[2]) col = n[1] - '0';
            else if (n && !strcmp(n, "b")) b = 1;
            else if (n && !strcmp(n, "m")) m = 1;
            g_free(n);
        }
        g_slist_free(tags);
        nx = it;
        if (!gtk_text_iter_forward_to_tag_toggle(&nx, NULL) || gtk_text_iter_compare(&nx, &end) > 0) nx = end;
        txt = gtk_text_buffer_get_text(w->buf, &it, &nx, FALSE);
        for (p = txt; *p && g_ascii_isspace(*p); p++) ;
        if (*p) fprintf(f, "{%s%s%s}", col >= 0 && col < C_NCOL ? cn[col] : "none", b ? ",b" : "", m ? ",m" : "");
        fputs(txt, f);
        g_free(txt);
        it = nx;
    }
    fclose(f);
}

static gboolean bench_done(gpointer data)
{
    benchjob *j = data;
    swin *w = j->w;
    g_bench_busy = 0;
    g_load_name = NULL;
    bench_lock_release();
    if (w && g_ptr_array_find(g_wins, w, NULL)) {
        w->jobw = NULL;
        srs_out o;
        gctx g;
        const char *name = j->slc ? "storage-slc" : bk_result(j->sub, j->mode);
        w->running = 0;
        w->cancelp = NULL;
        if (w->timer) { g_source_remove(w->timer); w->timer = 0; }
        gtk_widget_set_sensitive(w->bm_run, TRUE);
        if (w->st_mode) gtk_widget_set_sensitive(w->st_mode, TRUE);
        if (w->bm_runall) gtk_widget_set_sensitive(w->bm_runall, TRUE);
        if (w->bm_stop) gtk_widget_set_sensitive(w->bm_stop, FALSE);
        if (w->commit_id) { g_source_remove(w->commit_id); w->commit_id = 0; }   /* a live refresh still waiting */
        if (j->sub == BK_GPU || j->sub == BK_GPUCOMPARE) {
            char b[1200];
            snprintf(b, sizeof b, "%s%s", j->rc == 0 ? "Finished" : j->rc == 1 ? "Stopped - the rows not measured stay empty" :
                                          j->rc == 2 ? "Finished - a result was WRONG (see the table)" :
                                          j->rc == -1 ? "Not started: " : "The GPU failed during the run: ", j->rc < 0 ? j->why : "");
            if (j->rc >= 0 && j->why[0]) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, " - note: %s", j->why); }   /* 2.6.0: a back end left out */
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
        } else if (j->slc) {   /* 4.2: the SLC cache size test */
            char b[1200];
            snprintf(b, sizeof b, "%s%s", j->rc == 0 ? "Finished" : j->rc == 1 ? "Stopped - the result so far is shown" :
                                          j->rc == -1 ? "Not started: " : "Finished with an error: ", j->rc < 0 ? j->why : "");
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
        } else if (j->sub == BK_STORAGE || j->sub == BK_NET) {
            char b[1200];
            snprintf(b, sizeof b, "%s%s", j->rc == 0 ? "Finished" : j->rc == 1 ? "Stopped - the rows not measured stay empty" :
                                          j->rc == -1 ? "Not started: " : "Finished with an error: ", j->rc < 0 ? j->why : "");
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
        } else if (j->stopped) gtk_label_set_text(GTK_LABEL(w->bm_status), "Stopped - the empty cells were not measured");
        else if (j->rc == -4) {
            char b[1200];
            snprintf(b, sizeof b, "Not started: %s", j->why);
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
        }
        else
        gtk_label_set_text(GTK_LABEL(w->bm_status), j->rc == -2 ? "Stopped - no result" : j->rc == -3 ? "Not enough memory for this size" :
                                                    j->rc == 1 ? "Finished - the result is WRONG (see Check)" : "Finished");
        out_begin(w, &o, &g, NULL);
        if ((j->sub == BK_GPU || j->sub == BK_GPUCOMPARE) && j->rc == -1) {   /* not started: say why, then the last finished result */
            char b[1200];
            snprintf(b, sizeof b, "Not started: %s. The last finished result is below.", j->why);
            so_err(&o, b);
            so_par(&o);
            if (!bench_show_last(name, &o)) so_note(&o, "No finished run yet.");
        } else if (j->sub == BK_STORAGE || j->sub == BK_NET || j->sub == BK_GPU ||
                   j->sub == BK_GPUCOMPARE) {
            if (!bench_show_run(w, j, name, &o)) so_note(&o, "No result yet.");
        } else if (j->rc == -4) {
            char b[1200];
            snprintf(b, sizeof b, "Not started: %s. The last finished result is below.", j->why);
            so_err(&o, b);
            so_par(&o);
            if (!bench_show_last(name, &o)) so_note(&o, "No finished run yet.");
        } else if (j->rc == -2 || j->rc == -3) {
            so_err(&o, j->rc == -2 ? "Stopped before the end - this run has no result. The last finished result is below."
                                   : "Not enough memory for this size - try a smaller one. The last finished result is below.");
            so_par(&o);
            if (!bench_show_last(name, &o)) so_note(&o, "No finished run yet.");
        } else if (!strcmp(w->id, "numa-speeds")) srs_section_render(srs_section_find("numa-speeds"), &o);   /* the page with the new run */
        else if (!bench_show_run(w, j, name, &o)) so_err(&o, "No result (nothing to run in this mode on this CPU)");
        if (w->plot) gtk_widget_queue_draw(w->plot);
        bench_view_dump(w);
        if (getenv("SRS_TEST_BENCH_AUTO"))
            fprintf(stderr, "SRS-TEST: bench %s done stopped=%d rc=%d run=%d status=%s\n", name, j->stopped, j->rc,
                    gtk_widget_get_sensitive(w->bm_run), gtk_label_get_text(GTK_LABEL(w->bm_status)));
    }
    load_ui_update();   /* the other pages' Run buttons come back */
    if (j->rec) g_array_free(j->rec, TRUE);   /* (not kept by the page: no window any more, not shown in colour, or not used) */
    g_free(j->dir);
    g_free(j);
    return G_SOURCE_REMOVE;
}

/* 2.6.0: the GPU Compute comparison runs in a child process (this same program with --gpu-compare-child), like GPU
   Burnin. A crash inside a GPU runtime - ROCm 10.1's HIP did, in hipMemcpyHtoD on an RX 9070 XT - then ends only the
   child; the window stays open and the status line names the step that was running. The child writes its current
   step to a small file that the status line reads, and its "why" text to another; Stop sends it SIGTERM. */
#define GCC_EXIT_BASE 100
extern char **environ;
static char g_cmp_stage[200];
static GMutex g_cmp_stage_mu;
static int g_cmp_child_running;
static const char *cmp_stage_text(void)
{
    static char b[200];
    if (!__atomic_load_n(&g_cmp_child_running, __ATOMIC_SEQ_CST)) return gpucmp_stage();
    g_mutex_lock(&g_cmp_stage_mu);
    snprintf(b, sizeof b, "%s", g_cmp_stage);
    g_mutex_unlock(&g_cmp_stage_mu);
    return b;
}
static void cmp_read_small(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r");
    size_t k = 0;
    if (n) buf[0] = 0;
    if (!f) return;
    if (n) k = fread(buf, 1, n - 1, f);
    fclose(f);
    if (n) buf[k] = 0;
    while (k && (buf[k - 1] == '\n' || buf[k - 1] == '\r')) buf[--k] = 0;
}
static int gpucmp_run_child_once(benchjob *j, const gpucmp_cfg *c, int rchoice, char *why, size_t wn, char *crashed_stage, size_t csn)
{
    char *exe = self_exe_for_child(why, wn), *dir;
    char stage[600], whyf[600], a_back[32], a_dev[32], a_sec[48], a_large[16], stagebuf[200] = "";
    const char *who = NULL;
    char *argv[24];   /* 12 fixed + --software-only + 2 ROCm + 2 large + NULL = 18; room to spare */
    pid_t pid;
    int st = 0, sent = 0, rc, n = 0;
    if (why && wn) why[0] = 0;
    if (!exe) return -1;
    if (burn_active() || burn_gpu_pid_set()) { g_free(exe); snprintf(why, wn, "Stress & Burnin is running (or its GPU part is still ending); start the GPU comparison when it has finished"); return -1; }
    if (!gpu_claim("GPU Compute comparison", &who)) { g_free(exe); gpu_claim_text(who, why, wn); return -1; }
    dir = g_build_filename(g_get_user_cache_dir(), "srs", NULL);
    g_mkdir_with_parents(dir, 0755);
    snprintf(stage, sizeof stage, "%s/gpucmp-stage-%d.txt", dir, (int)getpid());
    snprintf(whyf, sizeof whyf, "%s/gpucmp-why-%d.txt", dir, (int)getpid());
    g_free(dir);
    g_unlink(stage);
    g_unlink(whyf);
    snprintf(a_back, sizeof a_back, "%u", c->backends);
    snprintf(a_dev, sizeof a_dev, "%d", c->device);
    g_ascii_formatd(a_sec, sizeof a_sec, "%.3f", c->seconds);   /* a point in every language: the child reads it before gtk_init (C locale) */
    argv[n++] = exe; argv[n++] = (char *)"--gpu-compare-child";
    argv[n++] = (char *)"--backends"; argv[n++] = a_back;
    argv[n++] = (char *)"--device"; argv[n++] = a_dev;
    argv[n++] = (char *)"--seconds"; argv[n++] = a_sec;
    argv[n++] = (char *)"--stage"; argv[n++] = stage;
    argv[n++] = (char *)"--why"; argv[n++] = whyf;
    if (c->software_only) argv[n++] = (char *)"--software-only";
    if (rchoice != GB_ROCM_ASK) { argv[n++] = (char *)"--rocm-opencl-rdna4"; argv[n++] = (char *)(rchoice == GB_ROCM_ALLOW ? "allow" : "skip"); }
    if (c->large_n) { snprintf(a_large, sizeof a_large, "%d", c->large_n); argv[n++] = (char *)"--matrix-large"; argv[n++] = a_large; }   /* 4.1 */
    argv[n] = NULL;
    g_mutex_lock(&g_cmp_stage_mu);
    snprintf(g_cmp_stage, sizeof g_cmp_stage, "starting");
    g_mutex_unlock(&g_cmp_stage_mu);
    if ((rc = posix_spawn(&pid, exe, NULL, NULL, argv, environ)) != 0) {   /* posix_spawn returns the error; errno is not set */
        snprintf(why, wn, "SRS could not start its GPU test process (%s)", g_strerror(rc));
        gpu_release();
        g_free(exe);
        return -1;
    }
    __atomic_store_n(&g_cmp_child_running, 1, __ATOMIC_SEQ_CST);
    if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: gpucompare child %d seconds-arg=%s\n", (int)pid, a_sec);
    for (;;) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) { st = 0; break; }
        if (j->cancel && !sent) { kill(pid, SIGTERM); sent = 1; }
        cmp_read_small(stage, stagebuf, sizeof stagebuf);
        if (stagebuf[0]) {
            g_mutex_lock(&g_cmp_stage_mu);
            snprintf(g_cmp_stage, sizeof g_cmp_stage, "%s", stagebuf);
            g_mutex_unlock(&g_cmp_stage_mu);
        }
        g_usleep(100000);
    }
    cmp_read_small(stage, stagebuf, sizeof stagebuf);
    __atomic_store_n(&g_cmp_child_running, 0, __ATOMIC_SEQ_CST);
    gpu_release();
    if (WIFSIGNALED(st)) {
        int sig = WTERMSIG(st);
        snprintf(why, wn, "the GPU test process crashed (%s) during \"%s\". The crash is inside the GPU driver or runtime that "
                 "step uses, not in SRS, and SRS kept running. If it was a HIP or CUDA (ZLUDA) step, a ROCm or ZLUDA update may be the cause; untick that back end to compare the others.", strsignal(sig), stagebuf[0] ? stagebuf : "start-up");
        if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: gpucompare child crashed signal %d stage '%s'\n", sig, stagebuf);
        if (crashed_stage && csn) snprintf(crashed_stage, csn, "%s", stagebuf);
        rc = -5;
    } else if (WIFEXITED(st) && WEXITSTATUS(st) >= GCC_EXIT_BASE - 50 && WEXITSTATUS(st) <= GCC_EXIT_BASE + 50) {
        rc = WEXITSTATUS(st) - GCC_EXIT_BASE;
        cmp_read_small(whyf, why, wn);
    } else {
        rc = -5;
        snprintf(why, wn, "the GPU test process ended unexpectedly (exit code %d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    }
    g_unlink(stage);
    g_unlink(whyf);
    g_free(exe);
    return rc;
}

/* 4.0 (owner): ROCm (HIP and OpenCL) on an RDNA4 card has hung the GPU. The question, from any thread: 1 = Carry on anyway, 0 = Skip
   ROCm on this card. Tests: SRS_TEST_ROCM_ANSWER=allow|skip answers without a window (a dialog would wait for ever), only with
   SRS_TESTING=1 like the other test hooks (release check N7) */
typedef struct { GMutex mu; GCond cv; int done, carry; } rocm_ask;
static GtkWidget *rocm_dialog_new(void)   /* the question's dialog (also built alone by srs-gui --test-rocm-dialog) */
{
    GtkWidget *m = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", gb_rocm_warning());
    gtk_window_set_title(GTK_WINDOW(m), "ROCm (HIP and OpenCL) on this graphics card");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m),
        "Skip ROCm on this card: neither ROCm's HIP nor ROCm's OpenCL (nor CUDA through ZLUDA, which runs on HIP) runs on it. The run goes "
        "on with the Vulkan back end (and another OpenCL platform such as Rusticl, or NVIDIA's CUDA, where there is one), and the report "
        "says ROCm was skipped.\n\n"
        "Carry on anyway: ROCm (HIP and OpenCL) is used. If the GPU hangs, the screen goes black for a moment and what is in video memory "
        "is lost.\n\n"
        "Your choice is written in the saved report.");
    gtk_dialog_add_button(GTK_DIALOG(m), "_Skip ROCm on this card", GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(m), "_Carry on anyway", GTK_RESPONSE_OK);
    gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_CANCEL);
    return m;
}
static gboolean rocm_ask_idle(gpointer p)
{
    rocm_ask *a = p;
    GtkWidget *m = rocm_dialog_new();
    a->carry = gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(m);
    g_mutex_lock(&a->mu);
    a->done = 1;
    g_cond_signal(&a->cv);
    g_mutex_unlock(&a->mu);
    return G_SOURCE_REMOVE;
}
static int rocm_ask_user(void)
{
    const char *tm = getenv("SRS_TESTING"), *t = tm && !strcmp(tm, "1") ? getenv("SRS_TEST_ROCM_ANSWER") : NULL;
    rocm_ask a;
    if (t && *t) return !strcmp(t, "allow");
    memset(&a, 0, sizeof a);
    g_mutex_init(&a.mu);
    g_cond_init(&a.cv);
    if (g_main_context_is_owner(g_main_context_default())) rocm_ask_idle(&a);
    else {
        g_idle_add(rocm_ask_idle, &a);
        g_mutex_lock(&a.mu);
        while (!a.done) g_cond_wait(&a.cv, &a.mu);
        g_mutex_unlock(&a.mu);
    }
    g_mutex_clear(&a.mu);
    g_cond_clear(&a.cv);
    return a.carry;
}

/* srs-gui --gpu-rocm-check: a process of its own that lists the OpenCL platforms and devices (names only, nothing opened) and
   exits 7 when one is ROCm on an RDNA4 card, else 0. Never in the test mode (a real list is a real runtime start). With Auto, HIP is
   told from /sys (no HIP start): HIP available and an RDNA4 card (or one that cannot be told) = 7 */
static int gpu_rocm_check_main(int autob)
{
    gb_info l[GB_LISTMAX];
    char hint[200], why[200];
    int n, i;
    if (gb_software_only(0)) return 0;
    gpu_quiet_layers();
    if (autob) {   /* Auto reaches OpenCL only when Vulkan, HIP and CUDA (in that order, as GPU Burnin's own pick) list no real GPU */
        static const int order[3] = { GB_VULKAN, GB_HIP, GB_CUDA };
        for (i = 0; i < 3; i++) {
            int k;
            if (!gb_table[order[i]]->available(hint, sizeof hint)) continue;
            if (gb_rocm_hip_backend(order[i]) && gb_rocm_any_rdna4()) { fflush(NULL); _exit(7); }   /* Auto would reach ROCm's HIP (or ZLUDA's CUDA on it) on an RDNA4 card: not started */
            n = gb_table[order[i]]->list(l, GB_LISTMAX, why, sizeof why);
            for (k = 0; k < n; k++) if (!l[k].is_cpu) { fflush(NULL); _exit(l[k].rocm_rdna4 ? 7 : 0); }   /* (CUDA through ZLUDA on RDNA4 is ROCm too) */
        }
    }
    if (!gb_opencl.available(hint, sizeof hint)) return 0;
    n = gb_opencl.list(l, GB_LISTMAX, why, sizeof why);
    for (i = 0; i < n; i++) if (l[i].rocm_rdna4) { fflush(NULL); _exit(7); }
    fflush(NULL);
    _exit(0);
}
/* The check child runs in a worker thread (srs_spawn_bounded: killed by its own PID when it does not end in ROCM_CHECK_MS) while the GTK
   thread keeps the main loop turning, so a stalled OpenCL enumeration never freezes the window. Result: 1 = ROCm on RDNA4 is listed, OR
   the check could not be made (stalled and stopped, could not start): fail safe, the warning is shown as if it were there; 0 = checked, none.
   While it waits, the window is greyed so the controls are not used twice (as srs_spawn_pumped asks of its caller).
   -1 = the window (win) or the tab (w: an embedded tab's swin is freed with its page, the main window lives on) was destroyed during the wait (close button, tray Exit, quit): the caller's swin is freed, it must return at once.
   A child that crashed (a signal) or ended with any status but 0 (none) / 7 (found) also counts as "could not check": 1. */
#define ROCM_CHECK_MS 10000
typedef struct { char **argv; int ms; int st; gboolean ok, timed_out; gint done; } rocm_chk;
static gpointer rocm_chk_thread(gpointer d)
{
    rocm_chk *r = d;
    GError *ge = NULL;
    r->ok = srs_spawn_bounded(r->argv, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, r->ms, NULL, NULL, &r->st, &ge);
    r->timed_out = !r->ok && ge && strstr(ge->message, "did not end within") != NULL;
    if (ge) g_error_free(ge);
    g_atomic_int_set(&r->done, 1);
    g_main_context_wakeup(NULL);
    return NULL;
}
/* tests: SRS_TEST_ROCM_NO_THREAD=1 makes the thread start "fail": no thread is started at all (the check returns before g_thread_try_new,
   as a real failure to create one would), so nothing is left running and the warning shows */
static int getenv_thread_fail(void) { return getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && getenv("SRS_TEST_ROCM_NO_THREAD"); }
static gboolean test_destroy_idle(gpointer w) { gtk_widget_destroy(GTK_WIDGET(w)); return G_SOURCE_REMOVE; }   /* tests only */
static gboolean test_tab_gone_idle(gpointer w) { g_ptr_array_remove(g_wins, w); return G_SOURCE_REMOVE; }   /* tests only: what on_destroy does to a closed tab */
static int rocm_rdna4_listed(int autob, GtkWidget *win, swin *w)
{
    int had_win = win != NULL;
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    char *argv[3];
    rocm_chk r;
    GThread *t;
    const char *tm = getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") ? getenv("SRS_TEST_ROCM_CHECK_MS") : NULL;   /* tests: a short limit */
    int hit;
    if (!exe) {   /* could not check: the warning shows */
        if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: rocm check could not start (no /proc/self/exe): could not check, the warning is shown\n");
        return 1;
    }
    argv[0] = exe; argv[1] = (char *)(autob ? "--gpu-rocm-check-auto" : "--gpu-rocm-check"); argv[2] = NULL;
    memset(&r, 0, sizeof r);
    r.argv = argv;
    r.ms = tm && atoi(tm) > 0 ? atoi(tm) : ROCM_CHECK_MS;
    if (getenv_thread_fail() || !(t = g_thread_try_new("srs-rocm-check", rocm_chk_thread, &r, NULL))) {   /* could not check: the warning shows */
        if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: rocm check could not start (no thread): could not check, the warning is shown\n");
        g_free(exe);
        return 1;
    }
    if (win) { g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&win); gtk_widget_set_sensitive(win, FALSE); }
    while (!g_atomic_int_get(&r.done)) g_main_context_iteration(NULL, TRUE);
    g_thread_join(t);
    if (win) { gtk_widget_set_sensitive(win, TRUE); g_object_remove_weak_pointer(G_OBJECT(win), (gpointer *)&win); }
    if ((had_win && !win) || (w && !(g_wins && g_ptr_array_find(g_wins, w, NULL)))) { g_free(exe); return -1; }
    if (!r.ok) {   /* stalled and stopped, or could not start: could not check */
        if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: rocm check %s (%d ms): could not check, the warning is shown\n", r.timed_out ? "timed out" : "did not run", r.ms);
        g_free(exe);
        return 1;
    }
    hit = WIFEXITED(r.st) && WEXITSTATUS(r.st) == 7;
    if (!WIFEXITED(r.st) || (WEXITSTATUS(r.st) != 0 && WEXITSTATUS(r.st) != 7)) {   /* crashed or an unknown answer: could not check */
        if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: rocm check child %s: could not check, the warning is shown\n", WIFEXITED(r.st) ? "gave an unknown answer" : "crashed");
        hit = 1;
    }
    g_free(exe);
    return hit;
}

/* a crash while a back end was STARTING ("Starting the CUDA back end") is retried once per back end without it, so the
   others can still be compared; the status line then says which one was left out and why */
static int gpucmp_run_child(benchjob *j, const gpucmp_cfg *c0, char *why, size_t wn)
{
    gpucmp_cfg c = *c0;
    char left[160] = "", st[200];
    int rc, tries, rchoice = GB_ROCM_ASK;   /* 4.0: this run's ROCm-on-RDNA4 answer (a local, so it cannot outlive the run) */
    for (tries = 0; tries < GB_N; tries++) {
        int b, hit = -1;
        st[0] = 0;
        rc = gpucmp_run_child_once(j, &c, rchoice, why, wn, st, sizeof st);
        if (rc == -3 && !j->cancel && rchoice == GB_ROCM_ASK) {   /* ROCm (HIP or OpenCL) on RDNA4, found and not opened: ask, then run again with the answer */
            rchoice = rocm_ask_user() ? GB_ROCM_ALLOW : GB_ROCM_AVOID;
            if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: gpucompare rocm choice %s\n", rchoice == GB_ROCM_ALLOW ? "allow" : "skip");
            tries--;
            continue;
        }
        if (rc != -5 || j->cancel || strncmp(st, "Starting the ", 13)) break;
        for (b = 0; b < GB_N; b++) if (strstr(st + 13, gb_name[b]) == st + 13) hit = b;
        if (hit < 0 || hit == GB_VULKAN) break;
        if (!c.backends) c.backends = (1u << GB_N) - 1;
        if (!(c.backends & (1u << hit))) break;
        c.backends &= ~(1u << hit);
        if (!c.backends) break;
        snprintf(left + strlen(left), sizeof left - strlen(left), "%s%s", left[0] ? ", " : "", gb_name[hit]);
        if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: gpucompare retry without %s\n", gb_name[hit]);
    }
    if (left[0] && rc >= 0)
        snprintf(why, wn, "%s crashed while starting (inside its runtime, not in SRS) and was left out", left);
    return rc;
}

/* the child: one GPU Compute comparison, its result page saved as usual (bench-gpucompare.txt + history). Tests:
   SRS_TEST_GPUCMP_CRASH=1 makes it crash on purpose (SIGSEGV) once it has started, to check the window survives. */
static volatile int g_gcc_cancel;
static const char *g_gcc_stagefile;
static void gcc_sig(int s) { (void)s; g_gcc_cancel = 1; }
static void gcc_write_stage(const char *t)
{
    char tmp[700];
    FILE *f;
    if (!g_gcc_stagefile) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", g_gcc_stagefile);
    if (!(f = fopen(tmp, "w"))) return;
    fputs(t, f);
    fclose(f);
    rename(tmp, g_gcc_stagefile);
}
static void *gcc_stage_thread(void *p)
{
    char last[200] = "";
    (void)p;
    for (;;) {
        const char *s = gpucmp_stage();
        if (s && strcmp(s, last)) { snprintf(last, sizeof last, "%s", s); gcc_write_stage(last); }
        usleep(150000);
    }
    return NULL;
}
static int gpu_compare_child_main(int argc, char **argv)
{
    gpucmp_cfg c;
    struct sigaction sa;
    char why[1024] = "";   /* (fix round 2, R-4: the ROCm refusal is about 470 bytes) */
    const char *whyfile = NULL, *t;
    pthread_t th;
    int i, rc;
    gpucmp_cfg_default(&c);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(a, "--software-only")) { c.software_only = 1; continue; }
        if (!strcmp(a, "--backends")) c.backends = (unsigned)strtoul(v, NULL, 10);
        else if (!strcmp(a, "--device")) c.device = atoi(v);
        else if (!strcmp(a, "--seconds")) c.seconds = g_ascii_strtod(v, NULL);   /* written with g_ascii_formatd: a point, whatever the locale */
        else if (!strcmp(a, "--matrix-large")) c.large_n = atoi(v);   /* 4.1: 0, 4096, 8192 or -1 (auto) */
        else if (!strcmp(a, "--stage")) g_gcc_stagefile = v;
        else if (!strcmp(a, "--why")) whyfile = v;
        else if (!strcmp(a, "--rocm-opencl-rdna4")) gb_rocm_choice_set(!strcmp(v, "allow") ? GB_ROCM_ALLOW : !strcmp(v, "skip") ? GB_ROCM_AVOID : GB_ROCM_ASK);
        else continue;
        i++;
    }
    if (getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1")) c.software_only = 1;
    if (getenv("SRS_TEST_BENCH_AUTO")) {   /* tests: what the child understood (a decimal-comma locale lost the fraction) */
        char sec[40];
        fprintf(stderr, "SRS-TEST: gpucompare child got seconds=%s\n", g_ascii_formatd(sec, sizeof sec, "%.3f", c.seconds));
        fprintf(stderr, "SRS-TEST: gpucompare child got matrix-large=%d\n", c.large_n);
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = gcc_sig;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    gpu_quiet_layers();
    if (pthread_create(&th, NULL, gcc_stage_thread, NULL) == 0) pthread_detach(th);
    if ((t = getenv("SRS_TEST_GPUCMP_CRASH")) && !strcmp(t, "1")) {
        gcc_write_stage("HIP (test: a crash on purpose)");
        usleep(300000);
        raise(SIGSEGV);
    }
    if (t && !strcmp(t, "cuda") && (!c.backends || (c.backends & (1u << GB_CUDA)))) {   /* tests: CUDA's runtime crashes while starting */
        char st[80];
        snprintf(st, sizeof st, "Starting the %s back end", gb_name[GB_CUDA]);
        gcc_write_stage(st);
        usleep(300000);
        raise(SIGSEGV);
    }
    rc = bench_gpucompare(&c, NULL, NULL, &g_gcc_cancel, why, sizeof why);
    if (whyfile && why[0]) {
        FILE *f = fopen(whyfile, "w");
        if (f) { fputs(why, f); fclose(f); }
    }
    fflush(stdout);
    fflush(stderr);
    if (rc < -50) rc = -50;
    if (rc > 50) rc = 50;
    /* _exit: a driver thread left behind must not keep the process alive in exit handlers */
    _exit(GCC_EXIT_BASE + rc);
}

/* 4.3 Task 33: a run on one CCD the engine refused (its check, bench_ccd_cpus): j->rc -4 and its sentence in j->why
   ("Not started: CCD 1 is not on this CPU - ..."); 0 when the CCD is fine (the run refused for another reason) */
static int runon_why(benchjob *j)
{
    int cp[BURN_MAXCPU];
    j->why[0] = 0;
    if (bench_ccd_cpus(j->ccd, cp, BURN_MAXCPU, NULL, 0, j->why, sizeof j->why) >= 0) return 0;
    if (!j->why[0]) snprintf(j->why, sizeof j->why, "the chosen CCD cannot be used. Run it on the whole CPU.");
    j->rc = -4;
    return 1;
}

static gpointer bench_worker(gpointer data)
{
    benchjob *j = data;
    srs_out ro, *o = NULL;
    /* 4.3 Task 33b: the engine renders its result into a recording too (rc_*: GLib only, no GTK call on this thread), as
       bench_save_render does into bench-<name>.txt; bench_done shows it with its colours. gui = 1: the window's output
       (busy_cond_begin then prints no command-line warning). The GPU Compute comparison's engine runs in a child process */
    if (j->sub != BK_GPUCOMPARE) {
        j->rec = rec_new();
        memset(&ro, 0, sizeof ro);
        ro.text = rc_text; ro.tab = rc_tab; ro.par = rc_par; ro.tabs = rc_tabs;
        ro.ctx = j->rec;
        ro.gui = 1;
        o = &ro;
    }
    bench_set_cancel(&j->cancel);   /* CPU Benchmark, IPI Delay, Latency and Crypto take their Stop from here */
    if (j->sub == BK_IPI) {
        if ((j->rc = bench_ipi(j->cpus, j->rounds, o)) == -2) ;   /* stopped: no result, the last one stays ("Stopped - no result") */
        else if (j->rc < 0) {   /* not started: the last result stays */
            j->rc = -4;
            snprintf(j->why, sizeof j->why, "%s", j->cpus == 1 || burn_ncpu() < 2 ? "IPI Delay needs at least two CPU threads (one pair)" : "out of memory");
        }
    }
    else if (j->sub == BK_LAT) { if (bench_latency(j->max, o) == 1) j->stopped = 1; }
    else if (j->sub == BK_PI) j->rc = bench_pi(j->digits, j->threads, j->algo, o, &j->cancel, NULL);
    else if (j->sub == BK_CRYPTO) { if ((j->rc = bench_crypto(j->threads, j->secs, j->all_only, o)) == 2) { j->rc = 0; j->stopped = 1; } }
    else if (j->sub == BK_PRIME) j->rc = bench_prime((uint64_t)j->limit, j->threads, o, &j->cancel);
    else if (j->sub == BK_CACHEMEM) {
        cm_cfg c;
        cm_cfg_default(&c);
        c.threads = j->threads;
        c.seconds = j->secs;
        c.ccd = j->ccd;
        j->rc = bench_cachemem(&c, o, &j->cancel);
        if (j->rc == 1) { j->rc = 0; j->stopped = 1; }   /* stopped: the partial result is shown, marked as stopped */
        else if (j->rc == 2 && !runon_why(j)) {   /* 4.3: not started - Run on refused (runon_why: the engine's sentence) */
            j->rc = -4;
            snprintf(j->why, sizeof j->why, "the chosen CCD could not be used. Run it on the whole CPU.");
        }
    } else if (j->sub == BK_STORAGE && j->slc) {   /* 4.2: one long write until the speed drops (asked first) */
        slc_cfg c;
        memset(&c, 0, sizeof c);
        c.dir = j->dir; c.allow_usb = j->allow_usb;
        j->rc = bench_storage_slc(&c, o, &j->cancel, j->why, sizeof j->why);
    } else if (j->sub == BK_STORAGE) {
        storage_cfg c;
        memset(&c, 0, sizeof c);
        c.dir = j->dir; c.size_mb = j->size_mb; c.secs = j->secs; c.profile = j->profile; c.allow_usb = j->allow_usb;
        j->rc = bench_storage(&c, o, &j->cancel, j->why, sizeof j->why);
    } else if (j->sub == BK_OSLAT) {
        os_cfg c;
        os_cfg_default(&c);
        c.samples = j->max;
        c.jitter_secs = j->secs;
        j->rc = bench_os(&c, NULL, o, &j->cancel);
        if (j->rc == 1) { j->rc = 0; j->stopped = 1; }   /* stopped: the partial result is shown, marked as stopped */
        else if (j->rc < 0) { j->rc = -4; snprintf(j->why, sizeof j->why, "not available on this system, or out of memory"); }
    } else if (j->sub == BK_COMPUTE) {
        cp_cfg c;
        cp_cfg_default(&c);
        c.threads = j->threads;
        c.seconds = j->secs;
        c.isa = j->isa;
        c.single_only = j->single;
        c.multi_only = j->all_only;
        j->rc = bench_compute(&c, o, &j->cancel);
        if (j->rc == -2) { j->rc = 0; j->stopped = 1; }
        else if (j->rc == -1) { j->rc = -4; snprintf(j->why, sizeof j->why, "Stress & Burnin is running, or out of memory"); }
    } else if (j->sub == BK_WORK) {
        wk_cfg c;
        wk_cfg_default(&c);
        c.threads = j->threads;
        c.seconds = j->secs;
        c.run_mask = j->groups;
        c.codec_mask = j->libs;
        c.single_only = j->single;
        c.multi_only = j->all_only;
        j->rc = bench_work(&c, o, &j->cancel);
        if (j->rc == -2) { j->rc = 0; j->stopped = 1; }
        else if (j->rc == -1) { j->rc = -4; snprintf(j->why, sizeof j->why, "Stress & Burnin is running, or out of memory"); }
    } else if (j->sub == BK_NET) {
        net_cfg c;
        net_cfg_default(&c);
        c.local = j->net_local;
        c.internet = j->net_internet;   /* set only after the internet question was answered Yes */
        c.streams = j->threads;
        c.secs = j->secs;
        c.ipv = j->ipv;
        j->rc = bench_net(&c, o, &j->cancel, j->why, sizeof j->why);
    } else if (j->sub == BK_GPU) {
        gpu_cfg c;
        gpu_cfg_default(&c);
        c.device = j->device;
        c.seconds = j->secs;
        c.mem_mib = j->size_mb;
        c.software_only = g_gpu_software_only;
        j->rc = bench_gpu(&c, o, &j->cancel, j->why, sizeof j->why);
    } else if (j->sub == BK_GPUCOMPARE) {
        gpucmp_cfg c;
        gpucmp_cfg_default(&c);
        c.backends = j->groups;
        c.device = j->device;
        c.seconds = j->secs;
        c.large_n = j->large;
        c.software_only = g_gpu_software_only;
        j->rc = gpucmp_run_child(j, &c, j->why, sizeof j->why);   /* 2.6.0: in a child process (see above) */
    }
    else {   /* the CPU Benchmark; 4.3: on the Run on choice */
        bench_cpu_cfg cfg;
        int rc;
        bench_cpu_cfg_default(&cfg);
        cfg.ccd = j->ccd;
        rc = bench_run_cfg((bench_mode)j->mode, j->secs, &cfg, o);
        if (rc == 1) j->stopped = 1;
        else if (rc == -1 && j->ccd != X3D_RUN_ALL) runon_why(j);   /* refused on that CCD: not started (else: no E-cores, as before) */
    }
    bench_set_cancel(NULL);
    g_idle_add(bench_done, j);
    return NULL;
}

/* tests (SRS_TEST_BENCH_AUTO="page,seconds,threads,stop-ms"): the smallest settings, Run, and Stop after stop-ms (0 = no Stop) */
static void on_bench_stop(GtkWidget *x, gpointer data);
static void on_bench_run(GtkWidget *x, gpointer data);
static gboolean bench_autostop(gpointer d)
{
    swin *w = d;
    if (g_ptr_array_find(g_wins, w, NULL)) { fprintf(stderr, "SRS-TEST: bench stop pressed\n"); on_bench_stop(NULL, w); }
    return G_SOURCE_REMOVE;
}

static void on_gc_large(GtkWidget *cb, gpointer d) { (void)d; g_gc_large = gtk_combo_box_get_active(GTK_COMBO_BOX(cb)); if (g_gc_large < 0) g_gc_large = 0; settings_save(); }   /* 4.1 */

static void spin_min(GtkWidget *s) { double lo, hi; if (!s) return; gtk_spin_button_get_range(GTK_SPIN_BUTTON(s), &lo, &hi); gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), lo); }

static gboolean bench_autorun(gpointer d)
{
    swin *w = d;
    char page[64];
    double secs = 0.1;
    int thr = 1, stopms = 0;
    if (!g_ptr_array_find(g_wins, w, NULL)) return G_SOURCE_REMOVE;
    if (sscanf(getenv("SRS_TEST_BENCH_AUTO"), "%63[^,],%lf,%d,%d", page, &secs, &thr, &stopms) < 1) return G_SOURCE_REMOVE;
    if (w->sub == BK_STORAGE) {   /* 4.2: only the SLC test, and only in test mode (its hooks or its refusal;
                                     never a real speed run). First, so outside it the hook touches nothing. */
        const char *t = getenv("SRS_TESTING"), *m = getenv("SRS_TEST_STORAGE_MODE");
        if (!w->st_mode || !t || strcmp(t, "1") || !m || strcmp(m, "slc")) {
            fprintf(stderr, "SRS-TEST: bench storage autorun refused (needs SRS_TESTING=1 and SRS_TEST_STORAGE_MODE=slc)\n");
            return G_SOURCE_REMOVE;
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->st_mode), 1);
        if (gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_mode)) != 1) return G_SOURCE_REMOVE;
    }
    if (w->bm_secs) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->bm_secs), secs);
    if (w->bm_threads) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->bm_threads), thr);
    spin_min(w->bm_max);
    spin_min(w->bm_rounds);
    if (w->bm_cpus) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->bm_cpus), thr < 2 ? 2 : thr);   /* IPI: threads = CPUs */
    if (w->sub == BK_IPI && stopms > 0) {   /* long enough pairs that Stop lands between two of them */
        double lo, hi;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(w->bm_rounds), &lo, &hi);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->bm_rounds), hi);
    }
    if (w->bm_digits) gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_digits), 0);
    if (w->bm_limit) gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_limit), 0);
    if (w->bm_mode) gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_mode), BM_AS);   /* one CPU at a time, never all at once */
    fprintf(stderr, "SRS-TEST: bench %s run pressed\n", page);
    on_bench_run(NULL, w);
    if (stopms > 0) g_timeout_add((guint)stopms, bench_autostop, w);
    return G_SOURCE_REMOVE;
}

/* status line while a long benchmark runs: elapsed time and, for SRS Pi, the current step */
static gboolean bench_tick(gpointer data)
{
    swin *w = data;
    char b[200];
    double el = g_get_monotonic_time() / 1e6 - w->run_t0;
    if (w->sub == BK_PI) snprintf(b, sizeof b, "Running %.0f s: %s", el, pi_stage());
    else if (w->sub == BK_CACHEMEM) snprintf(b, sizeof b, "Running %.0f s: %s", el, cm_stage());
    else if (w->sub == BK_STORAGE) snprintf(b, sizeof b, "Running %.0f s: %s", el, storage_stage());
    else if (w->sub == BK_OSLAT) snprintf(b, sizeof b, "Running %.0f s: %s", el, os_stage());
    else if (w->sub == BK_COMPUTE) snprintf(b, sizeof b, "Running %.0f s: %s", el, cp_stage());
    else if (w->sub == BK_WORK) snprintf(b, sizeof b, "Running %.0f s: %s", el, wk_stage());
    else if (w->sub == BK_GPU) snprintf(b, sizeof b, "Running %.0f s: %s", el, gpu_stage());
    else if (w->sub == BK_GPUCOMPARE) snprintf(b, sizeof b, "Running %.0f s: %s", el, cmp_stage_text());
    else if (w->sub == BK_NET) {
        double mb = net_live_mbps();
        if (mb > 0) snprintf(b, sizeof b, "Running %.0f s: %s - %.0f Mbit/s", el, net_stage(), mb);
        else snprintf(b, sizeof b, "Running %.0f s: %s", el, net_stage());
    }
    else snprintf(b, sizeof b, "Running %.0f s...", el);
    gtk_label_set_text(GTK_LABEL(w->bm_status), b);
    return G_SOURCE_CONTINUE;
}

static const double prime_limits[] = { 1e8, 1e9, 1e10, 1e11 };

static void on_bench_stop(GtkWidget *x, gpointer data)
{
    swin *w = data;
    (void)x;
    if (w->running && w->cancelp) { *w->cancelp = 1; gtk_label_set_text(GTK_LABEL(w->bm_status), "Stopping..."); }
}

static void ctk_maybe_ask(GtkWindow *parent, int force);   /* the NVIDIA CUDA toolkit question (below) */
static void on_bench_run(GtkWidget *x, gpointer data);
/* tests: SRS_TEST_BENCH_AUTO set = the start questions of the benchmark pages answer Yes (never the internet test's) */
static int bench_test_yes(void) { return getenv("SRS_TEST_BENCH_AUTO") != NULL; }
static int runon_get(swin *w);   /* 4.3 Task 33: the page's Run on choice (below, with the page) */

/* Storage: remember the folder of the last run for next time (both tests) */
static void storage_remember_dir(const char *dir)
{
    char *f = g_build_filename(g_get_home_dir(), ".cache", "srs", "storage-folder.txt", NULL), *d2 = g_path_get_dirname(f);
    g_mkdir_with_parents(d2, 0755);
    g_file_set_contents(f, dir, -1, NULL);
    g_free(d2);
    g_free(f);
}

/* Run All: tick every test (Everyday Work: groups and libraries; GPU comparison: every installed back end), then Run */
static void on_bench_runall(GtkWidget *x, gpointer data)
{
    swin *w = data;
    int i;
    if (w->sub == BK_WORK) {
        for (i = 0; i < WK_NGROUP; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->wk_grp[i]), TRUE);
        for (i = 0; i < WK_NLIB; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->wk_lib[i]), TRUE);
    } else if (w->sub == BK_GPUCOMPARE)
        for (i = 0; i < GB_N; i++) if (gtk_widget_get_sensitive(w->gc_back[i])) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->gc_back[i]), TRUE);
    on_bench_run(x, data);
}

static void st_dir_need(swin *w);
static void on_bench_run(GtkWidget *x, gpointer data)
{
    swin *w = data;
    benchjob *j;
    GThread *th;
    (void)x;
    if (w->sub == BK_STORAGE) st_dir_need(w);   /* (its page is on screen, so it is there already; not in a test's autorun) */
    if (w->running || g_bench_busy || burn_active() || burn_gpu_running() || cc_active() || cor_active() || mtest_active()) {
        gtk_widget_error_bell(w->win);
        gtk_label_set_text(GTK_LABEL(w->bm_status), cor_active() ? "Not started - the CO search is running; wait for it or press Stop on its tab"
                           : mtest_active() ? "Not started - Memory Test is running; wait for it or press Stop on its tab"
                           : cc_active() ? "Not started - the Core Cycler is running; wait for it or press Stop on its tab"
                           : burn_active() ? "Not started - Stress & Burnin is running"
                           : burn_gpu_running() ? "Not started - the GPU part of Stress & Burnin is still ending; try again in a moment"
                                                                  : "Not started - another benchmark is running; wait for it to finish");
        return;
    }
    {   /* 4.0: a heavy load in any SRS process (another window's Memory Test or Core Cycler, a CO search, a CPU check, a Burner search) */
        const char *hw = gate_why(bk_kind(w->sub));
        if (hw) {
            char msg[360];
            gtk_widget_error_bell(w->win);
            snprintf(msg, sizeof msg, "Not started - %s", hw);
            gtk_label_set_text(GTK_LABEL(w->bm_status), msg);
            return;
        }
    }
    if (!terms_ok(GTK_WINDOW(w->win))) {
        gtk_label_set_text(GTK_LABEL(w->bm_status), "Not started - the load test terms were not agreed (Terms... below the controls)");
        return;
    }
    if (!load_lock_ok(GTK_WINDOW(w->win))) {
        gtk_label_set_text(GTK_LABEL(w->bm_status), "Not started - another SRS benchmark is running (see bench.lock); wait for it");
        return;
    }
    /* 4.3 Task 33: Run on one CCD - the engine's own check before the question (a CCD this CPU does not have, or one SRS may
       not use): "Not started: <why>" and nothing starts. ron_k = the CCD's CPU threads SRS may use (0 = the whole CPU) */
    int runon = runon_get(w), ron_k = 0;
    char ron_label[48] = "", ron_why[256] = "";
    if (runon != X3D_RUN_ALL) {
        int cp[BURN_MAXCPU];
        if ((ron_k = bench_ccd_cpus(runon, cp, BURN_MAXCPU, ron_label, sizeof ron_label, ron_why, sizeof ron_why)) < 0) {
            char b[400];
            gtk_widget_error_bell(w->win);
            snprintf(b, sizeof b, "Not started: %s", ron_why);
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
            if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: bench run-on not started status=%s\n", b);
            return;
        }
    }
    if (w->sub == BK_CACHEMEM) {
        GtkWidget *d;
        int ok;
        char on[120] = "";
        if (!cm_available()) { gtk_label_set_text(GTK_LABEL(w->bm_status), "Not available: needs an x86-64 CPU"); return; }
        if (ron_k > 0) snprintf(on, sizeof on, " of %s (at most its %d)", ron_label, ron_k);
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the Cache & Memory benchmark?");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It keeps the chosen CPU threads%s and the memory bus busy for about 20 seconds.\n"
            "For accurate results close other programs, and do not run any other benchmark at the same time.", on);
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
    }
    if (w->sub == BK_OSLAT) {
        GtkWidget *d;
        int ok;
        double n, s;
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_max));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        n = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_max));
        s = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the OS Latency benchmark?");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It times system calls, task switches, starting threads and programs, wake-ups, timers, page faults and "
            "small-file operations for about %.0f seconds. Light load: one or two CPUs are busy, never all of them.\n\n"
            "Nothing on the system is changed. The file test works in its own temporary folder in ~/.cache/srs, which is "
            "removed at the end. Close other programs for steadier numbers.", 1 + 2.4 * n / 20000 + s);
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
    }
    if (w->sub == BK_COMPUTE) {
        GtkWidget *d;
        int ok;
        cp_cfg c;
        cp_cfg_default(&c);
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_threads));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        c.threads = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_threads));
        c.seconds = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        c.single_only = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->cp_single));
        c.multi_only = allcores_on(w);
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
                                   "Start the CPU Compute benchmark?");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It runs matrix multiply, peak multiply-add, FFT, N-body, Mandelbrot and a small ray tracer for about %.0f seconds, "
            "%s%s.\n\n%s%s"
            "An unstable overclock or undervolt can crash the PC under this kind of load. Tick \"1 thread only\" to keep it light. "
            "Close other programs for accurate results.",
            cp_estimate_seconds(&c), c.multi_only ? "on all threads at once only (All Cores: the 1-thread pass is skipped)" : "first on one thread",
            c.multi_only ? "" : c.single_only ? " only" : c.threads > 1 ? " and then on the chosen threads at once" : "",
            c.single_only ? "" : "With all threads every CPU is 100% busy and gets hot. ",
            cp_isa_best() == CP_ISA_AVX512 ? "This CPU has AVX-512, which draws a lot of power. " : "");
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
    }
    if (w->sub == BK_WORK) {
        GtkWidget *d;
        int ok, i;
        wk_cfg c;
        wk_cfg_default(&c);
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_threads));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        c.threads = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_threads));
        c.seconds = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        c.single_only = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->cp_single));
        c.multi_only = allcores_on(w);
        for (i = 0; i < WK_NGROUP; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->wk_grp[i]))) c.run_mask |= 1u << i;
        for (i = 0; i < WK_NLIB; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->wk_lib[i]))) c.codec_mask |= 1u << i;
        if (!c.run_mask) { gtk_label_set_text(GTK_LABEL(w->bm_status), "Not started: tick at least one test group"); return; }
        if ((c.run_mask >> WK_COMPRESS & 1) && !c.codec_mask) {
            gtk_label_set_text(GTK_LABEL(w->bm_status), "Not started: tick at least one compression library, or untick Compression");
            return;
        }
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the Everyday Work benchmark?");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It runs compression, sorting, checksum, text and interpreter tests for about %.0f seconds, %s%s.\n\n"
            "%sThe test data is generated by SRS; none of your files are read or written (only the result is saved). "
            "Close other programs for accurate results.",
            wk_estimate_seconds(&c), c.multi_only ? "on all threads at once only (All Cores: the 1-thread pass is skipped)" : "first on one thread",
            c.multi_only ? "" : c.single_only ? " only" : c.threads > 1 ? " and then on the chosen threads at once" : "",
            c.single_only ? "" : "With all threads every CPU is 100% busy, and xz / zstd -19 use about 100 MB of memory per thread. ");
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
    }
    if (w->sub == BK_BENCH || w->sub == BK_IPI || w->sub == BK_LAT || w->sub == BK_PI || w->sub == BK_CRYPTO || w->sub == BK_PRIME) {
        bench_ask q;
        char title[200], body[2048];
        int heavy;
        memset(&q, 0, sizeof q);
        if (w->sub == BK_BENCH) {
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
            q.kind = BA_BENCH;
            q.mode = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_mode));
            q.secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        } else if (w->sub == BK_IPI) {
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_cpus));
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_rounds));
            q.kind = BA_IPI;
            q.cpus = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_cpus));
            q.rounds = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_rounds));
        } else if (w->sub == BK_LAT) {
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_max));
            q.kind = BA_LAT;
            q.max_mb = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_max));
        } else {
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_threads));
            q.threads = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_threads));
            if (w->sub == BK_PI) {   /* the same size lookup as the run below */
                int sp = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->bm_superpi)), i, n = 0, k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_digits));
                q.kind = BA_PI;
                q.digits = 1000000;
                for (i = 0; i < pi_size_count; i++)
                    if (pi_size_tab[i].superpi == sp && n++ == k) q.digits = (double)pi_size_tab[i].digits;
                q.algo = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_algo)) == 1 ? PI_AGM : PI_CHUDNOVSKY;
            } else if (w->sub == BK_CRYPTO) {
                gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
                q.kind = BA_CRYPTO;
                q.secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
                q.all_only = allcores_on(w);
            } else {
                int k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_limit));
                q.kind = BA_PRIME;
                q.limit = prime_limits[k < 0 ? 1 : k];
            }
        }
        if (w->sub == BK_BENCH && ron_k > 0) {   /* Run on one CCD: the question counts that CCD's threads */
            q.ccd_k = ron_k;
            snprintf(q.ccd_label, sizeof q.ccd_label, "%s", ron_label);
        }
        heavy = bench_ask_text(&q, title, sizeof title, body, sizeof body);
        if (heavy >= 0) {   /* -1: nothing would run in this mode (no efficiency cores): the run only says so */
            GtkWidget *d;
            int ok;
            d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, heavy ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION,
                                       GTK_BUTTONS_YES_NO, "%s", title);
            gtk_window_set_title(GTK_WINDOW(d), bk_title(w->sub));
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", body);
            if (heavy) gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
            ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
            gtk_widget_destroy(d);
            if (!ok || w->running || g_bench_busy || burn_active()) return;
        }
    }
    if (w->sub == BK_GPU) {
        GtkWidget *d;
        gpu_dev dv[GPU_MAXDEV];
        char why[300];
        int ok, n, k, dev = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gp_dev)) - 1;
        double secs, mem;
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->gp_mem));
        secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        mem = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->gp_mem));
        n = gpu_list(dv, GPU_MAXDEV, why, sizeof why);   /* lists the Vulkan devices only; nothing runs on a GPU */
        if (n <= 0) {
            char b[400];
            snprintf(b, sizeof b, "Not available: %s", n < 0 || why[0] ? why : "no Vulkan device found");
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
            return;
        }
        if (dev >= n) dev = -1;
        k = dev >= 0 ? dev : gpu_default_device(dv, n);
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the GPU benchmark?");
        gtk_window_set_title(GTK_WINDOW(d), "GPU Benchmark");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It runs short compute kernels and memory copies on %s through Vulkan for about %.0f seconds "
            "(%d tests, %.1f s of GPU time each, in pieces of about 25 ms so the desktop stays usable). "
            "The GPU works at full load while a test runs, so it gets warm and the fans may speed up.\n\n"
            "An unstable GPU overclock or undervolt can crash the PC or the display driver under this load. "
            "SRS never changes clocks, voltages or fans. Stop ends the run at once.\n\n"
            "For accurate results close games and other GPU programs, and do not run another benchmark at the same time.",
            dv[k].name, GT_N * secs * 1.5 + 2, GT_N, secs);   /* the window runs every test (GT_N; 11 since 4.1's fp16s) */
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
        j = g_new0(benchjob, 1);
        j->device = dev;
        j->secs = secs;
        j->size_mb = mem;
    } else
    if (w->sub == BK_GPUCOMPARE) {
        GtkWidget *d;
        gpu_dev dv[GPU_MAXDEV];
        char why[300], hint[300], list[200] = "", devname[300] = "the default GPU";
        int ok, n, k, nb = 0, dev = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gp_dev)) - 1;
        unsigned mask = 0;
        double secs;
        int li = w->gc_large ? gtk_combo_box_get_active(GTK_COMBO_BOX(w->gc_large)) : 0;
        int large = li == 1 ? 4096 : li == 2 ? 8192 : li == 3 ? GPUCMP_LARGE_AUTO : 0;   /* 4.1 */
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        for (k = 0; k < GB_N; k++) {
            if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->gc_back[k]))) continue;
            if (!gb_table[k]->available(hint, sizeof hint)) continue;   /* dlopen only */
            mask |= 1u << k;
            snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", nb ? ", " : "", gb_name[k]);
            nb++;
        }
        if (!nb) {
            gtk_label_set_text(GTK_LABEL(w->bm_status), w->avw ? "Checking which back ends are installed... press Run again in a moment"   /* the boxes are still grey */
                                                              : "Not started: tick at least one back end that is installed");
            return;
        }
        if (mask >> GB_CUDA & 1) ctk_maybe_ask(GTK_WINDOW(w->win), 0);   /* once: the optional NVIDIA CUDA toolkit */
        n = gpu_list(dv, GPU_MAXDEV, why, sizeof why);   /* the Vulkan list only: no HIP / CUDA / OpenCL runtime is started (no
                                                            hipInit / cuInit / OpenCL platform query) before Yes; available() and the
                                                            toolkit question above only dlopen / dlsym the libraries */
        if (n > 0) {
            if (dev >= n) dev = -1;
            k = dev >= 0 ? dev : gpu_default_device(dv, n);
            snprintf(devname, sizeof devname, "%.250s", dv[k].name);
        }
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the GPU Compute comparison?");
        gtk_window_set_title(GTK_WINDOW(d), "GPU Compute Comparison");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "It runs the same tests - matrix multiplication in FP32, FP16 and FP64 with SRS's own kernel and with the vendor's "
            "library (FP16 also on the card's matrix units), multiply-add, memory copy, upload, download and the launch round trip - through %s on %s, "
            "%.1f s of GPU time per test and back end%s: up to about %.0f seconds at full GPU load.\n\n"
            "ROCm / HIP, CUDA and OpenCL start their own runtimes when it begins. An unstable GPU overclock or undervolt can "
            "crash the PC or the display driver under this load. SRS never changes clocks, voltages or fans. Stop ends the run at once.",
            list, devname, secs, large == 4096 ? ", plus the large matrix rows at 4096 x 4096" : large == 8192 ? ", plus the large matrix rows at 8192 x 8192" :
            large ? ", plus large matrix rows at the size the video memory allows" : "", gpucmp_estimate_s(nb, secs, large));
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) return;
        j = g_new0(benchjob, 1);
        j->device = dev;
        j->groups = mask;
        j->secs = secs;
        j->large = large;
    } else
    if (w->sub == BK_NET) {
        GtkWidget *d;
        int local = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->nt_local)), inet = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->nt_inet));
        int k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->nt_ipv));
        net_cfg c;
        net_where where;
        char ask[2048];
        net_cfg_default(&c);
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_threads));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        c.streams = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_threads));
        c.secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        c.ipv = k == 1 ? 4 : k == 2 ? 6 : 0;
        if (!local && !inet) { gtk_label_set_text(GTK_LABEL(w->bm_status), "Not started: tick On this computer, Internet speed test or both"); return; }
        if (inet && !net_probe(&c, &where)) {
            d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
                                       "The internet speed test cannot run");
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s.%s", where.problem,
                                                     local ? " Only the test on this computer can run." : "");
            gtk_dialog_run(GTK_DIALOG(d));
            gtk_widget_destroy(d);
            inet = 0;
            if (!local) return;
        }
        if (local) {
            int ok;
            d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                       "Start the network test on this computer?");
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
                "It sends data between two programs on this PC through the loopback connection (127.0.0.1): TCP speed with 1 and %d "
                "streams, UDP speed and packet loss, and the round trip time, for about %.0f seconds. Nothing leaves the computer "
                "and no network card is used. Up to %d CPUs are busy while it runs.%s",
                c.streams, 3 * c.secs + 2 * (c.secs < 1 ? c.secs : 1) + 1, c.streams + 1,
                inet ? "\n\nThe internet speed test is asked about separately next." : "");
            ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
            gtk_widget_destroy(d);
            if (!ok) return;
        }
        if (inet) {   /* never without its own Yes; the default button is No */
            int ok;
            net_ask_text(&c, &where, ask, sizeof ask);
            d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
                                       "Run the internet speed test?");
            gtk_window_set_title(GTK_WINDOW(d), "Internet speed test");
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", ask);
            gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
            ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
            gtk_widget_destroy(d);
            if (!ok) {
                inet = 0;
                if (!local) return;
            }
        }
        if (w->running || g_bench_busy || burn_active()) return;
        j = g_new0(benchjob, 1);
        j->net_local = local;
        j->net_internet = inet;
        j->threads = c.streams;
        j->secs = c.secs;
        j->ipv = c.ipv;
    } else
    if (w->sub == BK_STORAGE && w->st_mode && gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_mode)) == 1) {
        /* 4.2: SLC cache size. No speed-test pre-check: slc_ask_text decides (the same step as the run, so they agree) */
        slc_cfg sc;
        GtkWidget *d;
        char title[300], body[4096];
        char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(w->st_dir));
        int ok, usb = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->st_usb));
        memset(&sc, 0, sizeof sc);
        sc.dir = dir;
        sc.allow_usb = usb;
        if (!slc_ask_text(&sc, title, sizeof title, body, sizeof body)) {
            char b[4200];
            snprintf(b, sizeof b, "Not started: %s", body);
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
            if (getenv("SRS_TEST_BENCH_AUTO")) fprintf(stderr, "SRS-TEST: bench storage-slc not started status=%s\n", b);
            g_free(dir);
            return;
        }
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO, "%s", title);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", body);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_NO);
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) { g_free(dir); return; }
        storage_remember_dir(dir);
        j = g_new0(benchjob, 1);
        j->dir = dir;
        j->slc = 1;
        j->allow_usb = usb;
    } else
    if (w->sub == BK_STORAGE) {
        static const double sizes[] = { 256, 1024, 4096, 16384 };
        storage_where where;
        GtkWidget *d;
        char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(w->st_dir));
        int ok, k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_size)), usb = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->st_usb));
        double mb = sizes[k < 0 ? 1 : k];
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        if (!dir || !storage_probe(dir, &where) || (where.usb && !usb)) {
            char b[400];
            snprintf(b, sizeof b, "Not started: %s", !dir ? "choose a folder" : where.problem[0] ? where.problem :
                                                       "the folder is on a USB drive - tick Allow USB drives to test it");
            gtk_label_set_text(GTK_LABEL(w->bm_status), b);
            g_free(dir);
            return;
        }
        d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                                   "Start the storage benchmark on %s?", where.model[0] ? where.model : where.disk);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            "Connection: %s. Folder: %s (%s).\n\n"
            "SRS writes a new temporary test file of %.0f MB there, then reads and rewrites it for %.0f seconds per test "
            "(6 tests). Your existing files are not touched; the test file has no name while the test runs and is gone at the end, "
            "even if SRS is stopped or crashes.%s",
            where.transport, where.folder, where.fstype, mb, gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs)),
            where.rotational ? "\n\nThis is a hard disk: the random tests are slow and noisy." :
            where.usb ? "\n\nThis is a USB drive: some USB enclosures drop off under heavy load. Make sure nothing important is open on it." : "");
        ok = bench_test_yes() || gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
        if (!ok || w->running || g_bench_busy || burn_active()) { g_free(dir); return; }
        storage_remember_dir(dir);
        j = g_new0(benchjob, 1);
        j->dir = dir;
        j->size_mb = mb;
        j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        j->profile = gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_profile)) == 1;
        j->allow_usb = usb;
    } else
    j = g_new0(benchjob, 1);
    j->w = w;
    j->sub = w->sub;
    j->ccd = runon;   /* 4.3: X3D_RUN_ALL except on the CPU Benchmark / Cache & Memory pages with a CCD chosen */
    j->all_only = allcores_on(w);   /* All Cores: Crypto, Compute and Everyday Work skip their 1-thread pass */
    if (w->sub == BK_BENCH) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
        j->mode = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_mode));
        j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
    } else if (w->sub == BK_IPI) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_cpus));
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_rounds));
        j->cpus = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_cpus));
        j->rounds = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_rounds));
    } else if (w->sub == BK_LAT) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_max));
        j->max = (long)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_max)) * 1024 * 1024;
    } else if (w->sub == BK_STORAGE || w->sub == BK_NET || w->sub == BK_GPU || w->sub == BK_GPUCOMPARE) {
        /* filled in above */
    } else if (w->sub == BK_OSLAT) {
        j->max = (long)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_max));
        j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
    } else {
        int k;
        gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_threads));
        j->threads = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w->bm_threads));
        if (w->sub == BK_PI) {
            int sp = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->bm_superpi)), i, n = 0;
            k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_digits));
            j->digits = 1000000;
            for (i = 0; i < pi_size_count; i++)
                if (pi_size_tab[i].superpi == sp && n++ == k) j->digits = pi_size_tab[i].digits;
            j->algo = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_algo)) == 1 ? PI_AGM : PI_CHUDNOVSKY;
        } else if (w->sub == BK_PRIME) {
            k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_limit));
            j->limit = prime_limits[k < 0 ? 1 : k];
        } else if (w->sub == BK_COMPUTE) {
            k = gtk_combo_box_get_active(GTK_COMBO_BOX(w->cp_isa));
            j->isa = k < 0 ? CP_ISA_AUTO : k;
            j->single = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->cp_single));
            j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        } else if (w->sub == BK_WORK) {
            int i;
            j->single = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->cp_single));
            j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
            for (i = 0; i < WK_NGROUP; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->wk_grp[i]))) j->groups |= 1u << i;
            for (i = 0; i < WK_NLIB; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->wk_lib[i]))) j->libs |= 1u << i;
        } else {   /* crypto, cache & memory */
            gtk_spin_button_update(GTK_SPIN_BUTTON(w->bm_secs));
            j->secs = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->bm_secs));
        }
    }
    {   /* 4.0: the last look, after the questions (a heavy load may have started in another window meanwhile) */
        const char *hw = gate_why(bk_kind(w->sub));
        if (hw) {
            char msg[360];
            snprintf(msg, sizeof msg, "Not started - %s", hw);
            gtk_label_set_text(GTK_LABEL(w->bm_status), msg);
            g_free(j->dir);
            g_free(j);
            return;
        }
    }
    w->running = 1;
    w->cancelp = &j->cancel;   /* every engine stops at its next measurement (bench_set_cancel for the older ones) */
    w->run_t0 = g_get_monotonic_time() / 1e6;
    gtk_widget_set_sensitive(w->bm_run, FALSE);
    if (w->bm_runall) gtk_widget_set_sensitive(w->bm_runall, FALSE);
    if (w->bm_stop && w->cancelp) gtk_widget_set_sensitive(w->bm_stop, TRUE);
    if (w->st_mode) gtk_widget_set_sensitive(w->st_mode, FALSE);   /* 4.2: the shown result stays the running test's */
    gtk_label_set_text(GTK_LABEL(w->bm_status), "Running...");
    if (w->sub >= BK_PI && !w->timer) w->timer = g_timeout_add(500, bench_tick, w);
    g_bench_busy = 1;
    g_load_name = w->sub == BK_BENCH ? "CPU Benchmark" : bk_title(w->sub);
    bench_lock_take(g_load_name);
    w->jobw = &j->w;
    th = g_thread_try_new("srs-bench", bench_worker, j, NULL);
    if (th) { g_thread_unref(th); load_ui_update(); }
    else {
        w->jobw = NULL;
        g_bench_busy = 0;
        g_load_name = NULL;
        bench_lock_release();
        w->running = 0;
        w->cancelp = NULL;
        if (w->timer) { g_source_remove(w->timer); w->timer = 0; }
        gtk_widget_set_sensitive(w->bm_run, TRUE);
        if (w->st_mode) gtk_widget_set_sensitive(w->st_mode, TRUE);
        g_free(j->dir);
        g_free(j);
    }
}

/* 4.2: Storage Test choice: SLC cache size has no test file size, seconds per test or random-test profile (one long
   write); show the last result of the chosen test */
static void on_storage_mode(GtkWidget *x, gpointer data)
{
    swin *w = data;
    int speed = !w->st_mode || gtk_combo_box_get_active(GTK_COMBO_BOX(w->st_mode)) != 1;
    srs_out o;
    gctx g;
    (void)x;
    if (w->st_size) gtk_widget_set_sensitive(w->st_size, speed);
    if (w->st_size_l) gtk_widget_set_sensitive(w->st_size_l, speed);
    if (w->bm_secs) gtk_widget_set_sensitive(w->bm_secs, speed);
    if (w->st_secs_l) gtk_widget_set_sensitive(w->st_secs_l, speed);
    if (w->st_profile) gtk_widget_set_sensitive(w->st_profile, speed);
    if (w->running || !w->buf) return;   /* a running test keeps its own page */
    out_begin(w, &o, &g, NULL);
    {   /* 4.3 Task 33b: the test this page last ran comes back in colour (while its file is still that run's) */
        int found = 0;
        bench_show_rec(w->bm_rec && !strcmp(w->bm_rec_name, st_result(w)) ? w->bm_rec : NULL, st_result(w), &o, &found);
        if (!found) so_note(&o, "Not run yet. Press Run.");
    }
}

/* Storage: show which drive the chosen folder is on (never the serial number) */
static void on_storage_dir(GtkWidget *x, gpointer data)
{
    swin *w = data;
    char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(w->st_dir)), b[600];
    storage_where s;
    (void)x;
    if (!w->st_info) return;
    if (!dir) { gtk_label_set_text(GTK_LABEL(w->st_info), "Choose a folder on the drive to test."); return; }
    storage_probe(dir, &s);
    if (s.problem[0]) snprintf(b, sizeof b, "Cannot test here: %s.", s.problem);
    else snprintf(b, sizeof b, "Drive: %s (%s), %s, %.0f GB free.%s", s.model[0] ? s.model : s.disk[0] ? s.disk : "unknown",
                  s.transport[0] ? s.transport : "unknown connection", s.fstype, s.free_bytes / 1e9,
                  s.usb ? " USB drive: tick Allow USB drives to test it." : "");
    gtk_label_set_text(GTK_LABEL(w->st_info), b);
    g_free(dir);
}

/* the Storage page's folder button, made when it is first needed: a file chooser lists every drive and mount with its icon
   when it is made, which cost every start of SRS about a tenth of a second */
static void st_dir_need(swin *w)
{
    char *last = NULL, *f;
    if (w->st_dir || !w->st_dirbox) return;
    w->st_dir = gtk_file_chooser_button_new("Choose a folder on the drive to test", GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    /* the folder of the last run, else the home folder */
    f = g_build_filename(g_get_home_dir(), ".cache", "srs", "storage-folder.txt", NULL);
    if (g_file_get_contents(f, &last, NULL, NULL)) g_strstrip(last);
    gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(w->st_dir), last && *last && g_file_test(last, G_FILE_TEST_IS_DIR) ? last : g_get_home_dir());
    g_free(last);
    g_free(f);
    gtk_widget_set_tooltip_text(w->st_dir, "The test file goes into this folder, so the drive that holds it is tested. Existing files are never touched.");
    g_signal_connect(w->st_dir, "selection-changed", G_CALLBACK(on_storage_dir), w);
    gtk_box_pack_start(GTK_BOX(w->st_dirbox), w->st_dir, FALSE, FALSE, 0);
    gtk_widget_show_all(w->st_dir);
    on_storage_dir(NULL, w);
}
static void on_storage_shown(GtkWidget *x, gpointer data) { (void)x; st_dir_need(data); }

/* SRS Pi: fill the Digits list with the decimal sizes or the SuperPi (power-of-two) sizes; 1M stays chosen */
static void on_pi_sizes(GtkWidget *x, gpointer data)
{
    swin *w = data;
    int sp = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w->bm_superpi)), i, n = 0, sel = 0;
    (void)x;
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w->bm_digits));
    for (i = 0; i < pi_size_count; i++) {
        if (pi_size_tab[i].superpi != sp) continue;
        if (pi_size_tab[i].digits == (sp ? 1048576u : 1000000u)) sel = n;
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_digits), pi_size_tab[i].label);
        n++;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_digits), sel);
}

static GtkWidget *threads_spin(swin *w, GtkWidget *row, int def, const char *tip)
{
    gtk_box_pack_start(GTK_BOX(row), lbl("Threads"), FALSE, FALSE, 0);
    w->bm_threads = spin(1, burn_ncpu(), 1, def);
    gtk_widget_set_tooltip_text(w->bm_threads, tip);
    gtk_box_pack_start(GTK_BOX(row), w->bm_threads, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), allcores_btn(w), FALSE, FALSE, 0);
    return w->bm_threads;
}

/* GPU windows: the device list is read only when the user opens it. It is always the Vulkan list (like vulkaninfo:
   a Vulkan instance is created and the devices are named, no work is sent); HIP, CUDA and OpenCL are never started
   before the user said Yes - GPU Burnin finds the picked GPU in their own list by its PCI address after Yes */
static void on_gpu_devs(GObject *x, GParamSpec *ps, gpointer data)
{
    swin *w = data;
    gpu_dev d[GPU_MAXDEV];
    char why[300], b[400];
    int n, i;
    gboolean shown = FALSE;
    (void)ps;
    g_object_get(x, "popup-shown", &shown, NULL);
    if (w->gp_filled || !shown) return;
    w->gp_filled = 1;
    n = gpu_list(d, GPU_MAXDEV, why, sizeof why);
    if (n <= 0) {
        snprintf(b, sizeof b, "(no Vulkan device: %s)", why[0] ? why : "none found");
        gtk_widget_set_tooltip_text(w->gp_dev, b);
        return;
    }
    for (i = 0; i < n; i++) {
        snprintf(b, sizeof b, "%d: %.250s (%.100s)", i, d[i].name, d[i].type);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gp_dev), b);
        snprintf(w->gp_pci[i], sizeof w->gp_pci[i], "%s", d[i].pci);
    }
}
static void gpu_device_defaults(swin *w)
{
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w->gp_dev));
    if (w->kind == W_BURN) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gp_dev), "The first GPU");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gp_dev), "All GPUs");
    } else gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gp_dev), "Default (the first discrete GPU)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(w->gp_dev), 0);
    w->gp_filled = 0;
}
/* GPU Burnin: another back end has its own device list */
/* GPU Burnin / GPU Compute comparison windows: which back ends are installed. available() only dlopens the libraries
   (no runtime starts), but ROCm's are over 100 MB, so it runs on a worker thread and the window fills in afterwards */
typedef struct { swin *w; int av[GB_N]; char hint[GB_N][300]; } gpu_avjob;
static void on_gpu_back(GtkWidget *x, gpointer data);
static gboolean gpu_av_done(gpointer data)
{
    gpu_avjob *a = data;
    swin *w = a->w;
    int k;
    if (w && g_ptr_array_find(g_wins, w, NULL)) {
        w->avw = NULL;
        if (w->kind == W_BENCH && w->sub == BK_GPUCOMPARE)
            for (k = 0; k < GB_N; k++) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->gc_back[k]), a->av[k]);
                gtk_widget_set_sensitive(w->gc_back[k], a->av[k]);
                gtk_widget_set_tooltip_text(w->gc_back[k], a->av[k] ? (k == GB_OPENCL ? "Installed. Every OpenCL driver on this GPU gets its own column."
                                                                       : k == GB_CUDA ? "Installed. Labelled CUDA (ZLUDA) when the CUDA library is ZLUDA."
                                                                       : "Installed.") : a->hint[k]);
            }
        else if (w->kind == W_BURN) {
            char b[900] = "";
            int act = gtk_combo_box_get_active(GTK_COMBO_BOX(w->gb_back));
            g_signal_handlers_block_by_func(w->gb_back, G_CALLBACK(on_gpu_back), w);
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w->gb_back));
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_back), "Auto (Vulkan)");
            for (k = 0; k < GB_N; k++) {
                char e[120];
                snprintf(e, sizeof e, "%s%s", gb_name[k], a->av[k] ? "" : " (not installed)");
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gb_back), e);
                snprintf(b + strlen(b), sizeof b - strlen(b), "%s%s: %s", k ? ";  " : "", gb_name[k], a->av[k] ? "installed" : a->hint[k]);
            }
            gtk_combo_box_set_active(GTK_COMBO_BOX(w->gb_back), act < 0 ? 0 : act);
            g_signal_handlers_unblock_by_func(w->gb_back, G_CALLBACK(on_gpu_back), w);
            gtk_label_set_text(GTK_LABEL(w->gb_info), b);
        }
    }
    g_free(a);
    return G_SOURCE_REMOVE;
}
static gpointer gpu_av_thread(gpointer data)
{
    gpu_avjob *a = data;
    int k;
    for (k = 0; k < GB_N; k++) a->av[k] = gb_table[k]->available(a->hint[k], sizeof a->hint[k]);
    if (a->av[GB_CUDA] && ctk_ask_get()) {   /* ask apt-cache now (Debian / Ubuntu), so the CUDA toolkit question on Run does not wait */
        ctk_plan pl;
        ctk_plan_install(&pl);
    }
    g_idle_add(gpu_av_done, a);
    return NULL;
}
static void gpu_av_start(swin *w)
{
    gpu_avjob *a = g_new0(gpu_avjob, 1);
    GThread *th;
    a->w = w;
    w->avw = &a->w;
    if ((th = g_thread_try_new("srs-gpu-av", gpu_av_thread, a, NULL))) g_thread_unref(th);
    else gpu_av_thread(a);   /* no thread: check here */
}

static void on_gpu_back(GtkWidget *x, gpointer data)
{
    (void)x;
    gpu_device_defaults(data);
}
static void gpu_device_combo(swin *w, GtkWidget *row)
{
    gtk_box_pack_start(GTK_BOX(row), lbl("GPU"), FALSE, FALSE, 0);
    w->gp_dev = gtk_combo_box_text_new();
    gpu_device_defaults(w);
    gtk_widget_set_tooltip_text(w->gp_dev, "Open the list to see the GPUs of this PC. The list comes from Vulkan (like vulkaninfo: the GPUs are named, "
                                           "no work is sent); ROCm / HIP, CUDA and OpenCL start only after you answer Yes.");
    g_signal_connect(w->gp_dev, "notify::popup-shown", G_CALLBACK(on_gpu_devs), w);
    gtk_box_pack_start(GTK_BOX(row), w->gp_dev, FALSE, FALSE, 0);
}

/* 4.3 Task 33 (spec F4): "Run on" - the whole CPU (the default) or one CCD - on the CPU Benchmark and Cache & Memory pages.
   Offered only on AMD CPUs with two CCDs (x3d_run_choices; hidden elsewhere, and a hidden choice always runs on the whole CPU,
   whatever SRSDEF.ini says). The CPU's CCDs are read once, when the page is built (x3d_read: /sys, nothing more on the GTK
   thread then); a CCD SRS may not use (taskset, a cgroup) is refused when Run is pressed (bench_ccd_cpus: "Not started:
   <why>"). The choice is kept per page in SRSDEF.ini ("Benchmark Run On" /
   "Cache Memory Run On": all / ccd0 / ccd1), and only that key is written when it changes (settings_save would also store
   choices nobody made yet - see bootcheck_login_default). Only the benchmark's own threads are pinned, by the engine. */
static char *runon_saved(int sub) { return sub == BK_BENCH ? g_runon_bench : g_runon_cm; }
static void ini_set_one(const char *key, const char *val)
{
    GKeyFile *kf = g_key_file_new();
    char *dir = g_path_get_dirname(g_ini);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    g_key_file_load_from_file(kf, g_ini, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_string(kf, "SRSDEF", key, val);
    g_key_file_save_to_file(kf, g_ini, NULL);
    g_key_file_free(kf);
}
static void on_runon(GtkComboBox *cb, gpointer d)
{
    swin *w = d;
    int i = gtk_combo_box_get_active(cb);
    char *v = runon_saved(w->sub);
    if (i < 0 || i >= w->runon_n) return;
    if (w->runon_ccd[i] == X3D_RUN_ALL) snprintf(v, sizeof g_runon_bench, "all");
    else snprintf(v, sizeof g_runon_bench, "ccd%d", w->runon_ccd[i]);
    ini_set_one(w->sub == BK_BENCH ? "Benchmark Run On" : "Cache Memory Run On", v);
}
/* the page's choice: X3D_RUN_ALL (the whole CPU) when it is hidden or nothing is chosen */
static int runon_get(swin *w)
{
    int i = w->bm_runon ? gtk_combo_box_get_active(GTK_COMBO_BOX(w->bm_runon)) : -1;
    return i >= 0 && i < w->runon_n ? w->runon_ccd[i] : X3D_RUN_ALL;
}
static void runon_add(swin *w, GtkWidget *row)
{
    x3d_info *x = g_new0(x3d_info, 1);
    int ccd[4], n, i, act = 0, want = X3D_RUN_ALL;
    char label[4][40];
    const char *sv = runon_saved(w->sub);
    x3d_read(x);
    n = x3d_run_choices(x, ccd, label, 4);
    g_free(x);
    if (n <= 1) return;   /* not a two-CCD AMD chip: no choice, the whole CPU */
    if (!strncmp(sv, "ccd", 3)) want = sv[3] - '0';
    w->bm_runon = gtk_combo_box_text_new();
    w->runon_n = 0;
    for (i = 0; i < n && w->runon_n < 4; i++) {
        if (ccd[i] == want) act = w->runon_n;
        w->runon_ccd[w->runon_n++] = ccd[i];
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_runon), label[i]);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_runon), act);
    gtk_widget_set_tooltip_text(w->bm_runon, "Whole CPU (the default) or one CCD - the group of cores that shares one L3 cache; "
                                             "\"(V-Cache)\" marks the CCD with the stacked cache. On one CCD only this benchmark's own "
                                             "threads are kept on that CCD's CPU threads while it runs; nothing else on the PC is moved "
                                             "or changed. A CCD run is compared only with earlier runs on the same CCD.");
    g_signal_connect(w->bm_runon, "changed", G_CALLBACK(on_runon), w);   /* after set_active: opening the page writes nothing */
    gtk_box_pack_start(GTK_BOX(row), lbl("Run on"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), w->bm_runon, FALSE, FALSE, 0);
}

static void build_bench(swin *w, GtkWidget *vb)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    int m;
    if (w->sub == BK_BENCH) {
        gtk_box_pack_start(GTK_BOX(row), lbl("Mode"), FALSE, FALSE, 0);
        w->bm_mode = gtk_combo_box_text_new();
        for (m = 0; m < BM_COUNT; m++) {
            char l[200];
            snprintf(l, sizeof l, "%s - %s", bench_mode_id((bench_mode)m) + 10, bench_mode_desc((bench_mode)m));
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_mode), l);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_mode), 0);
        gtk_box_pack_start(GTK_BOX(row), w->bm_mode, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per measurement"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
    } else if (w->sub == BK_IPI) {
        gtk_box_pack_start(GTK_BOX(row), lbl("CPUs"), FALSE, FALSE, 0);
        w->bm_cpus = spin(2, burn_ncpu(), 1, burn_ncpu());
        gtk_box_pack_start(GTK_BOX(row), w->bm_cpus, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Rounds per pair"), FALSE, FALSE, 0);
        w->bm_rounds = spin(1000, 1000000, 1000, 20000);
        gtk_box_pack_start(GTK_BOX(row), w->bm_rounds, FALSE, FALSE, 0);
    } else if (w->sub == BK_LAT) {
        gtk_box_pack_start(GTK_BOX(row), lbl("Largest block (MB)"), FALSE, FALSE, 0);
        w->bm_max = spin(1, 4096, 1, 256);
        gtk_box_pack_start(GTK_BOX(row), w->bm_max, FALSE, FALSE, 0);
    } else if (w->sub == BK_PI) {
        gtk_box_pack_start(GTK_BOX(row), lbl("Digits"), FALSE, FALSE, 0);
        w->bm_digits = gtk_combo_box_text_new();
        gtk_box_pack_start(GTK_BOX(row), w->bm_digits, FALSE, FALSE, 0);
        w->bm_superpi = gtk_check_button_new_with_mnemonic("Super_Pi sizes");
        gtk_widget_set_tooltip_text(w->bm_superpi, "Powers of two, the digit counts SuperPi uses: its \"1M\" is 1,048,576 digits, "
                                                   "its \"32M\" 33,554,432. Off: round decimal sizes (1 million = 1,000,000).");
        g_signal_connect(w->bm_superpi, "toggled", G_CALLBACK(on_pi_sizes), w);
        gtk_box_pack_start(GTK_BOX(row), w->bm_superpi, FALSE, FALSE, 0);
        on_pi_sizes(NULL, w);
        gtk_box_pack_start(GTK_BOX(row), lbl("Method"), FALSE, FALSE, 0);
        w->bm_algo = gtk_combo_box_text_new();
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_algo), "Chudnovsky (fast, can use threads)");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_algo), "Gauss-Legendre / AGM (SuperPi's method, 1 thread)");
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_algo), 0);
        gtk_box_pack_start(GTK_BOX(row), w->bm_algo, FALSE, FALSE, 0);
        threads_spin(w, row, 1, "1 = single-thread score (like SuperPi). More threads split the series between cores.");
    } else if (w->sub == BK_PRIME) {
        static const char *const lim[] = { "100 million", "1 billion", "10 billion", "100 billion (long)" };
        gtk_box_pack_start(GTK_BOX(row), lbl("Count primes up to"), FALSE, FALSE, 0);
        w->bm_limit = gtk_combo_box_text_new();
        for (m = 0; m < 4; m++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->bm_limit), lim[m]);
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->bm_limit), 2);
        gtk_box_pack_start(GTK_BOX(row), w->bm_limit, FALSE, FALSE, 0);
        threads_spin(w, row, burn_ncpu(), "Threads that share the work. 1 = single-thread score.");
    } else if (w->sub == BK_STORAGE) {
        static const char *const sz[] = { "256 MB", "1 GB", "4 GB", "16 GB" };
        gtk_box_pack_start(GTK_BOX(row), lbl("Folder"), FALSE, FALSE, 0);
        w->st_dirbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);   /* the folder button goes in here when the page is first shown (st_dir_need) */
        g_signal_connect(w->st_dirbox, "map", G_CALLBACK(on_storage_shown), w);
        gtk_box_pack_start(GTK_BOX(row), w->st_dirbox, FALSE, FALSE, 0);
        w->st_size_l = lbl("Test file");
        gtk_box_pack_start(GTK_BOX(row), w->st_size_l, FALSE, FALSE, 0);
        w->st_size = gtk_combo_box_text_new();
        for (m = 0; m < 4; m++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->st_size), sz[m]);
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->st_size), 1);
        gtk_box_pack_start(GTK_BOX(row), w->st_size, FALSE, FALSE, 0);
        w->st_secs_l = lbl("Seconds per test");
        gtk_box_pack_start(GTK_BOX(row), w->st_secs_l, FALSE, FALSE, 0);
        w->bm_secs = spin(1, 60, 1, 5);
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        w->st_profile = gtk_combo_box_text_new();
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->st_profile), "Standard (4K random Q32T16)");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->st_profile), "Light (4K random Q8T4)");
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->st_profile), 0);
        gtk_widget_set_tooltip_text(w->st_profile, "Q = requests in flight per thread, T = threads. Light uses at most 4 threads.");
        gtk_box_pack_start(GTK_BOX(row), w->st_profile, FALSE, FALSE, 0);
        w->st_usb = gtk_check_button_new_with_mnemonic("Allow _USB drives");
        gtk_widget_set_tooltip_text(w->st_usb, "Off by default: some USB enclosures drop off under heavy load.");
        gtk_box_pack_start(GTK_BOX(row), w->st_usb, FALSE, FALSE, 0);
        w->st_mode = gtk_combo_box_text_new();   /* 4.2: packed at the start of the second row (the first one is full) */
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->st_mode), "Read / write speed");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->st_mode), "SLC cache size (one long write)");
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->st_mode), 0);
        gtk_widget_set_tooltip_text(w->st_mode, "SLC cache size writes one long file (tens of GB) until the drive's write speed drops, "
                                                "to find how big its fast cache is today. Asks first.");
        g_signal_connect(w->st_mode, "changed", G_CALLBACK(on_storage_mode), w);
    } else if (w->sub == BK_OSLAT) {
        gtk_box_pack_start(GTK_BOX(row), lbl("Samples"), FALSE, FALSE, 0);
        w->bm_max = spin(1000, 200000, 1000, 20000);
        gtk_widget_set_tooltip_text(w->bm_max, "Samples for the fast tests; thread / process start, wake-ups and files use a tenth.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_max, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Tick test (s)"), FALSE, FALSE, 0);
        w->bm_secs = spin(1, 60, 1, 3);
        gtk_widget_set_tooltip_text(w->bm_secs, "How long a 1 ms periodic timer is watched for late wake-ups.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
    } else if (w->sub == BK_COMPUTE) {
        threads_spin(w, row, burn_ncpu(), "The right-hand column uses this many threads (one per CPU); the left column always uses one.");
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 0.5);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_widget_set_tooltip_text(w->bm_secs, "Measuring time of each of the 9 tests, per column.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Code"), FALSE, FALSE, 0);
        w->cp_isa = gtk_combo_box_text_new();
        for (m = CP_ISA_AUTO; m < CP_NISA; m++) {
            char l[80];
            snprintf(l, sizeof l, "%s%s", m == CP_ISA_AUTO ? "Best this CPU has: " : cp_isa_name(m),
                     m == CP_ISA_AUTO ? cp_isa_name(cp_isa_best()) : m == CP_ISA_C || cp_isa_ok(m) ? "" : " (not on this CPU)");
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->cp_isa), l);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->cp_isa), 0);
        gtk_widget_set_tooltip_text(w->cp_isa, "The instruction set for matrix multiply, multiply-add, N-body and Mandelbrot. "
                                               "A choice the CPU lacks falls back to the best it has. FFT and the ray tracer are plain C.");
        gtk_box_pack_start(GTK_BOX(row), w->cp_isa, FALSE, FALSE, 0);
        w->cp_single = gtk_check_button_new_with_mnemonic("_1 thread only");
        gtk_widget_set_tooltip_text(w->cp_single, "Skip the all-threads column: light load, about half the time.");
        gtk_box_pack_start(GTK_BOX(row), w->cp_single, FALSE, FALSE, 0);
    } else if (w->sub == BK_WORK) {
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        threads_spin(w, row, burn_ncpu(), "The right-hand column uses this many threads (one per CPU); the left column always uses one.");
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 0.5);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_widget_set_tooltip_text(w->bm_secs, "Measuring time of each test, per column.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        w->cp_single = gtk_check_button_new_with_mnemonic("_1 thread only");
        gtk_widget_set_tooltip_text(w->cp_single, "Skip the all-threads column: light load, about half the time.");
        gtk_box_pack_start(GTK_BOX(row), w->cp_single, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("Tests"), FALSE, FALSE, 0);
        for (m = 0; m < WK_NGROUP; m++) {
            w->wk_grp[m] = gtk_check_button_new_with_label(wk_group_name[m]);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->wk_grp[m]), TRUE);
            gtk_box_pack_start(GTK_BOX(r2), w->wk_grp[m], FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(r2), lbl("   Libraries"), FALSE, FALSE, 0);
        for (m = 0; m < WK_NLIB; m++) {
            w->wk_lib[m] = gtk_check_button_new_with_label(wk_lib_id[m]);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->wk_lib[m]), TRUE);
            gtk_widget_set_tooltip_text(w->wk_lib[m], "Compression library of the system, loaded when the test runs; shown as \"not installed\" when missing.");
            gtk_box_pack_start(GTK_BOX(r2), w->wk_lib[m], FALSE, FALSE, 0);
        }
        w->wk_row = r2;   /* goes under the first row (below) */
    } else if (w->sub == BK_NET) {
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        net_cfg c;
        net_where where;
        char b[600], spd[48] = "";
        w->nt_local = gtk_check_button_new_with_mnemonic("On this _computer (loopback)");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->nt_local), TRUE);
        gtk_widget_set_tooltip_text(w->nt_local, "TCP / UDP speed and round trip time between two programs on this PC (127.0.0.1). Nothing leaves the computer.");
        gtk_box_pack_start(GTK_BOX(row), w->nt_local, FALSE, FALSE, 0);
        w->nt_inet = gtk_check_button_new_with_mnemonic("_Internet speed test (asks first)");
        gtk_widget_set_tooltip_text(w->nt_inet, "DNS, connect and HTTPS times and download / upload speed against speed.cloudflare.com. "
                                                "Uses up to about 1000 MB of data; asks first and says how much.");
        gtk_box_pack_start(GTK_BOX(row), w->nt_inet, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Streams"), FALSE, FALSE, 0);
        w->bm_threads = spin(1, NET_MAX_STREAMS, 1, 4);
        gtk_widget_set_tooltip_text(w->bm_threads, "Connections at once for the \"N streams\" tests.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_threads, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(1, 60, 1, 5);
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        w->nt_ipv = gtk_combo_box_text_new();
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->nt_ipv), "IPv4 or IPv6");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->nt_ipv), "IPv4 only");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->nt_ipv), "IPv6 only");
        gtk_combo_box_set_active(GTK_COMBO_BOX(w->nt_ipv), 0);
        gtk_widget_set_tooltip_text(w->nt_ipv, "For the internet test.");
        gtk_box_pack_start(GTK_BOX(row), w->nt_ipv, FALSE, FALSE, 0);
        net_cfg_default(&c);
        net_probe(&c, &where);   /* reads /proc and /sys only, sends nothing; also loads libcurl on the main thread */
        if (where.ifc.speed_mbps > 0) snprintf(spd, sizeof spd, ", %ld Mbit/s", where.ifc.speed_mbps);
        snprintf(b, sizeof b, "Connection: %s%s%s%s%s; %s", where.ifc.kind[0] ? where.ifc.kind : "none found",
                 where.ifc.name[0] ? " (" : "", where.ifc.name, where.ifc.name[0] ? ")" : "", spd,
                 where.curl[0] ? where.curl : "libcurl not installed: no download / upload test");
        w->nt_info = lbl(b);
        gtk_box_pack_start(GTK_BOX(r2), w->nt_info, FALSE, FALSE, 0);
        w->wk_row = r2;
    } else if (w->sub == BK_GPU) {
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        char hint[300], b[400];
        gpu_device_combo(w, row);
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_widget_set_tooltip_text(w->bm_secs, "GPU time per test. Longer = steadier numbers.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl("Memory test size (MiB, 0 = auto)"), FALSE, FALSE, 0);
        w->gp_mem = spin(0, 4096, 64, 0);
        gtk_widget_set_tooltip_text(w->gp_mem, "Buffer size of the video memory and upload / download tests. Auto = 256 MiB, less on small cards.");
        gtk_box_pack_start(GTK_BOX(row), w->gp_mem, FALSE, FALSE, 0);
        /* only dlopen here; opening the GPU list creates a Vulkan instance and names the GPUs (no work is sent) */
        if (gpu_available(hint, sizeof hint)) snprintf(b, sizeof b, "Vulkan: installed. The device list is read when you open it.");
        else snprintf(b, sizeof b, "Vulkan: %s", hint);
        gtk_box_pack_start(GTK_BOX(r2), lbl(b), FALSE, FALSE, 0);
        w->wk_row = r2;
    } else if (w->sub == BK_GPUCOMPARE) {
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        char hint[300];
        int k;
        gpu_device_combo(w, row);
        for (k = 0; k < GB_N; k++) {   /* filled by gpu_av_start: dlopen only, no runtime is started by opening the window */
            w->gc_back[k] = gtk_check_button_new_with_label(gb_name[k]);
            gtk_widget_set_sensitive(w->gc_back[k], FALSE);
            gtk_widget_set_tooltip_text(w->gc_back[k], "Checking whether it is installed...");
            gtk_box_pack_start(GTK_BOX(row), w->gc_back[k], FALSE, FALSE, 0);
        }
        (void)hint;
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
        {   /* 4.1: the optional large-matrix rows, remembered */
            static const char *const items[] = { "Off", "4096", "8192", "Auto (by video memory)" };
            gtk_box_pack_start(GTK_BOX(row), lbl("Large matrices"), FALSE, FALSE, 0);
            w->gc_large = gtk_combo_box_text_new();
            for (k = 0; k < 4; k++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w->gc_large), items[k]);
            gtk_combo_box_set_active(GTK_COMBO_BOX(w->gc_large), g_gc_large);
            gtk_widget_set_tooltip_text(w->gc_large, "Also run the FP32 and FP16 matrix multiply rows at 4096 x 4096 or 8192 x 8192, after the "
                                                     "1024 rows (Off keeps results comparable with earlier ones). Auto: 8192 on a graphics card "
                                                     "of its own with 8 GB or more, 4096 with 3 GB or more. A size runs only when the smaller size was quick enough and there is enough memory; if it is skipped, the report says why.");
            g_signal_connect(w->gc_large, "changed", G_CALLBACK(on_gc_large), NULL);
            gtk_box_pack_start(GTK_BOX(row), w->gc_large, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(r2), lbl("The GPU is chosen by its Vulkan device; the other back ends use the same card. "
                                            "Back ends that are not installed are greyed (the tooltip says what to install)."), FALSE, FALSE, 0);
        w->wk_row = r2;
        gpu_av_start(w);
    } else if (w->sub == BK_CACHEMEM) {
        threads_spin(w, row, burn_ncpu(), "Bandwidth tests use one pinned thread per chosen CPU thread (all = the full result). Latency always uses one.");
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per test"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.2, 60, 0.1, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_widget_set_tooltip_text(w->bm_secs, "Measuring time for each of the 16 results; the best trial is shown. 1 s gives the same results as 5 s.");
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
    } else {   /* BK_CRYPTO */
        threads_spin(w, row, burn_ncpu(), "The right-hand column uses this many threads; the left column always uses one.");
        gtk_box_pack_start(GTK_BOX(row), lbl("Seconds per measurement"), FALSE, FALSE, 0);
        w->bm_secs = spin(0.1, 60, 0.1, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->bm_secs), 1);
        gtk_box_pack_start(GTK_BOX(row), w->bm_secs, FALSE, FALSE, 0);
    }
    if (w->sub == BK_BENCH || w->sub == BK_CACHEMEM) runon_add(w, row);   /* 4.3: two-CCD AMD chips only */
    w->bm_run = sbtn("_Run");
    g_signal_connect(w->bm_run, "clicked", G_CALLBACK(on_bench_run), w);
    gtk_box_pack_start(GTK_BOX(row), w->bm_run, FALSE, FALSE, 0);
    if (w->sub == BK_WORK || w->sub == BK_GPUCOMPARE) {   /* pages with tests to tick: every one in one go */
        w->bm_runall = sbtn("Run All");
        gtk_widget_set_tooltip_text(w->bm_runall, w->sub == BK_WORK ? "Tick every test group and every compression library, then Run (asks first)"
                                                                    : "Tick every installed back end, then Run (asks first)");
        g_signal_connect(w->bm_runall, "clicked", G_CALLBACK(on_bench_runall), w);
        gtk_box_pack_start(GTK_BOX(row), w->bm_runall, FALSE, FALSE, 0);
    }
    {   /* every page that runs something can be stopped (2.5: CPU Benchmark, IPI Delay, Latency and Crypto too) */
        w->bm_stop = sbtn("S_top");
        gtk_widget_set_tooltip_text(w->bm_stop, "Stop the run at the next measurement; what was measured so far is shown and marked as stopped");
        gtk_widget_set_sensitive(w->bm_stop, FALSE);
        g_signal_connect(w->bm_stop, "clicked", G_CALLBACK(on_bench_stop), w);
        gtk_box_pack_start(GTK_BOX(row), w->bm_stop, FALSE, FALSE, 0);
    }
    w->bm_status = lbl(w->sub == BK_STORAGE ? "Not run - press Run" :
                       w->sub == BK_OSLAT ? "Not run - press Run (asks first; one or two CPUs busy for about 6 seconds)" :
                       w->sub == BK_NET ? "Not run - press Run (asks first; the internet test asks separately)" :
                       w->sub == BK_GPU ? "Not run - press Run (asks first; the GPU works at full load for about 18 seconds)" :
                       w->sub == BK_GPUCOMPARE ? "Not run - press Run (asks first; full GPU load, about 26 seconds per back end, more with large matrices)" :
                       "Not run - press Run (asks first; the CPUs will be busy while it runs)");
    /* 4.0 (fix round 5, M-7): a long status (the whole ROCm-on-RDNA4 refusal is about 1100 bytes) wraps instead of widening the window */
    gtk_label_set_line_wrap(GTK_LABEL(w->bm_status), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(w->bm_status), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(w->bm_status), 90);
    if (w->sub == BK_STORAGE) {   /* the status goes on a second line: the first one is full */
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *tb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(tb), lbl("Test"), FALSE, FALSE, 0);   /* 4.2: no mnemonic (the first row has the letters) */
        gtk_box_pack_start(GTK_BOX(tb), w->st_mode, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), tb, FALSE, FALSE, 0);
        w->st_info = lbl("");
        gtk_box_pack_start(GTK_BOX(r2), w->st_info, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), w->bm_status, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), r2, FALSE, FALSE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(row), w->bm_status, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
        if (w->wk_row) gtk_box_pack_start(GTK_BOX(vb), w->wk_row, FALSE, FALSE, 0);
    }
    if (getenv("SRS_TEST_BENCH_AUTO")) {   /* tests: "page,seconds,threads,stop-after-ms" runs that page once, tiny */
        char page[64] = "";
        if (sscanf(getenv("SRS_TEST_BENCH_AUTO"), "%63[^,]", page) == 1 && !strcmp(page, bk_result(w->sub, -1)))
            g_timeout_add(1500, bench_autorun, w);
    }
}

/* ======================================================================
 * tool windows
 * ====================================================================== */
static void open_tool(wkind k, int sub)
{
    static const btn row_tool[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("Me_nu", "!menu"), B("_Help", "help"), B(NULL, NULL) };
    static const btn row_find[] = { B("_OK", "!close"), B("_Copy", "!copy"), B("_Next", "!next"), B("Pre_v", "!prev"),
        B("_Highlight", "!hilite"), B("Co_lour", "!colour"), B("_Lookup", "!idlookup"), B("_Help", "help"), B(NULL, NULL) };
    swin *w;
    GtkWidget *vb, *row, *b;
    const char *title;
    char t[200];
    int preset = -1;
    /* 2.3.1: CPU Burnin, CPU Stress and GPU Burnin are one Stress & Burnin window; the old entries open it in
       their starting layout (burn_preset) */
    if (k == W_BENCH && sub == BK_GPUBURN) { k = W_BURN; sub = 2; }
    if (k == W_BURN) { preset = sub; sub = 0; }
    if (tool_inline_ok() && tool_open_tab(k, k == W_BURN ? 0 : sub, preset)) return;   /* the new main window: its tab */
    w = find_win(k, "", sub);
    if (w) {
        if (preset >= 0) burn_preset(w, preset);
        load_ui_update();   /* it may come back from the tray by itself (load_ui_tick) */
        gtk_window_present(GTK_WINDOW(w->win));
        return;
    }
    w = g_new0(swin, 1);
    w->kind = k;
    w->sub = sub;
    title = k == W_BURN ? "Stress & Burnin (CPU / GPU)" : k == W_BENCH ? bk_title(sub)
          : k == W_IDLOOKUP ? "Device ID Lookup" : "Find";
    snprintf(t, sizeof t, "%s - %s", g_image, title);
    make_window(w, t, 1180, k == W_BURN ? 820 : 600);
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(w->win), vb);
    if (k == W_IDLOOKUP) {
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(row), lbl("ID"), FALSE, FALSE, 0);
        w->l_id = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(w->l_id), "1002:7550");
        gtk_entry_set_width_chars(GTK_ENTRY(w->l_id), 26);
        g_signal_connect(w->l_id, "activate", G_CALLBACK(on_lookup_run), w);
        gtk_box_pack_start(GTK_BOX(row), w->l_id, FALSE, FALSE, 0);
        w->l_mode = gtk_check_button_new();
        w->l_state = MODE_TREE;
        g_signal_connect(w->l_mode, "toggled", G_CALLBACK(on_mode), w);
        gtk_box_pack_start(GTK_BOX(row), w->l_mode, FALSE, FALSE, 0);
        w->l_modelbl = lbl(mode_text(MODE_TREE));
        gtk_widget_set_size_request(w->l_modelbl, 330, -1);
        gtk_label_set_xalign(GTK_LABEL(w->l_modelbl), 0);
        gtk_box_pack_start(GTK_BOX(row), w->l_modelbl, FALSE, FALSE, 0);
        w->l_pci = gtk_radio_button_new_with_label(NULL, "PCI");
        w->l_usb = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(w->l_pci), "USB");
        g_signal_connect(w->l_pci, "toggled", G_CALLBACK(on_bus), w);
        g_signal_connect(w->l_usb, "toggled", G_CALLBACK(on_bus), w);
        gtk_box_pack_start(GTK_BOX(row), w->l_pci, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), w->l_usb, FALSE, FALSE, 0);
        b = sbtn("_Lookup");
        g_signal_connect(b, "clicked", G_CALLBACK(on_lookup_run), w);
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
    } else if (k == W_FIND) {
        char rep[1100] = "";
        GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        w->marks = g_ptr_array_new();
        gtk_box_pack_start(GTK_BOX(row), lbl("Match"), FALSE, FALSE, 0);
        w->f_pat = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(w->f_pat), "RX 9070");
        gtk_entry_set_width_chars(GTK_ENTRY(w->f_pat), 40);
        g_signal_connect(w->f_pat, "activate", G_CALLBACK(on_find_run), w);
        gtk_box_pack_start(GTK_BOX(row), w->f_pat, FALSE, FALSE, 0);
        w->f_icase = gtk_check_button_new_with_mnemonic("Ignore _case");
        w->f_fixed = gtk_check_button_new_with_mnemonic("Li_teral");
        w->f_hl = gtk_check_button_new_with_mnemonic("Highlight _Matches");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->f_hl), g_highlight);
        g_signal_connect(w->f_hl, "toggled", G_CALLBACK(on_hl_check), w);
        gtk_box_pack_start(GTK_BOX(row), w->f_icase, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), w->f_fixed, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), w->f_hl, FALSE, FALSE, 0);
        b = sbtn("_Find");
        g_signal_connect(b, "clicked", G_CALLBACK(on_find_run), w);
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("Max"), FALSE, FALSE, 0);
        w->f_max = spin(1, 100000, 1, 20);
        g_signal_connect(w->f_max, "activate", G_CALLBACK(on_find_run), w);
        gtk_box_pack_start(GTK_BOX(r2), w->f_max, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(r2), lbl("Report"), FALSE, FALSE, 0);
        w->f_report = gtk_entry_new();
        srs_latest_report(rep, sizeof rep);
        gtk_entry_set_text(GTK_ENTRY(w->f_report), rep);
        g_signal_connect(w->f_report, "activate", G_CALLBACK(on_find_run), w);
        gtk_box_pack_start(GTK_BOX(r2), w->f_report, TRUE, TRUE, 0);
        b = sbtn("_Browse...");
        g_signal_connect(b, "clicked", G_CALLBACK(on_browse), w);
        gtk_box_pack_start(GTK_BOX(r2), b, FALSE, FALSE, 0);
        b = sbtn("L_atest");
        g_signal_connect(b, "clicked", G_CALLBACK(on_latest), w);
        gtk_box_pack_start(GTK_BOX(r2), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), r2, FALSE, FALSE, 0);
    } else if (k == W_BURN) {
        build_burn(w, vb);
        terms_notice(vb);
    } else {
        build_bench(w, vb);
        terms_notice(vb);
    }
    gtk_box_pack_start(GTK_BOX(vb), make_view(w), TRUE, TRUE, 0);
    if (k == W_BURN || (k == W_BENCH && (sub == BK_IPI || sub == BK_LAT))) {
        w->plot = gtk_drawing_area_new();
        gtk_widget_set_size_request(w->plot, -1, k == W_BURN ? 160 : 200);
        g_signal_connect(w->plot, "draw", G_CALLBACK(draw_plot), w);
        gtk_box_pack_start(GTK_BOX(vb), w->plot, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vb), button_row(w, k == W_FIND ? row_find : row_tool), FALSE, FALSE, 0);
    gtk_widget_show_all(w->win);
    if (k == W_IDLOOKUP) { set_mode_box(w); render_idlookup(w); gtk_widget_grab_focus(w->l_id); }
    else if (k == W_FIND) { render_find(w); gtk_widget_grab_focus(w->f_pat); }
    else if (k == W_BURN) {
        burn_preset(w, preset);
        burn_timer(w);
        g_signal_connect(w->view, "map", G_CALLBACK(on_burn_map), w);
        w->timer = g_timeout_add(1000, burn_timer, w);
        if (getenv("SRS_TEST_BURN_AUTOSTART")) g_timeout_add(1500, burn_autostart, w);
    }
    else {
        srs_out o;
        gctx g;
        const char *name = sub == BK_STORAGE ? st_result(w) : bk_result(sub, -1);
        out_begin(w, &o, &g, NULL);
        if (sub == BK_BENCH) srs_section_render(srs_section_find("benchmark"), &o);
        else if (!bench_show_last(name, &o)) so_note(&o, "Not run yet. Press Run.");
    }
}

/* ======================================================================
 * buttons and keys
 * ====================================================================== */
/* item whose guide section belongs to this window */
static const char *guide_item(const swin *w)
{
    switch (w->kind) {
    case W_IDLOOKUP: return "id-lookup";
    case W_FIND: return "find";
    case W_BURN: return "burnin";
    case W_BENCH: return w->embedded && *w->id && srs_guide_anchor(w->id) ? w->id : bk_item(w->sub);   /* a tool tab: its own item (NUMA memory speed) */
    default: return w->id;
    }
}

static void open_guide(swin *w)
{
    char msg[4000];
    const char *id = w ? guide_item(w) : NULL;
    if (id && !srs_guide_anchor(id)) id = NULL;   /* items without a section: the guide's start */
    if (!srs_guide_open(id, getenv("SRS_GUIDE_DRY_RUN") != NULL, msg, sizeof msg) || *msg) {
        GtkWidget *d = gtk_message_dialog_new(w ? GTK_WINDOW(w->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s",
                                              *msg ? msg : "Could not open the user guide.");
        gtk_window_set_title(GTK_WINDOW(d), "SRS User Guide");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
    }
}

static void do_target(swin *w, const char *t)
{
    if (!t) return;
    if (t[0] != '!') { open_section(t); return; }
    if (!strcmp(t, "!close")) gtk_widget_destroy(w->win);
    else if (!strcmp(t, "!copy")) { if (pr_waiting(w)) w->copy_wait = 1; else copy_all(w); }   /* 3.1: a panel of Problems and errors still reading */
    else if (!strcmp(t, "!guide")) open_guide(w);
    else if (!strcmp(t, "!report")) report_problem(GTK_WINDOW(w->win));   /* 4.2 C: the About tab / panel */
    else if (!strcmp(t, "!refresh")) { if (w->kind == W_SECTION) render(w); if (w->tool) gtune_tool_refresh(w->tool); }
    else if (!strcmp(t, "!menu")) popup_menu(w->win);
    else if (!strcmp(t, "!main")) { if (g_main) gtk_window_present(GTK_WINDOW(g_main->win)); }
    else if (!strcmp(t, "!zero")) { if (sensors_zero) sensors_zero(); render(w); }
    else if (!strcmp(t, "!hide")) { g_hide_unused = !g_hide_unused; if (sensors_set_hide_unused) sensors_set_hide_unused(g_hide_unused); render(w); }
    else if (!strcmp(t, "!burn")) open_tool(W_BURN, 0);
    else if (!strcmp(t, "!stress")) open_tool(W_BURN, 1);
    else if (!strcmp(t, "!bench")) open_tool(W_BENCH, BK_BENCH);
    else if (!strcmp(t, "!idlookup")) open_tool(W_IDLOOKUP, 0);
    else if (!strcmp(t, "!next")) goto_match(w, +1);
    else if (!strcmp(t, "!prev")) goto_match(w, -1);
    else if (!strcmp(t, "!hilite")) toggle_highlight();
    else if (!strcmp(t, "!colour")) choose_colour(w);
}

static void on_btn(GtkButton *b, gpointer data) { do_target(data, g_object_get_data(G_OBJECT(b), "target")); }

static gboolean on_key(GtkWidget *wid, GdkEventKey *ev, gpointer data)
{
    swin *w = data, *f;
    int ctrl = (ev->state & GDK_CONTROL_MASK) != 0, shift = (ev->state & GDK_SHIFT_MASK) != 0;
    (void)wid;
    if (text_size_key(ev)) return TRUE;   /* 2.7: Ctrl + Plus / Minus / 0, in every window */
    if (w->kind == W_HOME) return home_key(w, ev);
    switch (ev->keyval) {
    case GDK_KEY_Escape: if (!w->is_main) gtk_widget_destroy(w->win); return TRUE;
    case GDK_KEY_F1: if (shift) open_section("help"); else open_guide(w); return TRUE;   /* Shift+F1: Help panel */
    case GDK_KEY_F5: if (w->kind == W_SECTION) render(w); return TRUE;
    case GDK_KEY_F3:
        f = w->kind == W_FIND ? w : find_win(W_FIND, "", 0);
        if (f) goto_match(f, shift ? -1 : +1);
        return TRUE;
    default: break;
    }
    if (ctrl) {
        switch (ev->keyval) {
        case GDK_KEY_f: open_tool(W_FIND, 0); return TRUE;
        case GDK_KEY_l: open_tool(W_IDLOOKUP, 0); return TRUE;
        case GDK_KEY_d: open_section("all-dev"); return TRUE;
        case GDK_KEY_h: toggle_highlight(); return TRUE;
        case GDK_KEY_m: popup_menu(w->win); return TRUE;
        case GDK_KEY_s: save_dialog(0); return TRUE;
        default: break;
        }
    }
    return FALSE;
}


/* ======================================================================
 * System tray (SIV lives in the Icon Tray). StatusNotifierItem through libayatana-appindicator,
 * loaded at run time so it stays optional; KDE/GNOME (with the AppIndicator extension)/XFCE show it.
 * ====================================================================== */
typedef void *(*ai_new_t)(const char *, const char *, int);
typedef void (*ai_status_t)(void *, int);
typedef void (*ai_menu_t)(void *, GtkMenu *);
typedef void (*ai_title_t)(void *, const char *);
typedef void (*ai_target_t)(void *, GtkWidget *);
static struct {
    void *lib, *ind;
    ai_new_t new_; ai_status_t status; ai_menu_t menu; ai_title_t title; ai_target_t target;
    GtkWidget *showitem;
    int hidden, tried;
    int category;   /* the AppIndicator category it was made with (it cannot change afterwards) */
    guint timer;
} g_tray;

static int tray_available(void)
{
    static const char *const libs[] = { "libayatana-appindicator3.so.1", "libappindicator3.so.1", NULL };
    int i;
    if (g_tray.lib) return 1;
    if (g_tray.tried) return 0;
    g_tray.tried = 1;
    for (i = 0; libs[i] && !g_tray.lib; i++) g_tray.lib = dlopen(libs[i], RTLD_NOW | RTLD_LOCAL);
    if (!g_tray.lib) return 0;
    *(void **)&g_tray.new_ = dlsym(g_tray.lib, "app_indicator_new");
    *(void **)&g_tray.status = dlsym(g_tray.lib, "app_indicator_set_status");
    *(void **)&g_tray.menu = dlsym(g_tray.lib, "app_indicator_set_menu");
    *(void **)&g_tray.title = dlsym(g_tray.lib, "app_indicator_set_title");
    *(void **)&g_tray.target = dlsym(g_tray.lib, "app_indicator_set_secondary_activate_target");
    if (!g_tray.new_ || !g_tray.status || !g_tray.menu) { dlclose(g_tray.lib); g_tray.lib = NULL; return 0; }
    return 1;
}

/* a way back from hidden: the SRS tray icon, or one of the Task Manager's meter icons (perf_tray.c) */
static int tray_active(void) { return (g_tray.ind && g_opt_tray) || perf_tray_active(); }

/* keep_bigtop (2.6.0): closing or minimising the main window to the tray leaves The Big Top open, like a
   task manager; the tray's Hide to Tray and Start hidden still hide everything */
static void srs_hide_all_but(int keep_bigtop)
{
    guint i;
    if (!tray_active()) return;   /* never hide without a way back */
    for (i = 0; i < g_wins->len; i++) gtk_widget_hide(((swin *)g_ptr_array_index(g_wins, i))->win);
    if (gpu_top_window_get() && !keep_bigtop) gtk_widget_hide(gpu_top_window_get());   /* GPU Top's threads stop while it is hidden */
    g_tray.hidden = 1;
    if (g_tray.showitem) gtk_menu_item_set_label(GTK_MENU_ITEM(g_tray.showitem), "Show SRS");
}
static void srs_hide_all(void) { srs_hide_all_but(0); }

/* the main window is on screen: the tray's entry offers to hide it. Also when a page chosen in the tray's menu brought it up */
static void tray_shown(void)
{
    g_tray.hidden = 0;
    if (g_tray.showitem) gtk_menu_item_set_label(GTK_MENU_ITEM(g_tray.showitem), "Hide to Tray");
}

static void srs_show_all(void)
{
    guint i;
    load_ui_update();   /* not kept up to date while everything was hidden (load_ui_tick) */
    for (i = 0; i < g_wins->len; i++) gtk_widget_show(((swin *)g_ptr_array_index(g_wins, i))->win);
    if (gpu_top_window_get()) gtk_widget_show(gpu_top_window_get());
    if (g_main) gtk_window_present(GTK_WINDOW(g_main->win));
    tray_shown();
}

static void on_tray_toggle(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; if (g_tray.hidden) srs_show_all(); else srs_hide_all(); }
static void on_tray_open(GtkMenuItem *mi, gpointer d)
{
    const char *t = d;
    (void)mi;
    if (!strcmp(t, "burnin")) open_tool(W_BURN, 0);
    else if (!strcmp(t, "stress")) open_tool(W_BURN, 1);
    else if (!strcmp(t, "stressburn")) open_tool(W_BURN, 3);
    else if (!strcmp(t, "bench")) open_tool(W_BENCH, BK_BENCH);
    else if (!strcmp(t, "find")) open_tool(W_FIND, 0);
    else if (!strcmp(t, "explain")) open_explain();   /* 3.1 */
    else if (!strcmp(t, "gputune")) open_item("gpu-tuning");
    else open_item(t);
}
static void on_tray_exit(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; if (g_main && srs_quit_ok()) gtk_widget_destroy(g_main->win); }
/* 2.6.0: The Big Top straight from the tray, like a task manager: its own window, the main one stays hidden */
static void on_tray_bigtop(GtkMenuItem *mi, gpointer d)
{
    (void)mi; (void)d;
    gpu_top_window_open_page(g_main ? GTK_WINDOW(g_main->win) : NULL, GPU_TOP_PAGE_PERFORMANCE);
}

/* the tray icon's menu (showitem: its Show / Hide entry) */
static GtkWidget *tray_menu_new(GtkWidget **showitem)
{
    static const struct { const char *label, *target; } quick[] = {
        { "Sensors", "sensors" }, { "Processors", "processors" }, { "Stress & Burnin (CPU / GPU)...", "stressburn" },
        { "Benchmark...", "bench" }, { "Find...", "find" }, { "Explain an Error...", "explain" }, { NULL, NULL } };
    GtkWidget *m = gtk_menu_new(), *it, *sub;
    int i;
    *showitem = gtk_menu_item_new_with_label(g_tray.hidden ? "Show SRS" : "Hide to Tray");
    g_signal_connect(*showitem, "activate", G_CALLBACK(on_tray_toggle), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), *showitem);
    it = gtk_menu_item_new_with_label("The Big Top (Task Manager)");   /* the same words as the meter icons' menu */
    g_signal_connect(it, "activate", G_CALLBACK(on_tray_bigtop), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    for (i = 0; quick[i].label; i++) {
        it = gtk_menu_item_new_with_label(quick[i].label);
        g_signal_connect(it, "activate", G_CALLBACK(on_tray_open), (gpointer)quick[i].target);
        gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    sub = gtk_menu_new();
    build_menu(sub);
    it = gtk_menu_item_new_with_label("SRS Menu");
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), sub);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    it = gtk_menu_item_new_with_label("Quit SRS");   /* the same words as the meter icons' menu (perf_tray.c) */
    g_signal_connect(it, "activate", G_CALLBACK(on_tray_exit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    gtk_widget_show_all(m);
    return m;
}

static void tray_build_menu(void)
{
    GtkWidget *m = tray_menu_new(&g_tray.showitem);
    g_tray.menu(g_tray.ind, GTK_MENU(m));
    if (g_tray.target) g_tray.target(g_tray.ind, g_tray.showitem);   /* middle click = show / hide */
}

static gboolean tray_tick(gpointer d)
{
    burn_sample s;
    char t[200];
    (void)d;
    if (!g_tray.ind || !g_tray.title) return G_SOURCE_CONTINUE;
    burn_sample_now(&s);
    snprintf(t, sizeof t, "%s  -  CPU %.0f°C %.0f%%  -  GPU %.0f°C %.0f%%", perf_tray_title_prefix(), s.cpu_temp, s.cpu_load, s.gpu_temp, s.gpu_load);
    g_tray.title(g_tray.ind, t);
    return G_SOURCE_CONTINUE;
}

/* Task Manager's Tray Position (perf_tray): First = APP_INDICATOR_CATEGORY_OTHER (4) and " SRS" titles, so the SRS
   icon sorts with the meter icons at the front (Plasma sorts by category, then title); Normal = HARDWARE (3) */
static int tray_category(void) { return perf_prefs_get()->tray_first ? 4 : 3; }

static void tray_apply(void)
{
    if (g_opt_tray && tray_available()) {
        if (g_tray.ind && g_tray.category != tray_category()) {   /* the category is fixed at creation: make it anew */
            g_tray.status(g_tray.ind, 0 /* PASSIVE */);
            g_object_unref(g_tray.ind);
            g_tray.ind = NULL;
            g_tray.showitem = NULL;
        }
        if (!g_tray.ind) {
            g_tray.category = tray_category();
            g_tray.ind = g_tray.new_("srs-sysinfo", "srs", g_tray.category);
            if (!g_tray.ind) return;
            if (!g_tray.timer) g_tray.timer = g_timeout_add_seconds(2, tray_tick, NULL);
            if (getenv("SRS_TEST_TRAY_LOG")) fprintf(stderr, "SRS-TEST: tray main icon category=%d\n", g_tray.category);
        }
        tray_build_menu();
        g_tray.status(g_tray.ind, 1 /* ACTIVE */);
        tray_tick(NULL);
    } else if (g_tray.ind) {
        g_tray.status(g_tray.ind, 0 /* PASSIVE: hidden */);
        if (g_tray.hidden) srs_show_all();
    }
}

/* a program path as ONE argument of a Desktop Entry Exec line: in double quotes, " ` $ \ escaped with a backslash (the Exec
   quoting), then every backslash doubled (the key file's string escapes come first when it is read: GLib refuses the whole
   Exec value with a single "\$"), and % as %% (field codes). NULL for a control character (a line break would end the line).
   Shared by the tray entry (autostart_set) and the Boot Check entry (bootcheck_login_set), through desktop_exec_word */
static char *desktop_exec_arg(const char *in)
{
    GString *s = g_string_new("\"");
    for (; *in; in++) {
        if ((unsigned char)*in < 0x20 || *in == 0x7f) { g_string_free(s, TRUE); return NULL; }
        if (*in == '\\') g_string_append(s, "\\\\\\\\");
        else if (*in == '"' || *in == '`' || *in == '$') { g_string_append(s, "\\\\"); g_string_append_c(s, *in); }
        else if (*in == '%') g_string_append(s, "%%");
        else g_string_append_c(s, *in);
    }
    g_string_append_c(s, '"');
    return g_string_free(s, FALSE);
}

/* a program path as the first word of a Desktop Entry Exec line: as it is when it needs no quoting (/usr/bin/srs-gui),
   else quoted (desktop_exec_arg). NULL for a control character */
static char *desktop_exec_word(const char *path)
{
    if (path[strspn(path, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/._+-")]) return desktop_exec_arg(path);
    return g_strdup(path);
}

/* a path as a plain string value of a key file (TryExec): every backslash doubled */
static char *desktop_plain_value(const char *path)
{
    GString *t = g_string_new(NULL);
    for (; *path; path++) { if (*path == '\\') g_string_append(t, "\\\\"); else g_string_append_c(t, *path); }
    return g_string_free(t, FALSE);
}

/* Start with the desktop: ~/.config/autostart/srs-gui.desktop launching straight into the tray */
static char *autostart_path(void) { return g_build_filename(g_get_user_config_dir(), "autostart", "srs-gui.desktop", NULL); }
static int autostart_on(void) { char *p = autostart_path(); int on = g_file_test(p, G_FILE_TEST_EXISTS); g_free(p); return on; }
/* on: the entry written, off: removed. 1 = done; 0 = not, and why (may be NULL) holds one plain sentence (4.3 final review
   M2, M3): the caller puts the check mark back to what is on disk and shows the sentence (autostart_failed) */
static int autostart_set(int on, char *why, size_t wn)
{
    char *p = autostart_path();
    int ok = 1;
    if (why && wn) why[0] = 0;
    if (on) {
        char exe[4200], *dir, *txt, *ex;
        const char *ai = g_getenv("APPIMAGE");
        GError *e = NULL;
        /* Exec quoting as the Boot Check entry's: the AppImage file, not its mount folder, which changes every start; else
           this program's own file (srs_exe_beside: when it was replaced while SRS runs - an upgrade - the new file at the
           same path, never a path ending in " (deleted)") */
        if (ai && *ai) ex = desktop_exec_arg(ai);
        else if (srs_exe_beside(NULL, exe, sizeof exe)) ex = desktop_exec_word(exe);
        else {
            if (why && wn) snprintf(why, wn, "SRS's own program file is no longer where it was started from (it was removed or moved while SRS "
                                             "runs), so no start-up entry was written. Close SRS, start it again and tick the option once more.");
            g_free(p);
            return 0;
        }
        if (!ex) {   /* a control character in the path: no entry that could start it */
            if (why && wn) snprintf(why, wn, "The path of SRS's program contains a character that an autostart entry cannot hold, so no start-up entry was written.");
            g_free(p);
            return 0;
        }
        dir = g_path_get_dirname(p);
        g_mkdir_with_parents(dir, 0755);
        txt = g_strdup_printf("[Desktop Entry]\nType=Application\nName=SRS System Information (tray)\n"
                              "Comment=Start SRS hidden in the system tray\nExec=%s --gui-tray\nIcon=srs\nTerminal=false\n"
                              "X-GNOME-Autostart-enabled=true\nX-KDE-autostart-after=panel\n", ex);
        if (!g_file_set_contents(p, txt, -1, &e)) {
            ok = 0;
            if (why && wn) snprintf(why, wn, "The start-up entry could not be written, so SRS will not start with the desktop (%s).", e ? e->message : "no reason given");
        }
        g_clear_error(&e);
        g_free(txt);
        g_free(ex);
        g_free(dir);
    } else if (g_unlink(p) && errno != ENOENT) {
        ok = 0;
        if (why && wn) snprintf(why, wn, "The start-up entry could not be removed, so SRS still starts with the desktop (%s).", g_strerror(errno));
    }
    g_free(p);
    return ok;
}

/* the sentence of an autostart_set that did not work, where the window says such things: a warning box (tests: a line) */
static void autostart_failed(const char *why)
{
    const char *ts = getenv("SRS_TESTING");
    if (ts && !strcmp(ts, "1")) { fprintf(stderr, "SRS-TEST: Start with the desktop: %s\n", why); return; }
    {
        GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", "Start with the desktop");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
    }
}

/* what the Task Manager's tray meters (perf_tray.c) may do with SRS */
static void pt_open_performance(void) { gpu_top_window_open_page(g_main ? GTK_WINDOW(g_main->win) : NULL, GPU_TOP_PAGE_PERFORMANCE); }
static void pt_quit(void) { on_tray_exit(NULL, NULL); }
static int pt_hidden(void) { return g_tray.hidden; }
static int pt_get_close(void) { return g_opt_close_tray; }
static void tray_apply(void);
static void settings_save(void);
static void pt_set_close(int on) { g_opt_close_tray = on; settings_save(); tray_apply(); }
static void pt_set_autostart(int on)
{
    char why[700];
    if (!autostart_set(on, why, sizeof why)) autostart_failed(why);   /* (perf_tray.c's dialog then reads the state back: get_autostart) */
    settings_save();
    tray_apply();
}

static void on_tray_prefs(void *user) { (void)user; if (g_tray.ind) tray_apply(); }   /* Tray Position changed: the SRS icon follows */

static void perf_tray_start(void)
{
    perf_tray_hooks h;
    memset(&h, 0, sizeof h);
    h.show_main = srs_show_all;
    h.open_performance = pt_open_performance;
    h.quit = pt_quit;
    h.windows_hidden = pt_hidden;
    h.get_close_to_tray = pt_get_close;
    h.set_close_to_tray = pt_set_close;
    h.get_autostart = autostart_on;
    h.set_autostart = pt_set_autostart;
    h.open_guide = gpu_top_open_guide;   /* the settings dialog's Guide button */
    perf_tray_set_hooks(&h);
    perf_prefs_listen(on_tray_prefs, NULL);
    perf_tray_init();
    perf_tray_shortcut_restore();
}

enum { OPT_TRAY, OPT_CLOSE, OPT_MIN, OPT_START, OPT_AUTOSTART, OPT_BOOTROOT, OPT_REDACT, OPT_CLASSIC, OPT_SORT, OPT_PMIC, OPT_EC, OPT_EXPERT, OPT_BOOTCHECK };
/* "Refresh root data at boot": the packaged srs-root@<user>.service runs srs-root as root
 * once per boot, so the root-only panels are filled without a password prompt. */
static char *bootroot_unit(void) { return g_strdup_printf("srs-root@%s.service", g_get_user_name()); }

static int bootroot_on(void)
{
    char *unit = bootroot_unit(), *out = NULL;
    char *argv[] = { "systemctl", "is-enabled", unit, NULL };
    int on = 0;
    const char *tb = getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") ? getenv("SRS_TEST_BOOTCHECK_BOOTROOT") : NULL;
    if (tb && *tb) { g_free(unit); return atoi(tb) != 0; }   /* 4.3 tests only: the boot unit's state stands in (the page reads the same switch) */
    if (g_getenv("SRS_TEST_PRIVATE_BUS")) { g_free(unit); return 0; }   /* (3.0 phase 11 triple check: a test never asks the real systemd) */
    if (srs_spawn_bounded(argv, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, 10000, &out, NULL, NULL, NULL))
        on = out && !strncmp(out, "enabled", 7);
    g_free(out);
    g_free(unit);
    return on;
}

static int bootroot_available(void)
{
    const char *tu = getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") ? getenv("SRS_TEST_BOOTCHECK_UNIT") : NULL;
    if (tu && *tu) return atoi(tu) != 0;   /* 4.3 tests only: is the boot unit's file installed (never this PC's /usr/lib/systemd) */
    return g_file_test("/usr/lib/systemd/system/srs-root@.service", G_FILE_TEST_EXISTS) ||
           g_file_test("/etc/systemd/system/srs-root@.service", G_FILE_TEST_EXISTS);
}

/* One pkexec prompt; enabling also collects now (--no-block: don't wait for it). The main loop keeps turning while the
   password prompt waits (the GPU tuning session's heartbeat); a second click meanwhile is refused (0: the tick goes back) */
static int bootroot_set(int on)
{
    static int running;
    char *unit, *en[7], *dis[5];
    int status = -1;
    gboolean ok;
    if (running) return 0;
    running = 1;
    unit = bootroot_unit();
    en[0] = "pkexec"; en[1] = "systemctl"; en[2] = "enable"; en[3] = "--now"; en[4] = "--no-block"; en[5] = unit; en[6] = NULL;
    dis[0] = "pkexec"; dis[1] = "systemctl"; dis[2] = "disable"; dis[3] = unit; dis[4] = NULL;
    ok = srs_spawn_pumped(on ? en : dis, G_SPAWN_SEARCH_PATH, NULL, NULL, &status, NULL);
    g_free(unit);
    running = 0;
    return ok && g_spawn_check_wait_status(status, NULL);
}

/* 4.3: Options > Check each boot and tell me what changed. On: ~/.config/autostart/srs-boot-check.desktop (hidden from the
   menus, NoDisplay) runs Boot Check's login step, `/path/of/sysreport-search boot-check --notify` (the one beside this
   program), 20 s after login; in the AppImage `"$APPIMAGE" sysreport-search boot-check --notify` (its AppRun hands a first
   argument "sysreport-search" to the command line). Off: the file is removed. The switch shows whether the file is there;
   SRSDEF.ini "Boot Check At Login" keeps the last choice. Never written inside a Flatpak / Snap sandbox (greyed there:
   the login step needs srs-root's data). */
#define BCL_LABEL "Check each boot and tell me what changed"
#define BCL_NO_ROOT " (needs a session with root data)"
#define BCL_TIP "At each login, compare this start-up with your good settings and show one notification when something changed or the " \
                "last start-up did not end normally (Boot Check). Writes ~/.config/autostart/srs-boot-check.desktop; untick to remove it."
static char *bootcheck_login_path(void) { return g_build_filename(g_get_user_config_dir(), "autostart", "srs-boot-check.desktop", NULL); }
static int bootcheck_login_on(void) { char *p = bootcheck_login_path(); int on = g_file_test(p, G_FILE_TEST_EXISTS); g_free(p); return on; }

/* the program the entry starts: the AppImage file (not its mount folder, which changes every start); else the
   sysreport-search beside this program's own file, by its absolute path (srs_exe_beside; 4.3 final review X4: an install
   outside the session's PATH still runs, and never another version's that is on PATH); else, when no such file is there,
   the command by name. Returns the path or name as it is (g_free); *appimage: it is the AppImage */
static char *bootcheck_login_target(int *appimage)
{
    const char *ai = g_getenv("APPIMAGE");
    char b[4200];
    *appimage = ai && *ai;
    if (*appimage) return g_strdup(ai);
    return g_strdup(srs_exe_beside("sysreport-search", b, sizeof b) ? b : "sysreport-search");
}

/* on: the file written (atomically) or off: removed. 1 = done, 0 = not (inside a sandbox, a program path that cannot be
   written into the file, or the write failed) */
static int bootcheck_login_set(int on)
{
    char *p = bootcheck_login_path(), *dir, *txt, *ex, *te, *target, *q;
    int ok, ai;
    if (!on) {
        ok = g_unlink(p) == 0 || errno == ENOENT;
        g_free(p);
        return ok;
    }
    if (srs_runenv_no_root()) { g_free(p); return 0; }
    target = bootcheck_login_target(&ai);
    q = ai ? desktop_exec_arg(target) : desktop_exec_word(target);
    if (!q) { g_free(target); g_free(p); return 0; }
    ex = ai ? g_strconcat(q, " sysreport-search", NULL) : g_strdup(q);
    g_free(q);
    te = desktop_plain_value(target);   /* TryExec: a plain string, the path unquoted (Desktop Entry spec) */
    g_free(target);
    dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0755);
    txt = g_strdup_printf("[Desktop Entry]\nType=Application\nName=SRS Boot Check\n"
                          "Comment=Boot Check at login: one notification when something changed since your good settings\n"
                          "Exec=%s boot-check --notify\nTryExec=%s\nIcon=srs\nTerminal=false\nNoDisplay=true\n"
                          "X-GNOME-Autostart-enabled=true\nX-GNOME-Autostart-Delay=20\n", ex, te);
    ok = g_file_set_contents(p, txt, -1, NULL);   /* (a temporary file renamed over it) */
    g_free(txt); g_free(dir); g_free(ex); g_free(te); g_free(p);
    return ok;
}

/* 4.3 final review X10: an AppImage that was updated or renamed has another path than the one the entry carries (its file
   name holds the version), so login would run the old file or nothing. At each start of the window from an AppImage: the
   entry is there and its TryExec is not this AppImage -> written again. Only from an AppImage: a package's entry is never
   pointed at a build that was merely started once */
static void bootcheck_login_refresh(void)
{
    const char *ai = g_getenv("APPIMAGE"), *t = getenv("SRS_TESTING");
    char *p, *te;
    GKeyFile *kf;
    if (!ai || !*ai || srs_runenv_no_root() || !bootcheck_login_on()) return;
    if (t && !strcmp(t, "1") && !getenv("SRS_TEST_BOOTCHECK_BOOTROOT")) return;   /* a test writes nothing without the stand-in (as the default) */
    p = bootcheck_login_path();
    kf = g_key_file_new();
    te = g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL) ? g_key_file_get_string(kf, "Desktop Entry", "TryExec", NULL) : NULL;
    if (!te || strcmp(te, ai)) bootcheck_login_set(1);
    g_free(te);
    g_key_file_free(kf);
    g_free(p);
}

/* only Boot Check's own keys are written: settings_save would also store choices nobody made yet (on a first start the
   theme the window picked for itself, e.g. Light for --gui-classic, after which the new window would no longer follow the
   desktop) */
static void bootcheck_keys_write(void)
{
    GKeyFile *kf = g_key_file_new();
    char *dir = g_path_get_dirname(g_ini);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    g_key_file_load_from_file(kf, g_ini, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_integer(kf, "SRSDEF", "Boot Check At Login", g_opt_bootcheck >= 0 ? g_opt_bootcheck : -1);
    if (g_opt_bc_hint >= 0) g_key_file_set_integer(kf, "SRSDEF", "Boot Check Login Hint", g_opt_bc_hint);
    g_key_file_save_to_file(kf, g_ini, NULL);
    g_key_file_free(kf);
}

/* the default, while nothing is decided (g_opt_bootcheck -1). Run at each start of the window and after the boot unit is
   turned on in Options. Never in a sandbox.
   - The entry is there already: on, stored.
   - An install from before 4.3 (an SRSDEF.ini without the key; 4.3 final review A4 / P19: the default is for new installs
     only): off, stored as 0 so it stays decided, and the Boot Check page says so once with a button (g_opt_bc_hint).
   - A new install (g_bc_fresh): on where the boot unit (Refresh root data at boot) is enabled, stored. With the boot unit
     still off nothing is decided - it is remembered as -1, so turning the boot unit on later still brings the default -
     and a hand-removed entry is never written back (the key is 1 by then) */
static void bootcheck_login_default(void)
{
    const char *t = getenv("SRS_TESTING");
    if (g_opt_bootcheck >= 0 || srs_runenv_no_root()) return;
    if (t && !strcmp(t, "1") && !getenv("SRS_TEST_BOOTCHECK_BOOTROOT")) return;   /* a test decides nothing without the stand-in */
    if (bootcheck_login_on()) g_opt_bootcheck = 1;
    else if (!g_bc_fresh) { g_opt_bootcheck = 0; g_opt_bc_hint = 1; }
    else if (bootroot_on() && bootcheck_login_set(1)) g_opt_bootcheck = 1;
    if (g_opt_bootcheck >= 0 || g_bc_fresh == 1) bootcheck_keys_write();   /* (decided now, or the -1 not in the file yet) */
    if (g_opt_bootcheck < 0) g_bc_fresh = 2;
}

/* the Boot Check page's one-time line "Check at login is off." (bootcheck_gui.h: bootcheck_login_hint). what 0: is it to be
   shown (an install from before 4.3 that the default left off, not answered yet, the entry not there)? 1: its button "Turn
   it on" - the entry written as the Options switch does, 1 = done (the line is gone for good), 0 = it could not be
   written (the line stays); 2: its close button - gone for good */
static void tray_apply(void);
static void settings_save(void);
static int bootcheck_hint(int what)
{
    if (srs_runenv_no_root()) return 0;
    if (what == 0) return g_opt_bc_hint == 1 && !bootcheck_login_on();
    if (g_opt_bc_hint != 1) return 0;
    if (what == 1) {
        if (!bootcheck_login_set(1)) return 0;
        g_opt_bootcheck = 1;
    }
    g_opt_bc_hint = 0;
    settings_save();
    if (what == 1) tray_apply();   /* (the tray's menu shows the Options too) */
    return 1;
}

static void on_option(GtkCheckMenuItem *mi, gpointer d)
{
    int on = gtk_check_menu_item_get_active(mi);
    if (GPOINTER_TO_INT(d) == OPT_EXPERT) {   /* 3.0: the expert GPU pages - asked before they go on (the agreement again, I ACCEPT) */
        GtkCheckMenuItem *alive = mi;
        int now;
        g_object_add_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
        if (on) now = gtune_expert_enable(g_main ? GTK_WINDOW(g_main->win) : NULL);
        else { gtune_expert_disable(); now = gtune_expert_on(); }
        if (!alive) return;
        g_object_remove_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
        if (now != on) {
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, now);
            g_signal_handlers_unblock_by_func(mi, on_option, d);
        }
        return;
    }
    if (GPOINTER_TO_INT(d) == OPT_BOOTROOT) {
        GtkCheckMenuItem *alive = mi;   /* the main loop turns during the password prompt: the menu may be gone afterwards */
        int set;
        g_object_add_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
        set = bootroot_set(on);
        if (!alive) return;
        g_object_remove_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
        if (!set) {
            /* cancelled or failed: put the tick back without re-running this */
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, bootroot_on());
            g_signal_handlers_unblock_by_func(mi, on_option, d);
        } else if (on) {
            bootcheck_login_default();   /* 4.3: never decided yet: the login check comes on with the boot unit */
            tray_apply();   /* (the tray's menu shows the Options too) */
        }
        return;
    }
    if (GPOINTER_TO_INT(d) == OPT_BOOTCHECK) {   /* 4.3: the login autostart entry; the key saved on every change */
        int now;
        if (!bootcheck_login_set(on)) {
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, bootcheck_login_on());   /* not done (a sandbox, a write that failed): what is there */
            g_signal_handlers_unblock_by_func(mi, on_option, d);
        }
        now = bootcheck_login_on();
        if (!srs_runenv_no_root()) {
            g_opt_bootcheck = now;
            if (now && g_opt_bc_hint == 1) g_opt_bc_hint = 0;   /* ticked here: the Boot Check page's line is answered */
            settings_save();
        }
        tray_apply();   /* rebuilds the tray menu so its tick stays in step */
        return;
    }
    if (GPOINTER_TO_INT(d) == OPT_EC) {   /* 2.4: asked before it goes on */
        int ok = !on;
        if (on) {
            const char *t = getenv("SRS_TEST_EC_ANSWER");
            if (t && *t) ok = !strcmp(t, "yes");
            else {
                GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                                      "Read the embedded controller?");
                gtk_window_set_title(GTK_WINDOW(m), "Embedded Controller");
                gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m),
                    "The embedded controller (EC) is the board's small helper chip for fans, power buttons, the battery and some sensors. "
                    "Run as root can copy its 256 registers: it loads the kernel's ec_sys module in read-only mode, reads them once "
                    "and unloads the module again.\n\nOn a few machines (mostly laptops) reading certain EC registers clears a pending "
                    "event, such as a battery or key notification, which may then be missed once. That is why this is off by default."
                    "\n\nRead the embedded controller from the next Run as root on?");
                gtk_dialog_add_buttons(GTK_DIALOG(m), "_No", GTK_RESPONSE_NO, "_Yes, read it", GTK_RESPONSE_YES, NULL);
                gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_NO);
                ok = gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_YES;
                gtk_widget_destroy(m);
            }
        }
        if (on && !ok) {
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, FALSE);
            g_signal_handlers_unblock_by_func(mi, on_option, d);
            return;
        }
        g_opt_ec = on;
        settings_save();
        return;
    }
    if (GPOINTER_TO_INT(d) == OPT_PMIC) {   /* 2.4: asked before it goes on; the next Run as root reads them */
        int ok = !on;
        if (on) {
            const char *t = getenv("SRS_TEST_PMIC_ANSWER");
            if (t && *t) ok = !strcmp(t, "yes");
            else {
                GtkWidget *m = gtk_message_dialog_new(g_main ? GTK_WINDOW(g_main->win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                                      "Read the DIMM voltage chips (PMIC)?");
                gtk_window_set_title(GTK_WINDOW(m), "DIMM Voltages");
                gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m),
                    "Each DDR5 module has a small power chip (PMIC). Run as root can read the voltages it is set to (VDD, VDDQ, VPP) "
                    "over the memory's SMBus, the bus the module's SPD sits on. SRS only reads its registers, never writes them, and "
                    "goes through the kernel's SMBus driver.\n\n"
                    "On some boards the BIOS or the board's controller uses the same bus at the same time without telling Linux; a "
                    "collision there can, rarely, upset a sensor or the board's lighting until the next boot. That is why this is off "
                    "by default.\n\nRead the DIMM voltage chips from the next Run as root on?");
                gtk_dialog_add_buttons(GTK_DIALOG(m), "_No", GTK_RESPONSE_NO, "_Yes, read them", GTK_RESPONSE_YES, NULL);
                gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_NO);
                ok = gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_YES;
                gtk_widget_destroy(m);
            }
        }
        if (on && !ok) {
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, FALSE);
            g_signal_handlers_unblock_by_func(mi, on_option, d);
            return;
        }
        g_opt_pmic = on;
        settings_save();
        return;
    }
    switch (GPOINTER_TO_INT(d)) {
    case OPT_TRAY: g_opt_tray = on; break;
    case OPT_CLOSE: g_opt_close_tray = on; break;
    case OPT_MIN: g_opt_min_tray = on; break;
    case OPT_START: g_opt_start_tray = on; break;
    case OPT_AUTOSTART: {
        char why[700];
        if (!autostart_set(on, why, sizeof why)) {   /* 4.3 final review M2, M3: not done - the tick shows what is on disk, and why is said */
            GtkCheckMenuItem *alive = mi;
            g_signal_handlers_block_by_func(mi, on_option, d);
            gtk_check_menu_item_set_active(mi, autostart_on());
            g_signal_handlers_unblock_by_func(mi, on_option, d);
            g_object_add_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
            autostart_failed(why);   /* (a box with its own main loop: the menu may be gone afterwards) */
            if (alive) g_object_remove_weak_pointer(G_OBJECT(mi), (gpointer *)&alive);
        }
        break;
    }
    case OPT_REDACT: g_opt_redact = on; settings_save(); return;
    case OPT_CLASSIC: g_opt_classic = on; settings_save(); return;
    case OPT_SORT: {
        guint i;
        g_opt_sort = on;
        settings_save();
        for (i = 0; i < g_wins->len; i++) {
            swin *x = g_ptr_array_index(g_wins, i);
            if (x->embedded && x->rendered) render(x);
        }
        return;
    }
    }
    settings_save();
    tray_apply();   /* also rebuilds the tray menu so its check marks stay in sync */
}

static void on_theme(GtkCheckMenuItem *mi, gpointer d)
{
    int t = GPOINTER_TO_INT(d);
    if (!gtk_check_menu_item_get_active(mi) || t == g_theme) return;
    g_theme = t;
    settings_save();
    theme_apply();
    tray_apply();   /* rebuild the tray menu so its radio marks follow */
}

/* MNEMONIC-MENU: update-interval */
static const struct { const char *label; int ms; } g_intervals[] = {
    { "_Default (each panel's own rate)", 0 }, { "0.5 seconds", 500 }, { "_1 second", 1000 }, { "_2 seconds", 2000 },
    { "_3 seconds", 3000 }, { "_5 seconds", 5000 }, { "1_0 seconds", 10000 }, { "_Paused (refresh by hand)", -1 }, { NULL, 0 } };
/* MNEMONIC-END */

static void on_interval(GtkCheckMenuItem *mi, gpointer d)
{
    int ms = GPOINTER_TO_INT(d);
    guint i;
    if (!gtk_check_menu_item_get_active(mi) || ms == g_update_ms) return;
    g_update_ms = ms;
    settings_save();
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (x->kind == W_SECTION) live_start(x);
    }
}

/* ======================================================================
 * the optional NVIDIA CUDA toolkit (cuda_toolkit.c): the question before the first CUDA run, the Options entry
 * and the install. Nothing is installed without two looks at the exact command (three with ZLUDA), never while a
 * benchmark or burn-in runs, and never as root without the user's click (the password prompt is the system's).
 * ====================================================================== */
static int g_ctk_not_now;   /* "Not now" this session */

static GtkWidget *ctk_label(const char *text, int warn)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_width_chars(GTK_LABEL(l), 64);   /* a reading width, or GTK sizes the dialog for a one-word-wide label */
    gtk_label_set_max_width_chars(GTK_LABEL(l), 78);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_widget_set_can_focus(l, FALSE);
    if (warn) gtk_style_context_add_class(gtk_widget_get_style_context(l), "srs-bad");
    return l;
}

static void ctk_msg(GtkWindow *parent, GtkMessageType t, const char *title, const char *body)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, t, GTK_BUTTONS_OK, "%s", title);
    gtk_window_set_title(GTK_WINDOW(d), "NVIDIA CUDA toolkit");
    if (body) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", body);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

/* the status file the terminal writes when the package manager has finished */
typedef struct { GtkWidget *dlg; char file[1100]; int status, have; GPid pid; } ctk_wait;
static gboolean ctk_poll(gpointer data)
{
    ctk_wait *w = data;
    FILE *f;
    if (w->have) return G_SOURCE_REMOVE;
    if ((f = fopen(w->file, "r"))) {
        int v;
        if (fscanf(f, "%d", &v) == 1) { w->status = v; w->have = 1; }
        fclose(f);
        if (w->have) { gtk_dialog_response(GTK_DIALOG(w->dlg), GTK_RESPONSE_OK); return G_SOURCE_REMOVE; }
    }
    return G_SOURCE_CONTINUE;
}
static void ctk_child_done(GPid pid, gint st, gpointer data)
{
    ctk_wait *w = data;
    g_spawn_close_pid(pid);
    if (w->have) return;
    w->status = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    w->have = 1;
    if (w->dlg) gtk_dialog_response(GTK_DIALOG(w->dlg), GTK_RESPONSE_OK);
}

/* status files of installs SRS stopped waiting for (the terminal writes them later): removed at the next install and at exit */
static void ctk_sweep_status(void)
{
    char *dir = g_build_filename(g_get_user_cache_dir(), "srs", NULL);
    GDir *d = g_dir_open(dir, 0, NULL);
    const char *e;
    if (d) {
        while ((e = g_dir_read_name(d)))
            if (g_str_has_prefix(e, "cuda-install-") && g_str_has_suffix(e, ".status")) {
                char *f = g_build_filename(dir, e, NULL);
                unlink(f);
                g_free(f);
            }
        g_dir_close(d);
    }
    g_free(dir);
}

/* run the plan: in a terminal window (the user sees and answers the package manager), else pkexec. Returns the exit status,
   -1 = could not start, -2 = the user stopped waiting. pkexec, sudo and the package manager run by their full path in a
   system folder (cuda_toolkit.c), never by a name looked up in PATH */
static int ctk_run(GtkWindow *parent, const ctk_plan *pl, const char *term)
{
    static ctk_wait w;   /* the child watch may outlive this call if the user stops waiting */
    static int busy;     /* ... so a second install waits until the first pkexec has ended */
    char script[1800], *dir;
    const char *argv[16];
    GError *err = NULL;
    guint timer = 0;
    int resp;
    static int swept;
    if (busy && !w.have) return -3;   /* an earlier pkexec install has not ended yet */
    if (!pl->exe[0] || (term ? !ctk_root_path() : !ctk_pkexec_path())) return -1;   /* (ctk_precheck said so already) */
    busy = term == NULL;              /* only pkexec has a child watch that can outlive this call */
    ctk_sweep_status();
    if (!swept) { swept = 1; atexit(ctk_sweep_status); }
    memset(&w, 0, sizeof w);
    dir = g_build_filename(g_get_user_cache_dir(), "srs", NULL);
    g_mkdir_with_parents(dir, 0700);
    snprintf(w.file, sizeof w.file, "%s/cuda-install-%ld-%ld.status", dir, (long)getpid(), (long)time(NULL));
    g_free(dir);
    unlink(w.file);
    if (term) {
        ctk_terminal_script(pl, w.file, script, sizeof script);
        if (!ctk_terminal_argv(term, script, argv, 16)) return -1;
        if (!g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err)) { g_clear_error(&err); return -1; }
    } else {
        int n = 0, k;
        argv[n++] = ctk_pkexec_path();   /* full paths: pkexec would look a plain name up in the user's PATH */
        argv[n++] = pl->exe;
        for (k = 1; k < pl->argc && n < 14; k++) argv[n++] = pl->argv[k];
        if (pl->noninteractive[0]) argv[n++] = pl->noninteractive;
        argv[n] = NULL;
        if (!g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &w.pid, &err)) { g_clear_error(&err); busy = 0; return -1; }
        g_child_watch_add(w.pid, ctk_child_done, &w);
    }
    w.dlg = gtk_dialog_new_with_buttons("NVIDIA CUDA toolkit - installing", parent, GTK_DIALOG_MODAL, "_Stop waiting", GTK_RESPONSE_CANCEL, NULL);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(w.dlg))),
                       ctk_label(term ? "The install runs in the terminal window that just opened. Type your password there and answer the "
                                        "package manager's questions (it may ask you to confirm). SRS shows the result when it has finished."
                                      : "The install runs in the background: type your password when the system asks for it. "
                                        "SRS shows the result when it has finished.", 0), TRUE, TRUE, 12);
    gtk_widget_show_all(w.dlg);
    if (term) timer = g_timeout_add(1000, ctk_poll, &w);
    resp = w.have ? GTK_RESPONSE_OK : gtk_dialog_run(GTK_DIALOG(w.dlg));
    if (timer && !w.have) g_source_remove(timer);
    gtk_widget_destroy(w.dlg);
    w.dlg = NULL;
    if (resp == GTK_RESPONSE_OK && term) ctk_poll(&w);
    unlink(w.file);
    return w.have ? w.status : -2;
}

/* Install... : every check, the command shown, a yes (two with ZLUDA), then the run and the result */
static void ctk_install(GtkWindow *parent)
{
    ctk_state st;
    ctk_plan pl;
    char why[700], term[64], body[2400], res[900];
    const char *t;
    GtkWidget *d;
    int ok, rc;
    if (g_bench_busy || burn_active() || cc_active() || cor_active() || gate_why(LG_BENCH)) {   /* 4.0: and a heavy load in any SRS process (A: the CO search) */
        ctk_msg(parent, GTK_MESSAGE_WARNING, "Not now: a benchmark, burn-in or other heavy load is running.",
                "Let it finish (or stop it), then install the toolkit. A package install while the GPU is under test can change the results or the libraries in use.");
        return;
    }
    ctk_detect(&st, 1);
    ctk_plan_install(&pl);
    if (st.cu.nvrtc) { ctk_msg(parent, GTK_MESSAGE_INFO, "The runtime compiler (NVRTC) is already installed.", NULL); return; }
    if (ctk_not_offered(&st)) { ctk_msg(parent, GTK_MESSAGE_INFO, "The NVIDIA CUDA toolkit is not offered on this PC", ctk_not_offered(&st)); return; }
    if (pl.manual) { ctk_msg(parent, GTK_MESSAGE_INFO, "Install it by hand on this Linux", pl.manual_text); return; }
    t = ctk_find_terminal(term, sizeof term);
    if (st.cu.zluda && !t) {
        ctk_msg(parent, GTK_MESSAGE_WARNING, "Not started: no terminal window program was found.",
                "With ZLUDA the install has to run where you can see and refuse the package manager's questions (for example a request to remove ZLUDA). Run it yourself in a terminal if you really want it.");
        return;
    }
    if (ctk_precheck(&pl, t != NULL, why, sizeof why)) { ctk_msg(parent, GTK_MESSAGE_WARNING, "The install was not started.", why); return; }
    snprintf(body, sizeof body, "%s%sSRS will %s and run, as administrator:\n\n    %s %s%s\n\n%s.\nThe system asks for your password%s. %s",
             st.cu.zluda ? ctk_zluda_warning() : "", st.cu.zluda ? "\n\n" : "",
             t ? "open a terminal window" : "ask for the password (pkexec)", t ? (ctk_root_tool() ? ctk_root_tool() : "sudo") : "pkexec", pl.cmd,
             t ? "" : (pl.noninteractive[0] ? " " : ""), pl.size, t ? " and the package manager may ask questions: answer them in that window" : "",
             "SRS cannot undo the install; your package manager can remove it later.");
    if (!t && pl.noninteractive[0]) {
        size_t l = strlen(body);
        snprintf(body + l, sizeof body - l, "\n(No terminal was found, so it runs without questions: %s.)", pl.noninteractive);
    }
    {   /* what exactly runs: full paths in system folders only */
        size_t l = strlen(body);
        snprintf(body + l, sizeof body - l, "\nPrograms used: %s and %s.", t ? (ctk_root_path() ? ctk_root_path() : "sudo") : (ctk_pkexec_path() ? ctk_pkexec_path() : "pkexec"), pl.exe);
    }
    d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, st.cu.zluda ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               st.cu.zluda ? "Install the NVIDIA CUDA toolkit anyway? (not recommended with ZLUDA)" : "Install the NVIDIA CUDA runtime compiler?");
    gtk_window_set_title(GTK_WINDOW(d), "NVIDIA CUDA toolkit");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", body);
    gtk_dialog_add_buttons(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL, st.cu.zluda ? "Install _anyway" : "_Install", GTK_RESPONSE_YES, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), st.cu.zluda ? GTK_RESPONSE_CANCEL : GTK_RESPONSE_YES);
    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
    gtk_widget_destroy(d);
    if (ok && st.cu.zluda) {   /* the extra confirmation */
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "Really install it? ZLUDA may stop working or be removed.");
        gtk_window_set_title(GTK_WINDOW(d), "NVIDIA CUDA toolkit");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "SRS's built-in CUDA tests already work with ZLUDA. If the package manager offers to remove ZLUDA (zluda) or nvidia-utils conflicts, answer no in the terminal.");
        gtk_dialog_add_buttons(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL, "_Yes, install", GTK_RESPONSE_YES, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
        ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(d);
    }
    if (!ok) { ctk_msg(parent, GTK_MESSAGE_INFO, "Nothing was installed.", ctk_later_hint()); return; }
    if (g_bench_busy || burn_active() || cc_active() || cor_active() || gate_why(LG_BENCH)) { ctk_msg(parent, GTK_MESSAGE_WARNING, "Not started: a benchmark, burn-in or other heavy load started meanwhile.", NULL); return; }
    if (ctk_dry_run()) {
        snprintf(res, sizeof res, "SRS_CTK_DRY_RUN is set, so nothing ran. It would run: %s %s%s%s", t ? (ctk_root_tool() ? ctk_root_tool() : "sudo") : "pkexec", pl.cmd,
                 t ? " in " : "", t ? t : "");
        ctk_msg(parent, GTK_MESSAGE_INFO, "Dry run", res);
        return;
    }
    rc = ctk_run(parent, &pl, t);
    ctk_plan_refresh();   /* the package lists may have changed: ask apt-cache again next time */
    ctk_detect(&st, 1);
    ctk_result_text(&pl, rc, &st, res, sizeof res);
    ctk_msg(parent, rc == 0 && st.cu.nvrtc ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING, rc == 0 && st.cu.nvrtc ? "Installed" : "Not installed", res);
}

/* the dialog body both windows share: what it is, how things stand, the ZLUDA warning */
static void ctk_fill(GtkWidget *box, const ctk_state *st, const ctk_plan *pl)
{
    char b[2000];
    gtk_box_pack_start(GTK_BOX(box), ctk_label(ctk_explain(), 0), FALSE, FALSE, 4);
    ctk_status_text(st, pl, b, sizeof b);
    gtk_box_pack_start(GTK_BOX(box), ctk_label(b, 0), FALSE, FALSE, 4);
    if (pl->manual) gtk_box_pack_start(GTK_BOX(box), ctk_label(pl->manual_text, 0), FALSE, FALSE, 4);
    if (st->cu.zluda && !ctk_not_offered(st)) gtk_box_pack_start(GTK_BOX(box), ctk_label(ctk_zluda_warning(), 1), FALSE, FALSE, 4);
}

/* Options > NVIDIA CUDA toolkit for GPU tests... */
static void ctk_dialog(GtkWindow *parent)
{
    for (;;) {
        ctk_state st;
        ctk_plan pl;
        GtkWidget *d, *box, *ask;
        int r;
        ctk_detect(&st, 1);
        ctk_plan_install(&pl);
        d = gtk_dialog_new();
        gtk_window_set_title(GTK_WINDOW(d), "NVIDIA CUDA toolkit - SRS");
        if (parent) gtk_window_set_transient_for(GTK_WINDOW(d), parent);
        gtk_window_set_modal(GTK_WINDOW(d), TRUE);
        box = gtk_dialog_get_content_area(GTK_DIALOG(d));
        gtk_container_set_border_width(GTK_CONTAINER(box), 12);
        ctk_fill(box, &st, &pl);
        gtk_box_pack_start(GTK_BOX(box), ctk_label(ctk_not_offered(&st) ? "SRS does not ask about it on this PC (it asks only on a PC with an NVIDIA graphics card)."
                                                   : ctk_ask_get() ? "SRS asks about it once, the first time a CUDA test starts."
                                                   : "SRS does not ask about it (you chose \"Don't ask again\").", 0), FALSE, FALSE, 4);
        /* MNEMONIC-MENU: cuda-toolkit-dialog */
        /* (F3 L16: "Install anyway..." only where installing is offered at all) */
        gtk_widget_set_sensitive(gtk_dialog_add_button(GTK_DIALOG(d), st.cu.zluda && !ctk_not_offered(&st) ? "_Install anyway..." : "_Install...", 1), !st.cu.nvrtc && !pl.manual && !ctk_not_offered(&st));
        ask = gtk_dialog_add_button(GTK_DIALOG(d), "_Ask me again", 2);
        gtk_dialog_add_button(GTK_DIALOG(d), "_Close", GTK_RESPONSE_CLOSE);
        /* MNEMONIC-END */
        gtk_widget_set_sensitive(ask, !ctk_ask_get());
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CLOSE);
        gtk_widget_show_all(d);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (r == 1) { ctk_install(parent); continue; }   /* back to the (refreshed) status */
        if (r == 2) { ctk_ask_set(1); g_ctk_not_now = 0; continue; }
        break;
    }
}

/* before a GPU Burnin / GPU Compute comparison run that uses CUDA: ask once, when it matters */
static void ctk_maybe_ask(GtkWindow *parent, int force)
{
    ctk_state st;
    ctk_plan pl;
    GtkWidget *d, *box;
    int r;
    if (!force && (g_ctk_not_now || !ctk_ask_get())) return;
    ctk_detect(&st, 0);
    if (!st.relevant) return;
    ctk_plan_install(&pl);
    d = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(d), "NVIDIA CUDA toolkit - SRS");
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(d), parent);
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    box = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    {
        GtkWidget *h = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(h), st.cu.zluda ? "<b>The NVIDIA CUDA toolkit is not installed (and not recommended on this computer).</b>"
                                                       : "<b>The NVIDIA CUDA toolkit is not installed. Install it?</b>");
        gtk_label_set_xalign(GTK_LABEL(h), 0);
        gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 4);
    }
    ctk_fill(box, &st, &pl);
    gtk_box_pack_start(GTK_BOX(box), ctk_label("Without it the CUDA tests run from SRS's built-in kernels. SRS asks this only once; you can open it again at any time from " CTK_MENU_PATH ".", 0), FALSE, FALSE, 4);
    /* MNEMONIC-MENU: cuda-toolkit-ask */
    gtk_widget_set_sensitive(gtk_dialog_add_button(GTK_DIALOG(d), st.cu.zluda ? "_Install anyway..." : "_Install...", 1), !pl.manual);
    gtk_dialog_add_button(GTK_DIALOG(d), "_Not now", 2);
    gtk_dialog_add_button(GTK_DIALOG(d), "_Don't ask again", 3);
    /* MNEMONIC-END */
    gtk_dialog_set_default_response(GTK_DIALOG(d), 2);
    gtk_widget_show_all(d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (r == 1) { g_ctk_not_now = 1; ctk_install(parent); return; }   /* asked once: Install... then Cancel does not ask again */
    if (r == 3) ctk_ask_set(0);
    g_ctk_not_now = 1;   /* Not now, Don't ask again or the window closed: not again this session */
    ctk_msg(parent, GTK_MESSAGE_INFO, "Continuing without the NVIDIA CUDA toolkit.", ctk_later_hint());
}
static void on_ctk_menu(GtkMenuItem *mi, gpointer d) { (void)mi; (void)d; ctk_dialog(g_main ? GTK_WINDOW(g_main->win) : NULL); }
static gboolean ctk_open_idle(gpointer d) { if (GPOINTER_TO_INT(d)) ctk_maybe_ask(g_main ? GTK_WINDOW(g_main->win) : NULL, 0); else on_ctk_menu(NULL, NULL); return G_SOURCE_REMOVE; }

static void build_options(GtkWidget *menu)
{
    /* MNEMONIC-MENU: options (tabs_options in gui_tabs.inc adds to the same menu) */
    static const struct { const char *label; int id; } opts[] = {
        { "System _tray icon", OPT_TRAY }, { "_Close button hides to tray", OPT_CLOSE },
        { "_Minimize hides to tray (X11 / XWayland)", OPT_MIN }, { "_Start hidden in tray", OPT_START },
        { "Start with the _desktop (autostart)", OPT_AUTOSTART },
        { "Refresh _root data at boot (system service, asks for your password once)", OPT_BOOTROOT },
        { BCL_LABEL, OPT_BOOTCHECK },   /* (no Alt+letter: every letter of it is taken in this menu) */
        { "R_edact identifiers in saved reports and copied text (serials, UUIDs, MACs, host name)", OPT_REDACT },
        { "Start in c_lassic view (SIV-style main window)", OPT_CLASSIC },
        { "S_ortable tables in the main window (click a column heading)", OPT_SORT },
        { "Read DIMM voltages _from their PMIC chips (SMBus; from the next Run as root)", OPT_PMIC },
        { "Read the embedded controller (e_xpert, read-only; from the next Run as root)", OPT_EC },
        { "Show expert GPU pages in SRS Burner (read only: they _just show values; asks first)", OPT_EXPERT }, { NULL, 0 } };
    int i, have = tray_available();
    if (g_home_open) tabs_options(menu);   /* main window: tab bar, lineups, every item as a tab, hidden items */
    {
        /* MNEMONIC-END */
        /* MNEMONIC-MENU: theme */
        static const char *const tl[] = { "_Light (SIV classic)", "_Dark", "_Follow desktop" };
        /* MNEMONIC-END */
        /* MNEMONIC-MENU: options */
        GtkWidget *sub = gtk_menu_new(), *top = gtk_menu_item_new_with_mnemonic("T_heme");
        GSList *grp = NULL;
        for (i = 0; i < 3; i++) {
            GtkWidget *it = gtk_radio_menu_item_new_with_mnemonic(grp, tl[i]);
            grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), g_theme == i);
            g_signal_connect(it, "toggled", G_CALLBACK(on_theme), GINT_TO_POINTER(i));
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), it);
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), sub);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), top);
    }
    {   /* 2.7: Text size (the keys work everywhere: Ctrl + Plus / Minus / 0) */
        GtkWidget *sub = gtk_menu_new(), *top = gtk_menu_item_new_with_mnemonic("Text size (Ctrl + Plus / Minus / 0)");
        GSList *grp = NULL;
        int on = 0;
        for (i = 0; i < TEXT_NSTEPS; i++) on |= g_text_steps[i] == g_text_pct;
        for (i = 0; i < TEXT_NSTEPS; i++) {
            char lab[48];
            GtkWidget *it;
            snprintf(lab, sizeof lab, g_text_steps[i] == 100 ? "%d %% (normal)" : "%d %%", g_text_steps[i]);
            it = gtk_radio_menu_item_new_with_label(grp, lab);
            grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), on ? g_text_steps[i] == g_text_pct : 0);
            g_signal_connect(it, "toggled", G_CALLBACK(on_text_size), GINT_TO_POINTER(g_text_steps[i]));
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), it);
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), sub);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), top);
    }
    {
        GtkWidget *sub = gtk_menu_new(), *top = gtk_menu_item_new_with_mnemonic("Upd_ate interval");
        GSList *grp = NULL;
        for (i = 0; g_intervals[i].label; i++) {
            GtkWidget *it = gtk_radio_menu_item_new_with_mnemonic(grp, g_intervals[i].label);
            grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), g_update_ms == g_intervals[i].ms);
            g_signal_connect(it, "toggled", G_CALLBACK(on_interval), GINT_TO_POINTER(g_intervals[i].ms));
            gtk_menu_shell_append(GTK_MENU_SHELL(sub), it);
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), sub);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), top);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    }
    for (i = 0; opts[i].label; i++) {
        GtkWidget *it = gtk_check_menu_item_new_with_mnemonic(opts[i].label);
        int v = opts[i].id == OPT_TRAY ? g_opt_tray : opts[i].id == OPT_CLOSE ? g_opt_close_tray : opts[i].id == OPT_MIN ? g_opt_min_tray
              : opts[i].id == OPT_START ? g_opt_start_tray : opts[i].id == OPT_BOOTROOT ? bootroot_on()
              : opts[i].id == OPT_REDACT ? g_opt_redact : opts[i].id == OPT_CLASSIC ? g_opt_classic
              : opts[i].id == OPT_SORT ? g_opt_sort : opts[i].id == OPT_PMIC ? g_opt_pmic : opts[i].id == OPT_EC ? g_opt_ec
              : opts[i].id == OPT_EXPERT ? gtune_expert_on() : opts[i].id == OPT_BOOTCHECK ? bootcheck_login_on() : autostart_on();
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), v);
        if (!have && opts[i].id != OPT_AUTOSTART && opts[i].id != OPT_BOOTROOT && opts[i].id != OPT_REDACT && opts[i].id != OPT_CLASSIC && opts[i].id != OPT_SORT && opts[i].id != OPT_PMIC && opts[i].id != OPT_EC && opts[i].id != OPT_EXPERT && opts[i].id != OPT_BOOTCHECK)
            gtk_widget_set_sensitive(it, FALSE);
        if (opts[i].id == OPT_BOOTROOT && !bootroot_available()) {
            gtk_widget_set_sensitive(it, FALSE);
            if (g_getenv("APPIMAGE"))
                gtk_widget_set_tooltip_text(it, "Needs the SRS package for your distribution: the boot-time service cannot "
                                                "be installed from the AppImage. Run as root works.");
        }
        if ((opts[i].id == OPT_BOOTROOT || opts[i].id == OPT_AUTOSTART) && srs_runenv_no_root()) {
            gtk_widget_set_sensitive(it, FALSE);
            gtk_widget_set_tooltip_text(it, "Not available inside the Flatpak / Snap sandbox: SRS cannot install a start-up entry "
                                            "or a boot-time service from there. Use the SRS package for your distribution.");
        }
        if (opts[i].id == OPT_BOOTCHECK) {   /* 4.3 */
            if (srs_runenv_no_root()) {
                gtk_menu_item_set_label(GTK_MENU_ITEM(it), BCL_LABEL BCL_NO_ROOT);
                gtk_widget_set_sensitive(it, FALSE);
                gtk_widget_set_tooltip_text(it, "Boot Check's login check needs srs-root's data from each start-up, which SRS cannot "
                                                "collect inside the Flatpak / Snap sandbox. Use the SRS package for your distribution.");
            } else if (!bootroot_available()) {   /* 4.3 final review X14: e.g. the AppImage, which cannot carry the boot unit */
                gtk_widget_set_tooltip_text(it, BCL_TIP " The boot-time service (Refresh root data at boot) is not installed here, so the "
                                                "BIOS and memory rows are read only when you use Run as root in the menu, once after each start-up.");
            } else {
                gtk_widget_set_tooltip_text(it, BCL_TIP);
            }
        }
        g_signal_connect(it, "toggled", G_CALLBACK(on_option), GINT_TO_POINTER(opts[i].id));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    if (!have) {
        GtkWidget *it = gtk_menu_item_new_with_label("(tray needs libayatana-appindicator)");
        gtk_widget_set_sensitive(it, FALSE);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    {
        GtkWidget *it = gtk_menu_item_new_with_mnemonic("NVIDIA CUDA toolkit for _GPU tests...");
        gtk_widget_set_tooltip_text(it, "The optional NVIDIA CUDA toolkit (its runtime compiler, NVRTC): what it is for, whether it is "
                                        "installed, install it, or let SRS ask about it again");
        g_signal_connect(it, "activate", G_CALLBACK(on_ctk_menu), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    {
        GtkWidget *it = gtk_menu_item_new_with_mnemonic("Load test terms (_warranty)...");
        gtk_widget_set_tooltip_text(it, "Stress tests and benchmarks are used at your own risk: read the terms again, agree, or withdraw your agreement");
        g_signal_connect(it, "activate", G_CALLBACK(on_terms_menu), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    {
        GtkWidget *it = gtk_menu_item_new_with_mnemonic("Customi_ze Task Manager (Performance tab, tray meters)...");
        gtk_widget_set_tooltip_text(it, "The Performance tab of The Big Top and its tray meters: update speed, first page, CPU units, "
                                        "which live meters sit in the tray, and the shortcut that brings SRS back");
        g_signal_connect(it, "activate", G_CALLBACK(on_menu_tool), (gpointer)"traysettings");
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    {
        GtkWidget *it = gtk_menu_item_new_with_mnemonic("Hide to Tra_y");
        g_signal_connect(it, "activate", G_CALLBACK(on_tray_toggle), NULL);
        gtk_widget_set_sensitive(it, tray_active());
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    /* MNEMONIC-END */
}

/* 4.3 tests (the Boot Check page's test dump, SRS_TESTING=1 only): Options > Check each boot and tell me what changed (which
   0) or Options > Start with the desktop (which 1: the tray entry; 4.3 final review M4), from an Options menu built as the
   real one is; click 1 / 0 sets its tick as a click does (on_option runs, also on a greyed entry, which a user cannot
   click), -1 only looks. out (may be NULL): "opt-bootcheck ACTIVE SENSITIVE|LABEL|TOOLTIP" ("opt-autostart ..." for 1) */
static void bootcheck_option_probe(int which, int click, char *out, size_t n)
{
    const char *want = which ? "Start with the _desktop" : BCL_LABEL, *tag = which ? "opt-autostart" : "opt-bootcheck";
    GtkWidget *menu = gtk_menu_new(), *found = NULL;
    GList *l, *kids;
    g_object_ref_sink(menu);
    build_options(menu);
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l; l = l->next) {
        const char *lab = GTK_IS_CHECK_MENU_ITEM(l->data) ? gtk_menu_item_get_label(l->data) : NULL;
        if (lab && g_str_has_prefix(lab, want)) found = l->data;
    }
    g_list_free(kids);
    if (found && click >= 0) gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(found), click);
    if (out && found) {
        char *tip = gtk_widget_get_tooltip_text(found);
        snprintf(out, n, "%s %d %d|%s|%s", tag, gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(found)),
                 gtk_widget_get_sensitive(found), gtk_menu_item_get_label(GTK_MENU_ITEM(found)), tip ? tip : "");
        g_free(tip);
    } else if (out) {
        snprintf(out, n, "%s missing", tag);
    }
    gtk_widget_destroy(menu);
    g_object_unref(menu);
}

/* main window: close / minimise go to the tray when those options are on */
static gboolean on_main_delete(GtkWidget *wid, GdkEvent *ev, gpointer d)
{
    (void)wid; (void)ev; (void)d;
    if (home_close_guard(wid)) return TRUE;   /* a tool tab still running: stop it, or keep the window */
    if (g_opt_close_tray && tray_active()) { srs_hide_all_but(1); tray_close_notice(); return TRUE; }
    return FALSE;
}

static gboolean on_main_state(GtkWidget *wid, GdkEventWindowState *ev, gpointer d)
{
    (void)d;
    if ((ev->changed_mask & GDK_WINDOW_STATE_ICONIFIED) && (ev->new_window_state & GDK_WINDOW_STATE_ICONIFIED) &&
        g_opt_min_tray && tray_active()) {
        gtk_window_deiconify(GTK_WINDOW(wid));
        srs_hide_all_but(1);
    }
    return FALSE;
}

/* ======================================================================
 * main window
 * ====================================================================== */

/* as_main 0: opened from the new main window (Menu -> Classic view); closing it does not quit */
static void open_main(int as_main)
{
    swin *w;
    GtkWidget *vb;
    char title[400];
    if (!as_main && g_classic) { gtk_window_present(GTK_WINDOW(g_classic->win)); return; }
    /* a classic-only session already has its classic main window */
    if (!as_main && g_main && g_main->kind == W_SECTION) { gtk_window_present(GTK_WINDOW(g_main->win)); return; }
    w = g_new0(swin, 1);
    w->kind = W_SECTION;
    w->is_main = as_main;
    snprintf(w->id, sizeof w->id, "overview");
    if (as_main) g_main = w; else g_classic = w;
    snprintf(title, sizeof title, "%s - System Report Search V%s  %s", g_image, SRS_VERSION, g_host);
    make_window(w, title, 1100, 520);
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 4);
    gtk_container_add(GTK_CONTAINER(w->win), vb);
    gtk_box_pack_start(GTK_BOX(vb), make_view(w), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), button_row(w, row_main), FALSE, FALSE, 0);
    render(w);
    w->own_ms = 2000;
    live_start(w);
    if (as_main) {
        g_signal_connect(w->win, "delete-event", G_CALLBACK(on_main_delete), NULL);
        g_signal_connect(w->win, "window-state-event", G_CALLBACK(on_main_state), NULL);
    }
    gtk_widget_show_all(w->win);
}

/* Classic windows keep SIV's look (8pt Tahoma, square grey buttons). In a classic session the rules
 * apply to everything, as before 1.2; in a new-window session they are scoped to windows with the
 * "siv" style class, so the new main window follows the desktop's GTK theme (light or dark). */
static void load_css(void)
{
    static GtkCssProvider *c;
    static const char light[] =
        "window, #panel, #panel text { background-color: #F5F5F5; }"
        "#panel, #panel text { font: 8pt Tahoma; color: #000000; }"
        "#panel text selection { background-color: #3399FF; color: #FFFFFF; }"
        "button, entry, label, checkbutton, radiobutton, spinbutton, combobox, menuitem { font: 8pt Tahoma; }"
        "#sivbtn { padding: 1px 4px; min-height: 18px; border-radius: 0; background-image: none;"
        "  background-color: #E1E1E1; color: #000000; border: 1px solid #ADADAD; box-shadow: none; }"
        "#sivbtn:hover { background-color: #E5F1FB; border-color: #0078D7; }"
        "#sivbtn:active { background-color: #CCE4F7; }"
        "#lbl, radiobutton label, checkbutton label { color: #0000CC; }";
    static const char dark[] =
        "window, #panel, #panel text { background-color: #1E1E1E; }"
        "#panel, #panel text { font: 8pt Tahoma; color: #E6E6E6; }"
        "#panel text selection { background-color: #264F78; color: #FFFFFF; }"
        "button, entry, label, checkbutton, radiobutton, spinbutton, combobox, menuitem { font: 8pt Tahoma; }"
        "#sivbtn { padding: 1px 4px; min-height: 18px; border-radius: 0; background-image: none;"
        "  background-color: #383838; color: #E6E6E6; border: 1px solid #5A5A5A; box-shadow: none; text-shadow: none; }"
        "#sivbtn:hover { background-color: #3F4B57; border-color: #3399FF; }"
        "#sivbtn:active { background-color: #2A4A66; }"
        "#lbl, radiobutton label, checkbutton label { color: #8FB4FF; }";
    /* the same rules, limited to classic windows */
    static const char light_scoped[] =
        "window.siv, .siv #panel, .siv #panel text { background-color: #F5F5F5; }"
        "#panel, #panel text { font: 8pt Tahoma; }"
        ".siv #panel, .siv #panel text { color: #000000; }"
        ".siv #panel text selection { background-color: #3399FF; color: #FFFFFF; }"
        ".siv button, .siv entry, .siv label, .siv checkbutton, .siv radiobutton, .siv spinbutton, .siv combobox { font: 8pt Tahoma; }"
        "#sivbtn { padding: 1px 4px; min-height: 18px; border-radius: 0; background-image: none;"
        "  background-color: #E1E1E1; color: #000000; border: 1px solid #ADADAD; box-shadow: none; }"
        "#sivbtn:hover { background-color: #E5F1FB; border-color: #0078D7; }"
        "#sivbtn:active { background-color: #CCE4F7; }"
        "#lbl, .siv radiobutton label, .siv checkbutton label { color: #0000CC; }";
    static const char dark_scoped[] =
        "window.siv, .siv #panel, .siv #panel text { background-color: #1E1E1E; }"
        "#panel, #panel text { font: 8pt Tahoma; }"
        ".siv #panel, .siv #panel text { color: #E6E6E6; }"
        ".siv #panel text selection { background-color: #264F78; color: #FFFFFF; }"
        ".siv button, .siv entry, .siv label, .siv checkbutton, .siv radiobutton, .siv spinbutton, .siv combobox { font: 8pt Tahoma; }"
        "#sivbtn { padding: 1px 4px; min-height: 18px; border-radius: 0; background-image: none;"
        "  background-color: #383838; color: #E6E6E6; border: 1px solid #5A5A5A; box-shadow: none; text-shadow: none; }"
        "#sivbtn:hover { background-color: #3F4B57; border-color: #3399FF; }"
        "#sivbtn:active { background-color: #2A4A66; }"
        "#lbl, .siv radiobutton label, .siv checkbutton label { color: #8FB4FF; }";
    /* the new main window: theme colours only (works in light and dark), no fixed palette */
    static const char modern[] =
        ".srs-side { border-right: 1px solid @borders; }"
        ".srs-side row { padding: 7px 14px 7px 12px; }"
        ".srs-side row image { margin-right: 10px; }"
        ".srs-side-head { padding: 14px 14px 6px 14px; font-weight: bold; }"
        ".srs-h1 { font-size: 20px; font-weight: bold; }"
        ".srs-h2 { font-size: 15px; font-weight: bold; }"
        ".srs-big { font-size: 14px; font-weight: bold; }"
        ".srs-cap { font-size: smaller; }"
        ".srs-val { font-weight: bold; }"
        ".srs-card { background-color: @theme_base_color; border: 1px solid @borders; border-radius: 8px; padding: 14px 16px; }"
        ".srs-fact { background-color: @theme_base_color; border: 1px solid @borders; border-radius: 6px; padding: 7px 12px; }"
        ".srs-health { background-color: @theme_base_color; border: 1px solid @borders; border-radius: 8px; padding: 6px 16px 10px 16px; }"
        ".srs-launch { border-bottom: 1px solid alpha(@borders, 0.6); }"
        ".srs-health flowboxchild { padding: 0; }"
        ".srs-dot { font-size: 16px; }"
        ".srs-ok { color: @success_color; }"
        ".srs-warn { color: @warning_color; }"
        ".srs-bad { color: @error_color; }"
        ".srs-unk { color: @insensitive_fg_color; }"
        ".srs-tabbar { padding: 4px 6px; border-bottom: 1px solid @borders; }"
        ".srs-tabbar button { padding: 2px 8px; }"
        /* 3.0 phase 9: SRS Burner's seven page buttons as wide as their names (the theme gives each at least 100 pixels,
           which made the window 1659 pixels wide) */
        ".srs-burner-tabs button.text-button { min-width: 0; }"
        "notebook.srs-nb > header { border-top: 1px solid @borders; }"
        ".srs-strip { padding: 4px 6px; border-top: 1px solid @borders; border-bottom: 1px solid @borders; }"
        ".srs-strip button { padding: 2px 10px; }"
        "notebook.srs-nb > header.left tab { padding: 3px 10px; min-height: 0; }"
        ".srs-tool button { min-height: 0; }"
        /* 2.3.1: the compact sections of the Benchmarks & Stress and Tools pages (not Basic) */
        ".srs-health-compact { background-color: @theme_base_color; border: 1px solid @borders; border-radius: 6px; padding: 1px 8px; }"
        ".srs-health-compact flowboxchild { padding: 0; }"
        ".srs-mini { padding: 0 8px; min-height: 0; font-size: smaller; }"
        /* 2.3.1: tool tabs and tool windows in the new view: small controls, so the results get the height */
        ".srs-compact button { padding: 1px 6px; min-height: 0; min-width: 0; }"
        ".srs-compact entry, .srs-compact spinbutton { min-height: 0; padding-top: 0; padding-bottom: 0; }"
        ".srs-compact spinbutton button { padding: 0 4px; }"
        ".srs-compact combobox button { padding: 0 6px; }"
        ".srs-compact checkbutton, .srs-compact radiobutton { padding: 0; min-height: 0; }"
        ".srs-compact expander title { padding: 0; }"
        ".srs-compact flowboxchild { padding: 0; min-height: 0; }"
        ".srs-main #panel, .srs-main #panel text { font: 9pt Tahoma; }";
    GString *css = g_string_new(NULL);
    if (!c) {
        c = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(c), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    if (g_classic_session && !g_home_open) g_string_append(css, g_dark ? dark : light);
    else { g_string_append(css, g_dark ? dark_scoped : light_scoped); g_string_append(css, modern); }
    if (g_text_pct != 100 && !(g_classic_session && !g_home_open))   /* 2.7: the headings set in pixels follow Text size too */
        g_string_append_printf(css, ".srs-h1 { font-size: %dpx; } .srs-h2 { font-size: %dpx; } .srs-big { font-size: %dpx; } .srs-dot { font-size: %dpx; }",
                               text_px(20), text_px(15), text_px(14), text_px(16));
    /* Adwaita dark's error colour (#c01c28) is too dim for warning text on a dark background */
    if (g_dark) g_string_append(css, ".srs-bad { color: #ff7b72; }");
    gtk_css_provider_load_from_data(c, css->str, -1, NULL);
    g_string_free(css, TRUE);
}

/* desktop colour scheme: xdg-desktop-portal org.freedesktop.appearance color-scheme (0 none, 1 dark, 2 light) */
static int portal_scheme_from(GVariant *v)
{
    int r = -1;
    g_variant_ref(v);
    while (v && g_variant_is_of_type(v, G_VARIANT_TYPE_VARIANT)) { GVariant *in = g_variant_get_variant(v); g_variant_unref(v); v = in; }
    if (v && g_variant_is_of_type(v, G_VARIANT_TYPE_UINT32)) r = (int)g_variant_get_uint32(v);
    if (v) g_variant_unref(v);
    return r;
}

static void on_portal_signal(GDBusProxy *p, const char *sender, const char *sig, GVariant *params, gpointer d)
{
    const char *ns, *key;
    GVariant *v;
    (void)p; (void)sender; (void)d;
    if (strcmp(sig, "SettingChanged") || !g_variant_is_of_type(params, G_VARIANT_TYPE("(ssv)"))) return;
    g_variant_get(params, "(&s&sv)", &ns, &key, &v);
    if (!strcmp(ns, "org.freedesktop.appearance") && !strcmp(key, "color-scheme")) {
        g_portal_scheme = portal_scheme_from(v);
        if (g_theme == TH_SYSTEM) theme_apply();
    }
    g_variant_unref(v);
}

static void portal_init(void)
{
    static int tried;
    GVariant *r;
    if (tried) return;
    tried = 1;
    g_portal = g_dbus_proxy_new_for_bus_sync(G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES, NULL,
        "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", NULL, NULL);
    if (!g_portal) return;
    r = g_dbus_proxy_call_sync(g_portal, "ReadOne", g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"),
                               G_DBUS_CALL_FLAGS_NONE, 1500, NULL, NULL);
    if (!r) r = g_dbus_proxy_call_sync(g_portal, "Read", g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"),
                                       G_DBUS_CALL_FLAGS_NONE, 1500, NULL, NULL);   /* older portals */
    if (r) {
        GVariant *v = g_variant_get_child_value(r, 0);
        g_portal_scheme = portal_scheme_from(v);
        g_variant_unref(v);
        g_variant_unref(r);
    }
    g_signal_connect(g_portal, "g-signal", G_CALLBACK(on_portal_signal), NULL);
}

static int system_prefers_dark(void)
{
    portal_init();
    if (g_portal_scheme == 1) return 1;
    if (g_portal_scheme == 2) return 0;
    if (g_env_theme[0]) {   /* e.g. GTK_THEME=adw-gtk3-dark */
        char *low = g_ascii_strdown(g_env_theme, -1);
        int dark = strstr(low, "dark") != NULL;
        g_free(low);
        return dark;
    }
    {
        GKeyFile *kf = g_key_file_new();
        char *f = g_build_filename(g_get_user_config_dir(), "gtk-3.0", "settings.ini", NULL);
        int dark = 0;
        if (g_key_file_load_from_file(kf, f, G_KEY_FILE_NONE, NULL)) {
            char *tn = g_key_file_get_string(kf, "Settings", "gtk-theme-name", NULL), *low = tn ? g_ascii_strdown(tn, -1) : NULL;
            dark = g_key_file_get_boolean(kf, "Settings", "gtk-application-prefer-dark-theme", NULL) || (low && strstr(low, "dark"));
            g_free(low);
            g_free(tn);
        }
        g_free(f);
        g_key_file_free(kf);
        return dark;
    }
}

/* light / dark for this process: Adwaita + its dark variant, SIV palette swapped, every open window recoloured */
static void theme_apply(void)
{
    guint i;
    g_dark = g_theme == TH_DARK || (g_theme == TH_SYSTEM && system_prefers_dark());
    g_pal = g_dark ? g_pal_dark : g_pal_light;
    g_object_set(gtk_settings_get_default(), "gtk-theme-name", "Adwaita", "gtk-application-prefer-dark-theme", g_dark, NULL);
    load_css();
    for (i = 0; g_wins && i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (x->buf) theme_tags(x->buf);
        if (x->plot) gtk_widget_queue_draw(x->plot);
        if (x->win) gtk_widget_queue_draw(x->win);
    }
}

/* 2.7: Text size. GTK turns every font size in points into pixels with the font resolution (gtk-xft-dpi),
   so scaling SRS's own copy of it scales all its text - the reports, the controls and the menus - and
   leaves the desktop alone. The headings set in pixels and the reports' fixed tab stops are scaled
   with it (load_css, gx_tabs); the tab stops of reports already shown are scaled in place. */
/* the tab stops already in a report: scaled by the same ratio as the text (no new data, no new render) */
static void text_scale_tag(GtkTextTag *t, gpointer data)
{
    double r = *(const double *)data;
    PangoTabArray *ta = NULL;
    gboolean set = FALSE;
    g_object_get(t, "tabs-set", &set, "tabs", &ta, NULL);
    if (set && ta && pango_tab_array_get_positions_in_pixels(ta)) {
        int i, n = pango_tab_array_get_size(ta);
        for (i = 0; i < n; i++) {
            PangoTabAlign al;
            gint loc;
            pango_tab_array_get_tab(ta, i, &al, &loc);
            pango_tab_array_set_tab(ta, i, al, (gint)(loc * r + 0.5));
        }
        g_object_set(t, "tabs", ta, NULL);
    }
    if (ta) pango_tab_array_free(ta);
}

static void text_size_apply(int old_pct)
{
    GtkSettings *st = gtk_settings_get_default();
    guint i;
    double r = old_pct > 0 ? (double)g_text_pct / old_pct : 1.0;
    if (!st) return;
    if (g_text_pct == 100) {
        /* at 100 % SRS does not hold the font resolution: the desktop's own value (and its later changes) applies */
        if (old_pct > 0 && old_pct != 100) {
            /* a plain reset does not make GTK update the screen's font resolution: set the desktop's value
               first (that redraws every text at 100 %), then hand the setting back to the desktop */
            if (g_text_base_dpi > 0) g_object_set(st, "gtk-xft-dpi", g_text_base_dpi, NULL);
            gtk_settings_reset_property(st, "gtk-xft-dpi");
        }
    } else {
        if (old_pct <= 0 || old_pct == 100 || !g_text_base_dpi) {   /* leaving 100 %: the desktop's value right now */
            int d = -1;
            g_object_get(st, "gtk-xft-dpi", &d, NULL);
            g_text_base_dpi = d > 0 ? d : 96 * 1024;
        }
        g_object_set(st, "gtk-xft-dpi", (int)((double)g_text_base_dpi * g_text_pct / 100.0), NULL);
    }
    load_css();
    for (i = 0; old_pct > 0 && g_wins && i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (x->buf) gtk_text_tag_table_foreach(gtk_text_buffer_get_tag_table(x->buf), text_scale_tag, &r);
        if (x->scratch && (!x->buf || gtk_text_buffer_get_tag_table(x->scratch) != gtk_text_buffer_get_tag_table(x->buf)))
            gtk_text_tag_table_foreach(gtk_text_buffer_get_tag_table(x->scratch), text_scale_tag, &r);
        if (x->win) gtk_widget_queue_resize(x->win);
    }
}

static void text_size_set(int pct)
{
    if (pct < 50) pct = 50;
    if (pct > 300) pct = 300;
    if (pct == g_text_pct) return;
    {
        int old = g_text_pct;
        g_text_pct = pct;
        settings_save();
        text_size_apply(old);
    }
}

/* dir +1 = larger, -1 = smaller, 0 = 100 % (Ctrl + Plus / Minus / 0) */
static void text_size_step(int dir)
{
    int i, pct = 100;
    if (dir > 0) { for (i = 0; i < TEXT_NSTEPS; i++) if (g_text_steps[i] > g_text_pct) { pct = g_text_steps[i]; break; } if (i == TEXT_NSTEPS) pct = 300; }
    else if (dir < 0) { for (i = TEXT_NSTEPS - 1; i >= 0; i--) if (g_text_steps[i] < g_text_pct) { pct = g_text_steps[i]; break; } if (i < 0) pct = 50; }
    text_size_set(pct);
}

/* Ctrl + Plus (= or keypad +), Ctrl + Minus (or keypad -), Ctrl + 0 (or keypad 0): 1 = handled */
static int text_size_key(GdkEventKey *ev)
{
    if (!(ev->state & GDK_CONTROL_MASK) || (ev->state & GDK_MOD1_MASK)) return 0;
    switch (ev->keyval) {
    case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: text_size_step(1); return 1;
    case GDK_KEY_minus: case GDK_KEY_underscore: case GDK_KEY_KP_Subtract: text_size_step(-1); return 1;
    case GDK_KEY_0: case GDK_KEY_KP_0: case GDK_KEY_KP_Insert: text_size_step(0); return 1;
    default: return 0;
    }
}

/* Ctrl + mouse wheel (2.7): forward (away from you) = larger, back = smaller, in every SRS window. It is
   taken before GTK hands the wheel to the widget under the mouse, so a report or list does not scroll
   at the same time; everything else goes on to GTK unchanged. Smooth scrolling (touchpads, high-
   resolution wheels) is added up, so one notch is one step. */
static void text_size_events(GdkEvent *e, gpointer data)
{
    static double acc;
    (void)data;
    if (e->type == GDK_SCROLL && (e->scroll.state & GDK_CONTROL_MASK) && !(e->scroll.state & (GDK_SHIFT_MASK | GDK_MOD1_MASK))) {
        switch (e->scroll.direction) {
        case GDK_SCROLL_UP: acc = 0; text_size_step(1); return;
        case GDK_SCROLL_DOWN: acc = 0; text_size_step(-1); return;
        case GDK_SCROLL_SMOOTH:
            acc += e->scroll.delta_y;
            if (acc <= -1.0) { acc = 0; text_size_step(1); }
            else if (acc >= 1.0) { acc = 0; text_size_step(-1); }
            return;
        default: break;   /* sideways: left to GTK */
        }
    }
    gtk_main_do_event(e);
}

static void on_text_size(GtkCheckMenuItem *mi, gpointer d)
{
    if (gtk_check_menu_item_get_active(mi)) text_size_set(GPOINTER_TO_INT(d));
}

/* ======================================================================
 * the main window (1.2): header bar (search, menu), sidebar of categories, an Overview page with
 * an "Is my PC OK?" check and summary cards, and one page per category: a plain-words summary on
 * top of the same section panels as the classic windows (same text view, colours, Copy / redact,
 * Guide, live refresh, double-click lookup). The classic (SIV-style) windows stay one click away.
 * Read-only like everything else: the summaries are parsed from the sections' own output.
 * ====================================================================== */
enum { CAT_OVERVIEW, CAT_CPU, CAT_MEM, CAT_BOARD, CAT_GPU, CAT_STORAGE, CAT_NET, CAT_SENSORS, CAT_POWER, CAT_DEVICES, CAT_OS,
       CAT_BENCH, CAT_TOOLS, CAT_N };

typedef struct {
    const char *name, *title, *icons, *blurb;
    const char *tabs[24];       /* the sections shown as tabs; every other item of the category is under "All items" */
} catdef;

static const catdef g_cats[CAT_N] = {
    { "overview", "Overview", "computer-symbolic", "A quick health check and the key facts about this PC.", { NULL } },
    { "processor", "Processor", "cpu-symbolic|processor-symbolic|system-run-symbolic",
      "The processor (CPU) runs every program. Model, cores and threads, clock speeds, features and caches.",
      { "cpus", "processors", "x3d", "irqmap", "cpu-clocks", "features", "cache", "cpuid", "microcode", "speculation", NULL } },
    { "memory", "Memory", "memory-symbolic|media-flash-symbolic",
      "Memory (RAM) holds the programs and data in use. How much is installed and in use, the memory sticks and their timings.",
      { "memory", "dimms", "spd", "mem-tweak", "dimm-status", "physical", "numa", NULL } },
    { "board", "Motherboard & BIOS", "motherboard-symbolic|application-x-firmware-symbolic|emblem-system-symbolic",
      "The main circuit board and its firmware (BIOS / UEFI), as the board describes itself.",
      { "machine", "hardware", "firmware", "bios-tables", "uefi-info", "acpi-tables", "tpm-device", NULL } },
    { "graphics", "Graphics & Audio", "video-display-symbolic",
      "Graphics cards, monitors and sound devices.",
      { "graphics", "gpu-info", "gpu-clocks", "gpu-temp", "monitors", "opencl", "audio", NULL } },
    { "storage", "Storage", "drive-harddisk-symbolic",
      "Drives and the file systems on them: size, free space and drive health (SMART).",
      { "drives", "volumes", "smart", "partitions", "performance", "usb-disks", NULL } },
    { "network", "Network", "network-wired-symbolic",
      "Network adapters, addresses, Wi-Fi, Bluetooth and open connections.",
      { "adapters", "ip-address", "wi-fi", "bluetooth", "routing", "tcp-ip4-ports", "counters", NULL } },
    { "sensors", "Sensors", "sensors-temperature-symbolic|temperature-symbolic|power-profile-balanced-symbolic",
      "Temperatures, fan speeds, voltages and power, read live from the hardware monitor chips.",
      { "sensors", "hw-status", "cooling", "power", NULL } },
    /* 2.2: its own page (power.c), not section tabs; under Sensors (Alt+9) */
    { "power", "Power & Cost", "battery-level-100-charged-symbolic|power-profile-balanced-symbolic|battery-full-symbolic",
      "How much power this PC uses, what it costs, and its history. Estimates: the CPU and graphics card are measured, the rest is guessed.",
      { NULL } },
    { "devices", "USB & PCI devices", "preferences-system-devices-symbolic|drive-removable-media-symbolic",
      "Every device in or plugged into the PC. Double-click a line with a device ID to look it up.",
      { "all-dev", "pci-bus", "usb-bus", "usb-tree", "hid-bus", "thunder", "ir-blaster", NULL } },
    { "os", "Operating system", "distributor-logo-symbolic|applications-system-symbolic",
      "Linux itself: distribution, kernel, drivers, running programs and services.",
      { "windows", "problems", "drivers", "processes", "startup", "software", "environment", "users", NULL } },
    { "bench", "Benchmarks & Stress", "power-profile-performance-symbolic|utilities-system-monitor-symbolic",
      "Measure the processor and memory, or load the CPU to test cooling and stability. "
      "Nothing runs until you press Run or Start in the tool's window.",
      { "benchmark", "gpu-tuning", "cache-memory", "storage-bench", "os-latency", "cpu-compute", "everyday-work", "net-bench", "gpu-bench", "gpu-burnin", "gpu-compare", "srs-pi", "crypto-bench", "prime-sieve", "ipi-delay", "latency", "bench-history", NULL } },
    { "tools", "Tools", "applications-utilities-symbolic|preferences-other-symbolic",
      "Look up device IDs, search a full system report, save a report, and SRS's own items.",
      { "about", "help", NULL } },
};

enum { LV_UNK = -1, LV_OK, LV_WARN, LV_BAD };
#define NCHECK 10
#define NFACT 8
static const int g_card_cats[] = { CAT_CPU, CAT_GPU, CAT_MEM, CAT_STORAGE, CAT_OS, CAT_BOARD };
#define NCARD ((int)(sizeof g_card_cats / sizeof g_card_cats[0]))

typedef struct { char cap[48], val[320], tip[400]; double level; } fact;   /* level 0..1 draws a bar; <0 none */
typedef struct { GtkWidget *box, *tile[NFACT], *cap[NFACT], *val[NFACT]; int n; } factsui;
typedef struct { GtkWidget *main, *k[4], *v[4], *bar; } cardui;
typedef struct { GtkWidget *dot, *name, *text, *btn; } checkui;

typedef struct {
    swin *w;
    GtkWidget *hb, *side, *stack, *search, *menubtn;
    GtkWidget *badge, *badge_icon, *badge_lbl, *badge_root;   /* privilege badge (2.2) */
    GtkWidget *nb[CAT_N];
    GtkWidget *strip[CAT_N], *ctl[CAT_N], *alllbl[CAT_N], *pagebox[CAT_N];   /* tab lineups (2.2, gui_tabs.inc) */
    GtkWidget *lineup_lbl;
    factsui facts[CAT_N];
    GtkWidget *ov_sub, *ov_icon, *ov_verdict, *ov_vsub;
    checkui ck[NCHECK];
    cardui card[NCARD];
    GtkListStore *items;
    guint tick;
    int cur;
} home_t;
static home_t *g_home;

/* ---- capture: render a section into rows of cells (tab = next cell, paragraph = next row) ---- */
typedef struct { GPtrArray *rows, *cur; GString *cell; } cap;

static void cap_cell_done(cap *c)
{
    char *s = g_string_free(c->cell, FALSE);
    g_ptr_array_add(c->cur, g_strstrip(s));
    c->cell = g_string_new(NULL);
}
static void cp_text(srs_out *o, int col, int b, int m, const char *s) { (void)col; (void)b; (void)m; g_string_append(((cap *)o->ctx)->cell, s); }
static void cp_tab(srs_out *o) { cap_cell_done(o->ctx); }
static void cp_par(srs_out *o)
{
    cap *c = o->ctx;
    cap_cell_done(c);
    g_ptr_array_add(c->rows, c->cur);
    c->cur = g_ptr_array_new_with_free_func(g_free);
}
static void cp_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }

static void cap_free(cap *c)
{
    if (!c) return;
    g_ptr_array_free(c->rows, TRUE);
    g_ptr_array_free(c->cur, TRUE);
    g_string_free(c->cell, TRUE);
    g_free(c);
}

static cap *cap_render(const char *id)
{
    cap *c = g_new0(cap, 1);
    const srs_item *it = srs_section_find(id);
    const char *colon = strchr(id, ':');
    srs_out o;
    c->rows = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
    c->cur = g_ptr_array_new_with_free_func(g_free);
    c->cell = g_string_new(NULL);
    memset(&o, 0, sizeof o);
    o.text = cp_text; o.tab = cp_tab; o.par = cp_par; o.tabs = cp_tabs;
    o.ctx = c;
    o.arg = colon ? colon + 1 : NULL;
    if (it) srs_section_render(it, &o);
    cp_par(&o);
    return c;
}

/* small cache so the Overview's 3-second tick doesn't re-run slow sections */
static struct { char id[48]; cap *c; double t; } g_cc[24];
static cap *cap_get(const char *id, double max_age_ms)
{
    double now = srs_now_ms();
    int i, slot = -1;
    for (i = 0; i < 24; i++) {
        if (!strcmp(g_cc[i].id, id)) { slot = i; break; }
        if (slot < 0 && !g_cc[i].id[0]) slot = i;
    }
    if (slot < 0) slot = 0;
    if (strcmp(g_cc[slot].id, id) || !g_cc[slot].c || now - g_cc[slot].t > max_age_ms) {
        cap_free(g_cc[slot].c);
        snprintf(g_cc[slot].id, sizeof g_cc[slot].id, "%s", id);
        g_cc[slot].c = cap_render(id);
        g_cc[slot].t = now;
    }
    return g_cc[slot].c;
}
static void cap_flush(void) { int i; for (i = 0; i < 24; i++) g_cc[i].t = -1e18; }

static const char *cell(GPtrArray *r, int i) { return r && i >= 0 && (guint)i < r->len ? g_ptr_array_index(r, i) : ""; }
static GPtrArray *cap_row(cap *c, const char *key)
{
    guint i;
    for (i = 0; i < c->rows->len; i++) { GPtrArray *r = g_ptr_array_index(c->rows, i); if (!strcmp(cell(r, 0), key)) return r; }
    return NULL;
}
static GPtrArray *cap_row_prefix(cap *c, const char *key)
{
    guint i;
    for (i = 0; i < c->rows->len; i++) { GPtrArray *r = g_ptr_array_index(c->rows, i); if (g_str_has_prefix(cell(r, 0), key)) return r; }
    return NULL;
}
static const char *cap_kv(cap *c, const char *key) { const char *v = cell(cap_row(c, key), 1); return strcmp(v, "-") ? v : ""; }
static int row_col(GPtrArray *r, const char *name) { int i; for (i = 0; r && (guint)i < r->len; i++) if (!strcmp(cell(r, i), name)) return i; return -1; }

/* "a  b  c" (two-space separated parts inside a cell): part n */
static void part(const char *s, int n, char *out, size_t sz)
{
    const char *p = s, *e;
    while (n-- > 0) { p = strstr(p, "  "); if (!p) { *out = 0; return; } while (*p == ' ') p++; }
    e = strstr(p, "  ");
    snprintf(out, sz, "%.*s", (int)(e ? (size_t)(e - p) : strlen(p)), p);
}
/* text before " (" - drops serial numbers and notes in brackets */
static void before_paren(const char *s, char *out, size_t sz)
{
    const char *p = strstr(s, " (");
    snprintf(out, sz, "%.*s", (int)(p ? (size_t)(p - s) : strlen(s)), s);
}
/* the number just before " word" in s, -1 if none */
static long num_before(const char *s, const char *word)
{
    const char *p = strstr(s, word);
    while (p && p > s && p[-1] == ' ') p--;
    if (!p || p == s || !g_ascii_isdigit(p[-1])) return -1;
    while (p > s && g_ascii_isdigit(p[-1])) p--;
    return atol(p);
}

/* ---- data for the summaries (read-only, from the sections SRS already shows) ---- */
static burn_sample g_hs;
static void hs_update(void) { burn_sample_now(&g_hs); }

static void fmt_uptime(char *out, size_t sz)
{
    char buf[64] = "";
    double up;
    long m, h, d;
    *out = 0;
    if (!rd_str("/proc/uptime", buf, sizeof buf)) return;
    up = atof(buf);
    m = (long)(up / 60) % 60; h = (long)(up / 3600) % 24; d = (long)(up / 86400);
    if (d) snprintf(out, sz, "%ld day%s %ld h", d, d == 1 ? "" : "s", h);
    else if (h) snprintf(out, sz, "%ld h %ld min", h, m);
    else snprintf(out, sz, "%ld min", m);
}

/* ---- temperature limits: each sensor's own where it publishes one ---- */

/* °C from a hwmon millidegree file, 0 when missing or not plausible */
static double rd_limit(const char *path)
{
    long v;
    return rd_long(path, &v) && v >= 40000 && v <= 150000 ? v / 1000.0 : 0;
}

/* highest value of a temp*_<kind> file of the first hwmon chip whose name starts with chip */
static double hwmon_limit(const char *chip, const char *kind)
{
    char **hw;
    int n = dir_list("/sys/class/hwmon", &hw), i, t;
    double best = 0;
    for (i = 0; i < n; i++) {
        char nm[64], p[512];
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", hw[i]);
        if (!rd_str(p, nm, sizeof nm) || strncmp(nm, chip, strlen(chip))) continue;
        for (t = 1; t <= 64; t++) {
            snprintf(p, sizeof p, "/sys/class/hwmon/%s/temp%d_%s", hw[i], t, kind);
            best = MAX(best, rd_limit(p));
        }
        if (best > 0) break;
    }
    dir_free(hw, n);
    return best;
}

/* The CPU's maximum operating temperature (where it starts slowing itself down).
   Intel's coretemp publishes it (temp*_crit / _max); AMD's k10temp does not, so for
   AMD desktop Ryzen it comes from AMD's specification for the model ("Max. Operating
   Temperature (Tjmax)" on amd.com). 0 = unknown. */
static double cpu_limit(const char **source)
{
    double l;
    char *info = NULL, *model = NULL;
    if ((l = hwmon_limit("coretemp", "crit")) > 0 || (l = hwmon_limit("coretemp", "max")) > 0) {
        *source = "the CPU's own limit (coretemp)";
        return l;
    }
    if (rd_all("/proc/cpuinfo", &info) >= 0) {
        char *m = strstr(info, "model name");
        if (m && (m = strchr(m, ':'))) model = g_strndup(m + 2, strcspn(m + 2, "\n"));
        free(info);
    }
    if (!model) return 0;
    static const struct { const char *re; double tj; } amd[] = {
        { "Ryzen [579] 7[89]\\d0X3D", 89 },                  /* 7800X3D, 7900X3D, 7950X3D */
        { "Ryzen 5 7600X3D", 89 },
        { "Ryzen [3579] 9\\d\\d0X3D", 95 },                  /* 9800X3D, 9900X3D, 9950X3D */
        { "Ryzen [3579] 5[5-8]00X3D", 90 },                   /* 5500X3D - 5800X3D */
        { "Ryzen [3579] [79]\\d\\d\\d(X|F)?( |$)", 95 },      /* Ryzen 7000 / 9000 desktop */
        { "Ryzen [3579] 5\\d\\d\\dG(E|T)?( |$)", 95 },        /* Ryzen 5000 G (APU) */
        { "Ryzen 5 5600X( |$)", 95 },                       /* the one Ryzen 5000 desktop part rated 95 °C */
        { "Ryzen [3579] 5\\d\\d\\dXT?( |$)", 90 },            /* Ryzen 5000 desktop */
        { "Ryzen [3579] 5\\d\\d\\d( |$)", 90 },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(amd) && !l; i++)
        if (g_regex_match_simple(amd[i].re, model, 0, 0)) l = amd[i].tj;
    g_free(model);
    if (l > 0) *source = "AMD's maximum for this processor model";
    return l;
}

/* the GPU junction (hotspot) sensor's own critical temperature (amdgpu temp2_crit) */
static double gpu_limit(void)
{
    char **c;
    int n = dir_list("/sys/class/drm", &c), i;
    double l = 0;
    for (i = 0; i < n && !l; i++) {
        char p[512], **h;
        int nh, j;
        long v;
        if (strncmp(c[i], "card", 4) || strchr(c[i], '-')) continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/gpu_busy_percent", c[i]);
        if (!rd_long(p, &v)) continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/hwmon", c[i]);
        nh = dir_list(p, &h);
        for (j = 0; j < nh && !l; j++) {
            snprintf(p, sizeof p, "/sys/class/drm/%s/device/hwmon/%s/temp2_crit", c[i], h[j]);
            if (!(l = rd_limit(p))) {
                snprintf(p, sizeof p, "/sys/class/drm/%s/device/hwmon/%s/temp1_crit", c[i], h[j]);
                l = rd_limit(p);
            }
        }
        dir_free(h, nh);
    }
    dir_free(c, n);
    return l;
}

/* a drive's own warning temperature (NVMe / drivetemp temp1_max), else its critical one minus 5 */
static double drive_limit(const char *dev)
{
    char d[64], p[512], **h;
    int nh, j;
    double l = 0;
    const char *b = strrchr(dev, '/') ? strrchr(dev, '/') + 1 : dev;
    snprintf(d, sizeof d, "%s", b);
    if (!strncmp(d, "nvme", 4)) {
        char *n = strchr(d + 4, 'n');   /* nvme2n1 -> controller nvme2 */
        if (n) *n = 0;
        snprintf(p, sizeof p, "/sys/class/nvme/%s", d);
    } else
        snprintf(p, sizeof p, "/sys/block/%s/device/hwmon", d);
    nh = dir_list(p, &h);
    for (j = 0; j < nh && !l; j++) {
        char q[700];
        if (strncmp(h[j], "hwmon", 5)) continue;
        snprintf(q, sizeof q, "%s/%s/temp1_max", p, h[j]);
        if (!(l = rd_limit(q))) {
            snprintf(q, sizeof q, "%s/%s/temp1_crit", p, h[j]);
            if ((l = rd_limit(q)) > 0) l -= 5;
        }
    }
    dir_free(h, nh);
    return l;
}

/* hot from `hot`, warm from `warm` */
static int temp_level(double x, double warm, double hot) { return x >= hot ? LV_BAD : x >= warm ? LV_WARN : LV_OK; }

typedef struct {
    int total, passed, failed, unknown;
    double tmax; char tdev[40];             /* warmest drive */
    double tw, tlim; char twdev[40];        /* drive closest to its own limit, and that limit (0 = generic) */
} smartsum;
static void smart_sum(smartsum *m)
{
    cap *c = cap_get("smart", 30000);
    guint i;
    int hcol = -1, tcol = -1, inrows = 0;
    memset(m, 0, sizeof *m);
    for (i = 0; i < c->rows->len; i++) {
        GPtrArray *r = g_ptr_array_index(c->rows, i);
        if (!inrows) {
            if (!strcmp(cell(r, 0), "Drive") && (hcol = row_col(r, "Health")) >= 0) { tcol = row_col(r, "Temperature"); inrows = 1; }
            continue;
        }
        if (!*cell(r, 0)) { if (m->total) break; continue; }
        if ((int)r->len <= hcol) break;
        m->total++;
        if (!strcmp(cell(r, hcol), "PASSED") || !strcmp(cell(r, hcol), "OK")) m->passed++;
        else if (strstr(cell(r, hcol), "FAIL")) m->failed++;
        else m->unknown++;
        if (tcol >= 0 && atof(cell(r, tcol)) > 0) {
            double t = atof(cell(r, tcol)), lim = drive_limit(cell(r, 0)), hot = lim > 0 ? lim : 70;
            if (t > m->tmax) { m->tmax = t; snprintf(m->tdev, sizeof m->tdev, "%s", cell(r, 0)); }
            if (!*m->twdev || t - hot > m->tw - (m->tlim > 0 ? m->tlim : 70)) {
                m->tw = t; m->tlim = lim; snprintf(m->twdev, sizeof m->twdev, "%s", cell(r, 0));
            }
        }
    }
}

typedef struct { char free[40], total[40]; double used; int ok; } volsum;
static void root_volume(volsum *v)
{
    cap *c = cap_get("volumes", 30000);
    GPtrArray *h = cap_row(c, "Drive and Path"), *r = cap_row(c, "/");
    memset(v, 0, sizeof *v);
    if (!h || !r) return;
    snprintf(v->free, sizeof v->free, "%s", cell(r, row_col(h, "Free")));
    snprintf(v->total, sizeof v->total, "%s", cell(r, row_col(h, "Total")));
    v->used = atof(cell(r, row_col(h, "Used"))) / 100.0;
    v->ok = *v->total != 0;
}

typedef struct { int chips, alarms; } hwsum;
static void hw_sum(hwsum *s)
{
    cap *c = cap_get("hw-status", 30000);
    guint i;
    int acol = -1, in = 0;
    memset(s, 0, sizeof *s);
    for (i = 0; i < c->rows->len; i++) {
        GPtrArray *r = g_ptr_array_index(c->rows, i);
        if (!in) { if (!strcmp(cell(r, 0), "Chip") && (acol = row_col(r, "Alarms")) >= 0) in = 1; continue; }
        if (!*cell(r, 0)) { if (s->chips) break; continue; }
        s->chips++;
        s->alarms += atoi(cell(r, acol));
    }
}

/* memory / CPU error counters: EDAC (ECC memory), HardwareCorrupted pages, kernel taint M (machine check) */
typedef struct { int edac, mce; long ce, ue, corrupt_kb; } errsum;
static void err_sum(errsum *e)
{
    char **mc;
    int n = dir_list("/sys/devices/system/edac/mc", &mc), i;
    long v;
    cap *c = cap_get("memory", 5000);
    memset(e, 0, sizeof *e);
    for (i = 0; i < n; i++) {
        char p[300];
        if (strncmp(mc[i], "mc", 2) || !g_ascii_isdigit(mc[i][2])) continue;
        e->edac = 1;
        snprintf(p, sizeof p, "/sys/devices/system/edac/mc/%s/ce_count", mc[i]);
        if (rd_long(p, &v)) e->ce += v;
        snprintf(p, sizeof p, "/sys/devices/system/edac/mc/%s/ue_count", mc[i]);
        if (rd_long(p, &v)) e->ue += v;
    }
    dir_free(mc, n);
    if (rd_long("/proc/sys/kernel/tainted", &v)) e->mce = (v >> 4) & 1;   /* taint flag M */
    e->corrupt_kb = (long)atof(cap_kv(c, "HardwareCorrupted"));
}

/* Intel CPUs count thermal throttling events; -1 when the CPU has no such counters */
static long throttle_count(void)
{
    long sum = -1, v;
    int i;
    for (i = 0; i < burn_ncpu(); i++) {
        char p[200];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/thermal_throttle/core_throttle_count", i);
        if (rd_long(p, &v)) sum = (sum < 0 ? 0 : sum) + v;
    }
    return sum;
}

static void fact_set(fact *f, const char *capt, const char *val, const char *tip)
{
    snprintf(f->cap, sizeof f->cap, "%s", capt);
    snprintf(f->val, sizeof f->val, "%s", val && *val ? val : "-");
    snprintf(f->tip, sizeof f->tip, "%s", tip ? tip : "");
    f->level = -1;
}

/* the distribution's name from the PC's os-release (inside Flatpak / Snap: the host's copy, not the runtime's); g_free it */
static char *os_pretty_name(void)
{
    char *txt = NULL, *pn = NULL, **l;
    int i;
    if (g_file_get_contents(sys_os_release(), &txt, NULL, NULL)) {
        l = g_strsplit(txt, "\n", -1);
        for (i = 0; l[i] && !pn; i++)
            if (g_str_has_prefix(l[i], "PRETTY_NAME=")) pn = g_shell_unquote(l[i] + 12, NULL);
        g_strfreev(l);
        g_free(txt);
    }
    return pn ? pn : g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
}

/* The key facts of a category in plain words: the page's summary tiles and the Overview cards. */
static int facts_for(int cat, fact *f, int max)
{
    int n = 0;
    char b[400], t[200];
#define F(c, v, tip) do { if (n < max) fact_set(&f[n++], c, v, tip); } while (0)
    switch (cat) {
    case CAT_CPU: {
        cap *c = cap_get("cpus", 60000);
        const char *topo = cap_kv(c, "Topology");
        long cores = num_before(topo, " core"), thr = num_before(topo, " logical"), pk = num_before(topo, " package");
        F("Model", sys_cpu_name(), "The processor's own name for itself (/proc/cpuinfo)");
        if (cores > 0 && thr > 0) snprintf(b, sizeof b, "%ld cores, %ld threads%s", cores, thr, pk > 1 ? " (several packages)" : "");
        else snprintf(b, sizeof b, "%s", topo);
        F("Cores", b, "Physical cores, and the threads (logical CPUs) they run at once");
        if (g_hs.cpu_mhz > 0) snprintf(b, sizeof b, "%.2f GHz", g_hs.cpu_mhz / 1000); else *b = 0;
        F("Speed now", b, "Clock of the fastest core right now (cpufreq). It changes all the time with the load.");
        snprintf(b, sizeof b, "%.0f %%", g_hs.cpu_load);
        F("Busy", b, "How busy all CPUs are together, since the last update");
        if (g_hs.cpu_temp > 0) snprintf(b, sizeof b, "%.0f °C", g_hs.cpu_temp); else snprintf(b, sizeof b, "no sensor");
        snprintf(t, sizeof t, "Hottest CPU temperature sensor (%s)", *g_hs.cpu_temp_name ? g_hs.cpu_temp_name : "k10temp / coretemp");
        F("Temperature", b, t);
        F("Frequency driver", cap_kv(c, "Frequency driver"), "The Linux driver that sets the CPU clock speed");
        F("Microcode", cap_kv(c, "Microcode"), "Version of the CPU's built-in firmware patch, loaded at boot");
        break;
    }
    case CAT_MEM: {
        cap *c = cap_get("memory", 5000);
        GPtrArray *r = cap_row(c, "System Physical Memory"), *s = cap_row(c, "System Paging File (swap)");
        const char *inst = cap_kv(c, "Installed (SMBIOS)"), *edac = cap_kv(c, "EDAC");
        F("Installed", *inst ? inst : cell(r, 3), "Memory the board reports, and how many slots are filled (SMBIOS)");
        before_paren(cap_kv(c, "Memory Speed"), b, sizeof b);
        snprintf(t, sizeof t, "The speed the memory runs at now: %s", cap_kv(c, "Memory Speed"));
        F("Speed", b, t);
        if (r) {
            snprintf(b, sizeof b, "%s  (%s of %s)", cell(r, 4), cell(r, 1), cell(r, 3));
            F("In use", b, "Memory used by programs now. Cache and buffers don't count: Linux frees them when programs need memory.");
            f[n - 1].level = atof(cell(r, 4)) / 100.0;
        }
        if (s) { snprintf(b, sizeof b, "%s of %s", cell(s, 1), cell(s, 3)); F("Swap in use", b, "Swap space (on disk or zram) used now, and its size"); }
        if (strstr(edac, "no memory controllers")) snprintf(b, sizeof b, "Not available (no ECC)");
        else snprintf(b, sizeof b, "%s", edac);
        F("Error checking", b, "ECC memory finds and corrects memory errors; Linux reports them through EDAC");
        break;
    }
    case CAT_BOARD: {
        cap *c = cap_get("machine", 60000);
        const char *bd = sys_board(), *bios = strstr(bd, " BIOS ");
        GPtrArray *br = cap_row_prefix(c, "BIOS "), *boot = cap_row(c, "System Boot");
        snprintf(b, sizeof b, "%.*s", (int)(bios ? (size_t)(bios - bd) : strlen(bd)), bd);
        F("Motherboard", b, "Board maker and model (SMBIOS)");
        if (bios) {
            char v[120];
            part(cell(br, 3), 0, v, sizeof v);
            snprintf(b, sizeof b, "%s%s%s", bios + 6, *v ? " - " : "", v);
            F("BIOS", b, "Firmware version and date, and who wrote it. Board makers publish newer versions on their support page.");
        }
        if (boot) {
            char a[100], s2[100];
            part(cell(boot, 3), 0, a, sizeof a);
            part(cell(boot, 3), 1, s2, sizeof s2);
            snprintf(b, sizeof b, "%s%s%s", a, *s2 ? ", " : "", s2);
            F("Firmware type", b, "UEFI or legacy BIOS boot, and whether Secure Boot is on");
            F("Last boot", cell(boot, 2), "What the firmware reported about the last start-up");
        }
        break;
    }
    case CAT_GPU: {
        cap *g = cap_get("gpu-info", 10000), *d = cap_get("graphics", 60000);
        char v1[100], v2[100];
        guint i;
        int nd = 0;
        F("Graphics card", cap_kv(g, "GPU"), "The graphics processor (GPU) and its product name");
        part(cap_kv(g, "VRAM"), 0, v1, sizeof v1);
        part(cap_kv(g, "VRAM"), 1, v2, sizeof v2);
        snprintf(b, sizeof b, "%s%s%s", v1, *v2 ? ", " : "", v2);
        F("Video memory", b, "Memory on the graphics card (VRAM) and how much of it is in use");
        part(cap_kv(g, "Kernel driver"), 0, v1, sizeof v1);
        F("Driver", v1, "The Linux kernel driver in use for this card");
        *b = 0;
        for (i = 0; i < d->rows->len; i++) {
            GPtrArray *r = g_ptr_array_index(d->rows, i);
            if (strcmp(cell(r, 0), "Resolution")) continue;
            if (!strcmp(cell(r, 1), "-") || !*cell(r, 1)) { nd++; continue; }
            if (nd++ && *b) g_strlcat(b, ", ", sizeof b);
            g_strlcat(b, cell(r, 1), sizeof b);
        }
        if (nd) { char x[400]; snprintf(x, sizeof x, "%d%s%s", nd, *b ? ": " : "", b); F("Displays", x, "Monitors that are on, and their resolution @ refresh rate (Hz)"); }
        if (g_hs.gpu_temp > 0) {
            snprintf(b, sizeof b, "%.0f °C, %.0f %% busy", g_hs.gpu_temp, g_hs.gpu_load);
            F("Temperature", b, "The GPU's hottest point (junction / hotspot sensor) and how busy it is");
        }
        part(cap_kv(g, "Architecture"), 0, v1, sizeof v1);
        F("Architecture", v1, "The chip family");
        break;
    }
    case CAT_STORAGE: {
        cap *d = cap_get("drives", 30000);
        smartsum m;
        volsum v;
        before_paren(cap_kv(d, "Drives"), b, sizeof b);
        F("Drives", b, "Physical drives (loop, zram and device-mapper devices left out)");
        smart_sum(&m);
        if (!m.total) snprintf(b, sizeof b, "No SMART data yet (Run as root)");
        else {
            snprintf(b, sizeof b, "%d PASSED", m.passed);
            if (m.failed) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, ", %d FAILED", m.failed); }
            if (m.unknown) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, ", %d can't report", m.unknown); }
        }
        F("Drive health", b, "The drives' own self-check (SMART). USB adapters usually can't pass it on.");
        root_volume(&v);
        if (v.ok) {
            snprintf(b, sizeof b, "%s free of %s", v.free, v.total);
            F("System disk ( / )", b, "Free space on the file system Linux runs from");
            f[n - 1].level = v.used;
        }
        if (m.tmax > 0) { snprintf(b, sizeof b, "%.0f °C (%s)", m.tmax, m.tdev); F("Warmest drive", b, "Highest drive temperature from SMART / the drive's own sensor"); }
        break;
    }
    case CAT_NET: {
        char **ifs;
        int ni = dir_list("/sys/class/net", &ifs), i, phys = 0, up = 0, virt = 0;
        char con[300] = "";
        for (i = 0; i < ni; i++) {
            char p[300], st[32] = "";
            long sp = 0;
            int wifi;
            if (!strcmp(ifs[i], "lo")) continue;
            snprintf(p, sizeof p, "/sys/class/net/%s/device", ifs[i]);
            if (!path_exists(p)) { virt++; continue; }
            phys++;
            snprintf(p, sizeof p, "/sys/class/net/%s/wireless", ifs[i]);
            wifi = path_exists(p);
            snprintf(p, sizeof p, "/sys/class/net/%s/operstate", ifs[i]);
            rd_str(p, st, sizeof st);
            if (strcmp(st, "up")) continue;
            up++;
            snprintf(p, sizeof p, "/sys/class/net/%s/speed", ifs[i]);
            if (!wifi) rd_long(p, &sp);
            if (*con) g_strlcat(con, ", ", sizeof con);
            if (wifi) snprintf(b, sizeof b, "%s (Wi-Fi)", ifs[i]);
            else if (sp >= 1000) snprintf(b, sizeof b, "%s (wired, %g Gbps)", ifs[i], sp / 1000.0);
            else if (sp > 0) snprintf(b, sizeof b, "%s (wired, %ld Mbps)", ifs[i], sp);
            else snprintf(b, sizeof b, "%s (wired)", ifs[i]);
            g_strlcat(con, b, sizeof con);
        }
        dir_free(ifs, ni);
        snprintf(b, sizeof b, "%d, %d connected", phys, up);
        F("Network adapters", b, "Network hardware (wired, Wi-Fi, USB); virtual adapters are counted separately");
        F("Connected", *con ? con : "none", "Adapters with a link now, and the link speed of wired ones");
        snprintf(b, sizeof b, "%d", virt);
        F("Virtual adapters", b, "Bridges, VPNs, containers and virtual machines' networks");
        break;
    }
    case CAT_SENSORS: {
        hwsum h;
        if (g_hs.cpu_temp > 0) {
            snprintf(b, sizeof b, "%.0f °C", g_hs.cpu_temp);
            snprintf(t, sizeof t, "Hottest CPU sensor (%s)", g_hs.cpu_temp_name);
            F("CPU", b, t);
        }
        if (g_hs.gpu_temp > 0) { snprintf(b, sizeof b, "%.0f °C", g_hs.gpu_temp); F("Graphics (hotspot)", b, "The GPU's hottest point (junction sensor)"); }
        if (g_hs.sio_temp > 0) {
            snprintf(b, sizeof b, "%.0f °C", g_hs.sio_temp);
            snprintf(t, sizeof t, "Hottest motherboard sensor (%s)", g_hs.sio_name);
            F("Motherboard", b, t);
        }
        hw_sum(&h);
        snprintf(b, sizeof b, "%d", h.chips);
        F("Sensor chips", b, "Hardware monitor chips Linux can read (hwmon)");
        snprintf(b, sizeof b, "%d", h.alarms);
        F("Alarm flags", b, "Alarms the monitor chips raise for out-of-range readings; 0 is normal");
        break;
    }
    case CAT_DEVICES: {
        srs_dev *d = NULL;
        int np = srs_devices(BUS_PCI, &d), nu;
        free(d);
        d = NULL;
        nu = srs_devices(BUS_USB, &d);
        free(d);
        snprintf(b, sizeof b, "%d", np < 0 ? 0 : np);
        F("PCI devices", b, "Chips and cards on the PCI Express bus, including the ones built into the CPU and board");
        snprintf(b, sizeof b, "%d", nu < 0 ? 0 : nu);
        F("USB devices", b, "USB devices, including the hubs built into the PC");
        break;
    }
    case CAT_OS: {
        cap *c = cap_get("windows", 60000);
        struct utsname u;
        char *pn = os_pretty_name(), a[60], s2[60];
        F("Distribution", pn, "The Linux distribution (/etc/os-release)");
        g_free(pn);
        if (!uname(&u)) { F("Kernel", u.release, "The running Linux kernel"); F("Architecture", u.machine, NULL); }
        part(cap_kv(c, "Linux Desktop Session"), 0, a, sizeof a);
        part(cap_kv(c, "Linux Desktop Session"), 1, s2, sizeof s2);
        snprintf(b, sizeof b, "%s%s%s%s", a, *s2 ? " (" : "", s2, *s2 ? ")" : "");
        F("Desktop", b, "Desktop environment and display system (Wayland or X11)");
        fmt_uptime(b, sizeof b);
        F("Up time", b, "Time since the last start-up");
        break;
    }
    default: break;
    }
#undef F
    return n;
}

/* ---- "Is my PC OK?" ---- */
typedef struct { const char *name; int level; char text[300], tip[400]; const char *item; int show; } check;

static void checks_collect(check *c)
{
    smartsum m;
    volsum v;
    hwsum h;
    errsum e;
    long thr = throttle_count();
    GPtrArray *mr;
    int i;
    memset(c, 0, sizeof(check) * NCHECK);
    for (i = 0; i < NCHECK; i++) { c[i].show = 1; c[i].level = LV_UNK; }

    c[0].name = "CPU temperature"; c[0].item = "sensors";
    {
        const char *src = "a general limit (this CPU's own maximum is not known)";
        double lim = cpu_limit(&src), hot = lim > 0 ? lim - 2 : 95, warm = lim > 0 ? lim - 10 : 85;
        if (g_hs.cpu_temp > 0) {
            double x = g_hs.cpu_temp;
            c[0].level = temp_level(x, warm, hot);
            snprintf(c[0].text, sizeof c[0].text, "%.0f °C - %s", x, x >= hot ? "at its limit. The CPU is slowing itself down to stay cool; check the cooler and airflow."
                     : x >= warm ? "warm. Fine under heavy load; if it stays this high when idle, check the cooler." : "normal");
        } else snprintf(c[0].text, sizeof c[0].text, "No CPU temperature sensor found (k10temp / coretemp not loaded?)");
        if (lim > 0)
            snprintf(c[0].tip, sizeof c[0].tip, "Hottest CPU sensor (%s). Limit %.0f °C, from %s. OK below %.0f °C, warm %.0f-%.0f °C, at the limit from %.0f °C.",
                     *g_hs.cpu_temp_name ? g_hs.cpu_temp_name : "none", lim, src, warm, warm, hot - 1, hot);
        else
            snprintf(c[0].tip, sizeof c[0].tip, "Hottest CPU sensor (%s). This CPU's maximum is not known, so %s is used: OK below 85 °C, warm 85-94 °C, hot from 95 °C.",
                     *g_hs.cpu_temp_name ? g_hs.cpu_temp_name : "none", src);
    }

    c[1].name = "Graphics temperature"; c[1].item = "gpu-temp";
    {
        double lim = gpu_limit(), hot = lim > 0 ? lim - 5 : 105, warm = lim > 0 ? lim - 15 : 95;
        if (g_hs.gpu_temp > 0) {
            double x = g_hs.gpu_temp;
            c[1].level = temp_level(x, warm, hot);
            snprintf(c[1].text, sizeof c[1].text, "%.0f °C hotspot - %s", x, x >= hot ? "close to its limit. Check the card's fans and the case airflow."
                     : x >= warm ? "warm. Normal for a short heavy game or benchmark." : "normal");
        } else snprintf(c[1].text, sizeof c[1].text, "No graphics temperature sensor found");
        if (lim > 0)
            snprintf(c[1].tip, sizeof c[1].tip, "The GPU's hottest point (junction sensor), which runs hotter than the edge. The card's own critical "
                     "temperature is %.0f °C. OK below %.0f °C, warm %.0f-%.0f °C, close to the limit from %.0f °C.", lim, warm, warm, hot - 1, hot);
        else
            snprintf(c[1].tip, sizeof c[1].tip, "The GPU's hottest point (junction sensor). The card publishes no limit, so a general one is used: "
                     "OK below 95 °C, warm 95-104 °C, hot from 105 °C.");
    }

    smart_sum(&m);
    c[2].name = "Drive health (SMART)"; c[2].item = "smart";
    if (!m.total || m.passed + m.failed == 0) {
        if (srs_runenv_no_root()) snprintf(c[2].text, sizeof c[2].text, "Cannot be checked inside the %s sandbox: reading the drives' self-checks needs root.", srs_runenv_get()->sb_name);
        else snprintf(c[2].text, sizeof c[2].text, "Not checked yet. Use Menu > Run as root once to read the drives' self-checks.");
    } else if (m.failed) {
        c[2].level = LV_BAD;
        snprintf(c[2].text, sizeof c[2].text, "%d drive%s report%s FAILED - back up the data on %s now.", m.failed, m.failed > 1 ? "s" : "",
                 m.failed > 1 ? "" : "s", m.failed > 1 ? "them" : "it");
    } else {
        c[2].level = LV_OK;
        snprintf(c[2].text, sizeof c[2].text, "%d drive%s passed%s", m.passed, m.passed > 1 ? "s" : "",
                 m.unknown ? "; USB drives can't report SMART" : "");
    }
    snprintf(c[2].tip, sizeof c[2].tip, "Each drive's own health self-test (SMART overall assessment), from srs-root's cached smartctl / nvme data.");

    c[3].name = "Drive temperature"; c[3].item = "smart";
    if (m.tmax > 0) {
        /* judged by the drive closest to its own warning temperature */
        double hot = m.tlim > 0 ? m.tlim : 70, warm = hot - 10;
        c[3].level = temp_level(m.tw, warm, hot);
        if (c[3].level == LV_OK)
            snprintf(c[3].text, sizeof c[3].text, "Warmest %.0f °C (%s) - normal", m.tmax, m.tdev);
        else
            snprintf(c[3].text, sizeof c[3].text, "%.0f °C (%s) - %s", m.tw, m.twdev, c[3].level == LV_BAD
                     ? "at the drive's own warning temperature; it may slow down. Add airflow or a heatsink." : "warm, getting near the drive's own limit");
    } else snprintf(c[3].text, sizeof c[3].text, "No drive temperatures yet");
    snprintf(c[3].tip, sizeof c[3].tip, "Each drive is compared with its own warning temperature (NVMe / drivetemp temp1_max) where it publishes one, "
             "otherwise with 70 °C. Warm from 10 °C below that.");

    err_sum(&e);
    c[4].name = "Hardware errors"; c[4].item = "memory";
    if (e.mce || e.ue || e.corrupt_kb) {
        c[4].level = LV_BAD;
        snprintf(c[4].text, sizeof c[4].text, "%s%s%s", e.mce ? "The processor reported a hardware error (machine check) since start-up. " : "",
                 e.ue ? "Uncorrected memory errors were found. " : "", e.corrupt_kb ? "Linux has taken faulty memory pages out of use." : "");
    } else if (e.ce) {
        c[4].level = LV_WARN;
        snprintf(c[4].text, sizeof c[4].text, "%ld corrected memory error%s (ECC fixed them). A few are harmless; many point to a failing stick.", e.ce, e.ce > 1 ? "s" : "");
    } else {
        c[4].level = LV_OK;
        snprintf(c[4].text, sizeof c[4].text, "None reported%s", e.edac ? "" : " (memory errors are only counted with ECC memory)");
    }
    snprintf(c[4].tip, sizeof c[4].tip, "Kernel taint flag M (machine check), EDAC error counters (ECC memory) and HardwareCorrupted pages in /proc/meminfo.");

    root_volume(&v);
    c[5].name = "Free disk space"; c[5].item = "volumes";
    if (v.ok) {
        c[5].level = v.used >= 0.97 ? LV_BAD : v.used >= 0.90 ? LV_WARN : LV_OK;
        snprintf(c[5].text, sizeof c[5].text, "%s free on the system disk (%.0f %% used)%s", v.free, v.used * 100,
                 v.used >= 0.90 ? " - running low; updates may fail when it is full." : "");
    } else if (srs_runenv_get()->sandbox) snprintf(c[5].text, sizeof c[5].text, "Cannot be checked inside the %s sandbox: the system disk is hidden from SRS.", srs_runenv_get()->sb_name);
    else snprintf(c[5].text, sizeof c[5].text, "Could not read the system disk");
    snprintf(c[5].tip, sizeof c[5].tip, "The file system mounted at /. Low from 90 %% used, critical from 97 %%.");

    c[6].name = "Memory in use"; c[6].item = "memory";
    /* fetched here, not earlier: other checks call cap_get() and may refresh the cached "memory" item */
    mr = cap_row(cap_get("memory", 5000), "System Physical Memory");
    if (mr) {
        double l = atof(cell(mr, 4));
        c[6].level = l >= 95 ? LV_BAD : l >= 90 ? LV_WARN : LV_OK;
        snprintf(c[6].text, sizeof c[6].text, "%.0f %% (%s of %s)%s", l, cell(mr, 1), cell(mr, 3),
                 l >= 90 ? " - nearly full; programs may slow down or be closed." : "");
    } else snprintf(c[6].text, sizeof c[6].text, "Could not read the memory figures");
    snprintf(c[6].tip, sizeof c[6].tip, "Memory used by programs. Nearly full from 90 %%.");

    hw_sum(&h);
    c[7].name = "Sensor alarms"; c[7].item = "hw-status";
    if (h.chips) {
        c[7].level = h.alarms ? LV_WARN : LV_OK;
        if (h.alarms) snprintf(c[7].text, sizeof c[7].text, "%d alarm flag%s set by the monitor chips - see Sensors > Hardware status", h.alarms, h.alarms > 1 ? "s" : "");
        else snprintf(c[7].text, sizeof c[7].text, "No alarms from %d sensor chip%s", h.chips, h.chips > 1 ? "s" : "");
    } else snprintf(c[7].text, sizeof c[7].text, "No hardware monitor chips found");
    snprintf(c[7].tip, sizeof c[7].tip, "Alarm flags the hwmon chips set when a reading leaves its limits.");

    c[8].name = "CPU throttling"; c[8].item = "cpu-clocks";
    if (thr < 0) c[8].show = 0;   /* only Intel CPUs count throttling events */
    else {
        c[8].level = thr ? LV_WARN : LV_OK;
        if (thr) snprintf(c[8].text, sizeof c[8].text, "Slowed down %ld time%s since start-up because it was too hot", thr, thr > 1 ? "s" : "");
        else snprintf(c[8].text, sizeof c[8].text, "Never slowed down by heat since start-up");
    }
    snprintf(c[8].tip, sizeof c[8].tip, "Thermal throttling events counted by the CPU (thermal_throttle/core_throttle_count).");

    c[9].name = "Boot Check"; c[9].item = "bootcheck";   /* 4.3: what is stored for this start-up only (no reading here) */
    {
        int lv = bootcheck_overview_row(c[9].text, sizeof c[9].text);
        if (lv == -2) c[9].show = 0;   /* nothing stored for this start-up */
        else c[9].level = lv == 0 ? LV_OK : lv == 1 ? LV_WARN : lv == 2 ? LV_BAD : LV_UNK;
    }
    snprintf(c[9].tip, sizeof c[9].tip, "This start-up's stored Boot Check snapshot compared with your good settings, and how the last start-up "
             "ended. Details opens the Boot Check page.");
}

/* ---- widgets ---- */
static GtkWidget *label_cls(const char *text, const char *cls, float xalign)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    if (cls) {
        char **v = g_strsplit(cls, " ", -1), **p;
        for (p = v; *p; p++) gtk_style_context_add_class(gtk_widget_get_style_context(l), *p);
        g_strfreev(v);
    }
    return l;
}

static const char *icon_pick(const char *list)
{
    static char out[8][96];
    static int k;
    char **v = g_strsplit(list, "|", -1), **p;
    GtkIconTheme *th = gtk_icon_theme_get_default();
    const char *r = NULL;
    k = (k + 1) % 8;
    for (p = v; *p; p++) if (gtk_icon_theme_has_icon(th, *p)) { r = *p; break; }
    snprintf(out[k], sizeof out[k], "%s", r ? r : v[g_strv_length(v) - 1]);
    g_strfreev(v);
    return out[k];
}

static void set_level_class(GtkWidget *w, int level)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    gtk_style_context_remove_class(sc, "srs-ok");
    gtk_style_context_remove_class(sc, "srs-warn");
    gtk_style_context_remove_class(sc, "srs-bad");
    gtk_style_context_remove_class(sc, "srs-unk");
    gtk_style_context_add_class(sc, level == LV_OK ? "srs-ok" : level == LV_WARN ? "srs-warn" : level == LV_BAD ? "srs-bad" : "srs-unk");
}

static swin *home_cur_tab(void)
{
    GtkWidget *page;
    if (!g_home || g_home->cur == CAT_OVERVIEW || !g_home->nb[g_home->cur]) return NULL;
    page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(g_home->nb[g_home->cur]), gtk_notebook_get_current_page(GTK_NOTEBOOK(g_home->nb[g_home->cur])));
    return page ? g_object_get_data(G_OBJECT(page), "swin") : NULL;
}

/* 2.4.1: the ten "Benchmark: <mode>" items (benchmark-ac ... benchmark-pp) are the Mode list of the CPU Benchmarks tab,
   so the window does not list them as items of their own (tabs, menus, search); sysreport-search and reports keep them */
static int item_retired(const char *id)
{
    return id && !strncmp(id, "benchmark-", 10) && strlen(id) == 12;
}

static int cat_of_id(const char *id)
{
    char base[64];
    const srs_item *s;
    const char *g;
    int c, i;
    snprintf(base, sizeof base, "%.*s", (int)strcspn(id, ":"), id);
    for (c = 1; c < CAT_N; c++)
        for (i = 0; g_cats[c].tabs[i]; i++) if (!strcmp(base, g_cats[c].tabs[i])) return c;
    s = srs_section_find(base);
    g = s && s->group ? s->group : "";
    if (!strcmp(g, "cpu")) return CAT_CPU;
    if (!strcmp(g, "machine"))
        return !strncmp(base, "dimm", 4) || !strncmp(base, "spd", 3) || !strncmp(base, "mem", 3) || !strcmp(base, "physical") ||
               !strncmp(base, "numa", 4) ? CAT_MEM : CAT_BOARD;
    if (!strcmp(g, "sensors")) return CAT_SENSORS;
    if (!strcmp(g, "storage")) return CAT_STORAGE;
    if (!strcmp(g, "network")) return CAT_NET;
    if (!strcmp(g, "os")) return CAT_OS;
    if (!strcmp(g, "gpu")) return CAT_GPU;
    if (!strcmp(g, "bus")) return CAT_DEVICES;
    if (!strcmp(g, "tools") && (!strncmp(base, "benchmark", 9) || !strncmp(base, "ipi", 3) || !strcmp(base, "latency") ||
                                !strcmp(base, "srs-pi") || !strcmp(base, "crypto-bench") || !strcmp(base, "prime-sieve") ||
                                !strcmp(base, "bench-history") || !strcmp(base, "cache-memory") || !strcmp(base, "storage-bench") ||
                                !strcmp(base, "os-latency") || !strcmp(base, "cpu-compute") || !strcmp(base, "everyday-work") ||
                                !strcmp(base, "net-bench") || !strcmp(base, "gpu-bench") || !strcmp(base, "gpu-burnin") || !strcmp(base, "gpu-compare") ||
                                !strcmp(base, "burnin") || !strcmp(base, "cpu-stress") || !strcmp(base, "core-cycler") || !strcmp(base, "co-search") || !strcmp(base, "memory-test"))) return CAT_BENCH;
    return CAT_TOOLS;
}

/* ---- section tabs (an embedded panel: same swin, text view and render() as a classic panel) ---- */
/* a tab comes on screen: draw it the first time (live items every time), start its refresh timer */
static void on_tab_map(GtkWidget *v, gpointer d)
{
    swin *t = d;
    (void)v;
    t->shown = 1;
    if (!t->rendered || t->own_ms > 0) render(t);
    t->rendered = 1;
    live_start(t);
}
static void on_tab_unmap(GtkWidget *v, gpointer d) { swin *t = d; (void)v; t->shown = 0; if (t->timer) { g_source_remove(t->timer); t->timer = 0; } }
static void on_tab_destroy(GtkWidget *p, gpointer d)
{
    swin *t = d;
    (void)p;
    mem_giveback();
    if (t->timer) g_source_remove(t->timer);
    if (t->commit_id) g_source_remove(t->commit_id);
    if (t->scratch) g_object_unref(t->scratch);
    if (t->rec) g_array_free(t->rec, TRUE);
    if (t->bm_rec) g_array_free(t->bm_rec, TRUE);
    g_free(t->plain);
    { int b; for (b = 0; b < TS_MAXBLK; b++) g_free(t->blk_head[b]); }
    g_ptr_array_remove(g_wins, t);
    g_free(t);
}
/* Copy on a tab not drawn yet (Startup shows its manager first, Problems and errors its page): draw it, then copy -
   3.1: Problems and errors' report is copied when its logs are in (they are read in a worker thread) */
static void tab_copy(swin *t)
{
    if (!t->rendered) {
        render(t);
        t->rendered = 1;
        if (t->commit_id) { g_source_remove(t->commit_id); commit_idle(t); }
    }
    if (pr_waiting(t)) t->copy_wait = 1;
    else copy_all(t);
}
static void on_tab_btn(GtkButton *b, gpointer d)
{
    swin *t = d;
    const char *tg = g_object_get_data(G_OBJECT(b), "target");
    if (!strcmp(tg, "!pop")) open_section(t->id);
    else if (!strcmp(tg, "!root")) run_root();
    else if (!strcmp(tg, "!resetview")) tbl_reset(t);
    else if (!strcmp(tg, "!copy") && (!t->rendered || pr_waiting(t))) tab_copy(t);   /* not drawn yet (Startup shows its manager first) */
    else do_target(t, tg);
}
/* 4.3: Where Interrupts Land's Show all: every device interrupt instead of the 10 busiest (the item drawn again at once) */
static void on_irq_all(GtkToggleButton *b, gpointer d)
{
    swin *t = d;
    t->show_all = gtk_toggle_button_get_active(b);
    if (t->rendered) render(t);
}
static void on_tab_live(GObject *sw, GParamSpec *ps, gpointer d)
{
    swin *t = d;
    (void)ps;
    t->paused = !gtk_switch_get_active(GTK_SWITCH(sw));
    live_start(t);
}

/* one entry of a tab's button row */
static void tb_add(GtkWidget *tb, GtkWidget *w)
{
    gtk_box_pack_start(GTK_BOX(tb), w, FALSE, FALSE, 0);
}

/* a tab-bar button: icon and text; the text shortens ("Ref...") in a narrow window instead of widening it, the
   tooltip still says what it does */
static GtkWidget *tool_btn(swin *t, const char *icon, const char *label, const char *target, const char *tip)
{
    GtkWidget *b = gtk_button_new(), *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4), *l = gtk_label_new_with_mnemonic(label);
    if (icon) gtk_box_pack_start(GTK_BOX(hb), gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON), FALSE, FALSE, 0);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), b);
    gtk_box_pack_start(GTK_BOX(hb), l, TRUE, TRUE, 0);
    gtk_widget_set_halign(hb, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(b), hb);
    gtk_widget_show_all(hb);   /* the button may be hidden with no_show_all: its child must still be shown */
    gtk_widget_set_tooltip_text(b, tip);
    g_object_set_data(G_OBJECT(b), "target", (gpointer)target);
    g_signal_connect(b, "clicked", G_CALLBACK(on_tab_btn), t);
    return b;
}

static GtkWidget *tab_label_new(swin *t);
static void tabs_changed(int cat);
static int g_tabs_busy;   /* pages being (re)built: don't treat it as the user's edit */

/* the page's tab for an item, or NULL */
static swin *tab_find(int cat, const char *id, int *index)
{
    GtkNotebook *nb = GTK_NOTEBOOK(g_home->nb[cat]);
    int i, n = gtk_notebook_get_n_pages(nb);
    for (i = 0; i < n; i++) {
        swin *x = g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(nb, i)), "swin");
        if (x && !strcmp(x->id, id)) { if (index) *index = i; return x; }
    }
    return NULL;
}

/* ---- tool tabs (2.3.1): on the Benchmarks & Stress page each tool is a tab of its own, its controls and live results
   in the page itself (Classic View keeps the separate windows). The same builders as the windows (build_burn,
   build_bench), into the tab's box. "on" = converted; the others still open their window. ---- */
typedef struct { const char *id; wkind k; int sub, on; } toolitem;
static const toolitem g_toolitems[] = {
    { "burnin", W_BURN, 3, 1 },             { "core-cycler", W_CYCLER, 0, 1 },           { "co-search", W_COSEARCH, 0, 1 },   { "memory-test", W_MEMTEST, 0, 1 },   { "benchmark", W_BENCH, BK_BENCH, 1 },        { "cache-memory", W_BENCH, BK_CACHEMEM, 1 },
    { "storage-bench", W_BENCH, BK_STORAGE, 1 }, { "os-latency", W_BENCH, BK_OSLAT, 1 },   { "cpu-compute", W_BENCH, BK_COMPUTE, 1 },
    { "everyday-work", W_BENCH, BK_WORK, 1 }, { "net-bench", W_BENCH, BK_NET, 1 },         { "gpu-bench", W_BENCH, BK_GPU, 1 },
    { "gpu-compare", W_BENCH, BK_GPUCOMPARE, 1 }, { "srs-pi", W_BENCH, BK_PI, 1 },          { "crypto-bench", W_BENCH, BK_CRYPTO, 1 },
    { "prime-sieve", W_BENCH, BK_PRIME, 1 }, { "ipi-delay", W_BENCH, BK_IPI, 1 },          { "latency", W_BENCH, BK_LAT, 1 },
};
static const toolitem *tool_item(const char *id)
{
    size_t i;
    for (i = 0; i < sizeof g_toolitems / sizeof g_toolitems[0]; i++) if (!strcmp(g_toolitems[i].id, id)) return &g_toolitems[i];
    return NULL;
}
static const toolitem *tool_item_of(wkind k, int sub)
{
    size_t i;
    for (i = 0; i < sizeof g_toolitems / sizeof g_toolitems[0]; i++)
        if (g_toolitems[i].k == k && (k == W_BURN || g_toolitems[i].sub == sub)) return &g_toolitems[i];
    return NULL;
}
/* the old CPU Stress and GPU Burnin items are the Stress & Burnin tab */
static const char *tool_alias(const char *id) { return !strcmp(id, "cpu-stress") || !strcmp(id, "gpu-burnin") ? "burnin" : id; }

/* a tool that is running a load right now (W_BURN: CPU or GPU part; W_BENCH: a run that Stop can end) */
static int tool_busy(const swin *t)
{
    if (!t) return 0;
    if (t->kind == W_BURN) return burn_active() || burn_gpu_running();
    if (t->kind == W_BENCH) return t->running && t->cancelp;
    if (t->kind == W_CYCLER) return cycler_tab_busy();
    if (t->kind == W_COSEARCH) return co_search_tab_busy();
    if (t->kind == W_MEMTEST) return memtest_tab_busy();
    return 0;
}
static void tool_stop(swin *t)
{
    if (t->kind == W_CYCLER) cycler_tab_stop();   /* 3.2: never blocks; SRS waits for it after the main loop (cycler_tab_shutdown) */
    else if (t->kind == W_COSEARCH) co_search_tab_stop();   /* 4.0 A: never blocks (co_search_tab_shutdown waits after the main loop) */
    else if (t->kind == W_MEMTEST) memtest_tab_stop();   /* 4.0: the same (memtest_tab_shutdown) */
    else if (t->kind == W_BURN) { burn_stop(); burn_tick(&t->st); burn_saved(t); }
    else if (t->kind == W_BENCH && t->running && t->cancelp) *t->cancelp = 1;
}
/* leaving a tool tab (another tab, another page, closing the window) while it runs: stop it, or stay. 1 = stay */
static int tool_leave_guard(swin *t, const char *where)
{
    GtkWidget *d;
    char title[200];
    int r;
    if (!tool_busy(t)) return 0;
    item_title(t->id, title, sizeof title);
    if (getenv("SRS_TEST_LEAVE_ANSWER") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) {   /* tests: stop / keep without a click */
        int stop = !strcmp(getenv("SRS_TEST_LEAVE_ANSWER"), "stop");
        fprintf(stderr, "SRS-TEST: leave guard: %s is still running -> %s\n", title, stop ? "stop" : "keep");
        if (!stop) return 1;
        tool_stop(t);
        if (t->kind == W_COSEARCH && (!strncmp(where, "close", 5) || !strncmp(where, "quit", 4))) { co_search_tab_close_when_done(g_home->w->win); return 1; }
        return 0;
    }
    d = gtk_message_dialog_new(GTK_WINDOW(g_home->w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               "%s is still running", title);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Stop it and %s, or keep it running and stay here?", where);
    gtk_dialog_add_buttons(GTK_DIALOG(d), "_Keep running", GTK_RESPONSE_CANCEL, "_Stop it", GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (r != GTK_RESPONSE_OK) return 1;
    tool_stop(t);
    /* 4.0 A: a CO search's window stays until its start values are confirmed back (a not confirmed return must be seen) */
    if (t->kind == W_COSEARCH && (!strncmp(where, "close", 5) || !strncmp(where, "quit", 4))) { co_search_tab_close_when_done(g_home->w->win); return 1; }
    return 0;
}
/* a running tool tab on page cat (-1 = any page) */
static swin *page_running_tab(int cat)
{
    int c, i, n;
    if (!g_home) return NULL;
    for (c = cat < 0 ? 1 : cat; c < CAT_N && (cat < 0 || c == cat); c++) {
        GtkNotebook *nb = g_home->nb[c] ? GTK_NOTEBOOK(g_home->nb[c]) : NULL;
        if (!nb) continue;
        n = gtk_notebook_get_n_pages(nb);
        for (i = 0; i < n; i++) {
            swin *x = g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(nb, i)), "swin");
            if (tool_busy(x)) return x;
        }
    }
    return NULL;
}
static swin *bench_running_tab(void) { return page_running_tab(-1); }
static gboolean bench_back_idle(gpointer d)
{
    swin *t = d;
    int at;
    if (g_home && g_ptr_array_find(g_wins, t, NULL) && tab_find(t->cat, t->id, &at))
        gtk_notebook_set_current_page(GTK_NOTEBOOK(g_home->nb[t->cat]), at);
    return G_SOURCE_REMOVE;
}
/* another tab of the Benchmarks & Stress page: the tool being left may not keep loading the PC unseen without a yes */
static void on_bench_switch(GtkNotebook *nb, GtkWidget *child, guint n, gpointer d)
{
    int cur = gtk_notebook_get_current_page(nb);   /* still the old tab (this handler runs before the switch) */
    swin *old = cur >= 0 ? g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(nb, cur)), "swin") : NULL;
    (void)child; (void)n; (void)d;
    if (g_tabs_busy || !old || old == g_object_get_data(G_OBJECT(child), "swin")) return;
    if (tool_leave_guard(old, "switch tabs")) g_idle_add(bench_back_idle, old);
}

/* Copy and Guide at the end of the tool's own control row (no extra row: the results get the height) */
static void tool_tail(swin *t, GtkWidget *row)
{
    static const char *const lab[2] = { "Copy", "Guide" }, *const tgt[2] = { "!copy", "!guide" };
    int i;
    for (i = 1; i >= 0; i--) {
        GtkWidget *b = sbtn(lab[i]);
        g_object_set_data(G_OBJECT(b), "target", (gpointer)tgt[i]);
        g_signal_connect(b, "clicked", G_CALLBACK(on_btn), t);
        gtk_widget_set_tooltip_text(b, i ? "Open the user guide at this tool (F1)" : "Copy all of the results text");
        gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
    }
}

/* 3.2: what the Core Cycler tab needs of this window (cycler_gui.h) */
static int cycler_may_start(GtkWindow *parent, char *why, size_t n)
{
    if (g_bench_busy || burn_active() || burn_gpu_running()) {
        snprintf(why, n, "%s is running; wait for it or press Stop on its page.",
                 burn_active() || burn_gpu_running() ? "Stress & Burnin" : g_load_name ? g_load_name : "A benchmark");
        return 0;
    }
    if (gtr_running(NULL, NULL, 0)) { snprintf(why, n, "An SRS Burner search is running - wait for it or press Stop on its page."); return 0; }
    if (!terms_ok(parent)) { snprintf(why, n, "the load test terms were not agreed (Terms... below the controls)."); return 0; }
    if (!load_lock_ok(parent)) { snprintf(why, n, "another SRS benchmark is running (see bench.lock); wait for it."); return 0; }
    return 1;
}
/* 4.0: what the Memory Test tab needs of this window (memtest_gui.h). The same-window checks of cycler_may_start stay; the cycler's
   own bench.lock question is replaced by lg_ask(LG_MEMTEST): another SRS's benchmark is asked about once, naming it */
static int memtest_may_start(GtkWindow *parent, char *why, size_t n)
{
    char gw[400], q[500];
    if (g_bench_busy || burn_active() || burn_gpu_running()) {
        snprintf(why, n, "%s is running; wait for it or press Stop on its page.",
                 burn_active() || burn_gpu_running() ? "Stress & Burnin" : g_load_name ? g_load_name : "A benchmark");
        return 0;
    }
    if (gtr_running(NULL, NULL, 0)) { snprintf(why, n, "An SRS Burner search is running - wait for it or press Stop on its page."); return 0; }
    if (!terms_ok(parent)) { snprintf(why, n, "the load test terms were not agreed (Terms... below the controls)."); return 0; }
    if (lg_ask(LG_MEMTEST, gw, sizeof gw)) {
        const char *t = getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") ? getenv("SRS_TEST_CONFIRM_ANSWER") : NULL;   /* tests: yes / no without a click */
        int ok;
        snprintf(q, sizeof q, "%s Start anyway?", gw);
        if (t) { fprintf(stderr, "SRS-TEST: confirm: memtest-ask: %s -> %s\n", q, t); ok = !strcmp(t, "yes"); }
        else {
            GtkWidget *d;
            /* MNEMONIC-MENU: memtest-ask */
            d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", q);
            gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL);
            gtk_dialog_add_button(GTK_DIALOG(d), "Start anyway", GTK_RESPONSE_YES);
            /* MNEMONIC-END */
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Two loads at once skew each other's results (and add up the heat). "
                                                     "Wait for the other one to finish, or start anyway.");
            gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
            ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES;
            gtk_widget_destroy(d);
        }
        if (!ok) { snprintf(why, n, "you chose not to start while another SRS benchmark is running."); return 0; }
    }
    return 1;
}
static void memtest_changed(int running)
{
    if (running) bench_lock_take("Memory Test");   /* released by load_ui_update once nothing runs */
    load_ui_update();
}
static void memtest_guide(void)
{
    swin *w = g_home ? tab_find(CAT_BENCH, "memory-test", NULL) : NULL;
    if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && getenv("SRS_TEST_GUIDE_STANDIN")) {   /* tests: say where the guide would open */
        const char *id = w ? guide_item(w) : NULL, *an = id ? srs_guide_anchor(id) : NULL;
        fprintf(stderr, "SRS-TEST: guide: %s -> %s\n", id ? id : "-", an ? an : "-");
        return;
    }
    open_guide(w);
}
static void memtest_save_settings(void) { settings_save(); }
/* a masked copy of a report as Options > Redact masks saved reports (Save report and Copy report of Memory Test) */
static char *memtest_redacted(const char *txt)
{
    char *r;
    int prev = srs_redact;   /* put back as it was, never a hard 0 */
    srs_redact_refresh();
    srs_redact = g_opt_redact;
    r = srs_redact_text(txt);
    srs_redact = prev;
    if (r) return r;
    {   /* NULL is "nothing to mask" or out of memory (the fail-open line closed in save_masked): tell them apart, as it does */
        void *probe = g_try_malloc(1);
        if (!probe) return NULL;
        g_free(probe);
    }
    return g_strdup(txt);
}
static void cycler_changed(int running)
{
    if (running) bench_lock_take("Core Cycler");   /* released by load_ui_update once nothing runs */
    load_ui_update();
}
static void cycler_guide(void) { open_guide(g_home ? tab_find(CAT_BENCH, "core-cycler", NULL) : NULL); }
static int cycler_redact(void) { return g_opt_redact; }   /* the Core Cycler's saved summary follows Options > Redact */
/* 4.0 A: what the CO Search tab needs of this window (co_search_gui.h). Another process's bench.lock is NOT refused here: the tab's Start asks
   first (lg_ask), as the matrix says; the other loads of this window are */
static int co_may_start(GtkWindow *parent, char *why, size_t n)
{
    if (g_bench_busy || burn_active() || burn_gpu_running()) {
        snprintf(why, n, "%s is running; wait for it or press Stop on its page.",
                 burn_active() || burn_gpu_running() ? "Stress & Burnin" : g_load_name ? g_load_name : "A benchmark");
        return 0;
    }
    if (gtr_running(NULL, NULL, 0)) { snprintf(why, n, "An SRS Burner search is running - wait for it or press Stop on its page."); return 0; }
    if (!terms_ok(parent)) { snprintf(why, n, "the load test terms were not agreed (Terms... below the controls)."); return 0; }
    return 1;
}
static void co_changed(int running)
{
    if (running) bench_lock_take("CO Search");   /* released by load_ui_update once nothing runs */
    load_ui_update();
}
static void co_guide(void) { open_guide(g_home ? tab_find(CAT_BENCH, "co-search", NULL) : NULL); }
static void co_gates(void) { load_ui_update(); }
static GtkWidget *header_menu_new(void);
/* tests: Menu > Copy This Tab, as its click does (the header menu built and its entry activated) */
static int cycler_menu_copy(void)
{
    GtkWidget *menu = header_menu_new(), *found = NULL;
    GList *l, *kids;
    g_object_ref_sink(menu);
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data) && gtk_menu_item_get_label(l->data) && !strcmp(gtk_menu_item_get_label(l->data), "_Copy This Tab")) found = l->data;
    g_list_free(kids);
    if (found) gtk_menu_item_activate(GTK_MENU_ITEM(found));
    gtk_widget_destroy(menu);
    g_object_unref(menu);
    return found != NULL;
}

/* 3.2: SIGTERM / SIGHUP / SIGINT (a shutdown, a restart, a logout, Ctrl+C in the terminal): a Core Cycler run of this
   window ends as Stop ends it, so its record says "stopped" - never "running", which after a restart would read as a
   crash of the core under test. Runs in the main loop (also inside a dialog's own loop); waits the 1-3 s cc_stop takes.
   Then SRS ends BY THE SIGNAL, as before 3.2: no atexit handler runs, so an SRS Burner tuning session is not ended with
   "keep" - the GPU service puts the card's start values back, as after any kill (gpu_tune_gui.c end_at_exit).
   With no Core Cycler run going here (none, and no Stop under way) it does nothing else: the signal's default action at
   once, exactly as before 3.2. Known edge: the handler runs from the main loop, so while a run goes a main loop that
   hangs never sees the signal - SRS then needs SIGKILL (the record stays "running", as after any kill) */
static gboolean on_quit_signal(gpointer d)
{
    int sig = GPOINTER_TO_INT(d), chk = ctw_checks_busy(), run = cycler_tab_running() || memtest_tab_running() || chk, corun = co_search_tab_running();
    if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1"))
        fprintf(stderr, "SRS-TEST: signal %d: %s\n", sig, run ? (chk ? "stopping a CPU check" : "stopping the Core Cycler / Memory Test run") : corun ? "stopping the CO search" : "no Core Cycler run, default action");
    if (run || corun) {
        cycler_tab_shutdown();
        co_search_tab_shutdown();   /* 4.0 A: the record says "stopped" (the wait for the service runs in a thread of its own) */
        memtest_tab_shutdown();   /* 4.0 B */
        ctw_checks_stop();   /* 4.0 C: a CPU check of the CPU Tuning window ends as Stop ends it (its record says "stopped") */
        perf_tray_shutdown();   /* take the meter icons off the tray */
    }
    if (cpw_shutdown) cpw_shutdown();   /* 4.0 D: a live CPU session of the CPU Tuning window ends (start values back, cpu-write.lock freed); nothing without one */
    slog_gui_shutdown();   /* 4.2.1: a sensor log ends with its summary written; nothing without one */
    fflush(NULL);
    signal(sig, SIG_DFL);
    raise(sig);
    _exit(128 + sig);   /* (not reached) */
    return G_SOURCE_REMOVE;
}

static gboolean burn_autostart(gpointer data);
static swin *tool_tab_new(int cat, const toolitem *ti, int select, int pos)
{
    GtkNotebook *nb = GTK_NOTEBOOK(g_home->nb[cat]);
    GtkWidget *page;
    swin *t = g_new0(swin, 1);
    int i;
    t->kind = ti->k;
    t->sub = ti->k == W_BURN ? 0 : ti->sub;
    t->embedded = 1;
    t->cat = cat;
    t->win = g_home->w->win;   /* dialogs open over the main window */
    snprintf(t->id, sizeof t->id, "%s", ti->id);
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_container_set_border_width(GTK_CONTAINER(page), 2);
    gtk_style_context_add_class(gtk_widget_get_style_context(page), "srs-compact");
    g_object_set_data(G_OBJECT(page), "swin", t);
    t->page = page;
    if (t->kind == W_COSEARCH) {   /* 4.0 A: the CO Search: its own controls, table and buttons (co_search_gui.c) */
        static const co_search_hooks h = { co_may_start, co_changed, load_running, co_guide, clip_redacted, cycler_menu_copy, co_gates };
        GtkWidget *cy, *ctl;
        co_search_tab_hooks(&h);
        cy = co_search_tab_build();
        if ((ctl = g_object_get_data(G_OBJECT(cy), "srs-controls"))) terms_notice(ctl);
        gtk_box_pack_start(GTK_BOX(page), cy, TRUE, TRUE, 0);
    } else if (t->kind == W_CYCLER) {   /* 3.2: the Core Cycler: its own controls, table and buttons (cycler_gui.c) */
        static const cycler_hooks h = { cycler_may_start, cycler_changed, load_running, cycler_guide, clip_redacted, cycler_menu_copy, cycler_redact };
        GtkWidget *cy, *ctl;
        cycler_tab_hooks(&h);
        cy = cycler_tab_build();
        if ((ctl = g_object_get_data(G_OBJECT(cy), "srs-controls"))) terms_notice(ctl);
        gtk_box_pack_start(GTK_BOX(page), cy, TRUE, TRUE, 0);
    } else if (t->kind == W_MEMTEST) {   /* 4.0: Memory Test: its own controls, boxes, log and buttons (memtest_gui.c) */
        static const memtest_hooks h = { memtest_may_start, memtest_changed, load_running, memtest_guide, clip_redacted, cycler_menu_copy, memtest_save_settings, memtest_redacted };
        GtkWidget *mt, *ctl;
        memtest_tab_hooks(&h);
        mt = memtest_tab_build();
        if ((ctl = g_object_get_data(G_OBJECT(mt), "srs-controls"))) terms_notice(ctl);
        gtk_box_pack_start(GTK_BOX(page), mt, TRUE, TRUE, 0);
    } else {
        {   /* the controls scroll sideways in a narrow window instead of widening it; the results below get the rest */
            GtkWidget *ctl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2), *sc = gtk_scrolled_window_new(NULL, NULL);
            if (t->kind == W_BURN) build_burn(t, ctl); else build_bench(t, ctl);
            if (t->kind == W_BENCH && t->bm_status && gtk_widget_get_parent(t->bm_status) == gtk_widget_get_parent(t->bm_run)) {
                g_object_ref(t->bm_status);   /* the status on its own line, so Run and Stop always show */
                gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(t->bm_status)), t->bm_status);
                gtk_label_set_xalign(GTK_LABEL(t->bm_status), 0);
                gtk_box_pack_start(GTK_BOX(ctl), t->bm_status, FALSE, FALSE, 0);
                g_object_unref(t->bm_status);
            }
            terms_notice(ctl);
            if (t->kind == W_BENCH && t->bm_mode) {   /* the long mode names end in "..." */
                GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(t->bm_mode)), *c;
                for (c = cells; c; c = c->next) if (GTK_IS_CELL_RENDERER_TEXT(c->data)) g_object_set(c->data, "ellipsize", PANGO_ELLIPSIZE_END, "width-chars", 36, NULL);
                g_list_free(cells);
            }
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
            gtk_container_add(GTK_CONTAINER(sc), ctl);
            gtk_box_pack_start(GTK_BOX(page), sc, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(page), make_view(t), TRUE, TRUE, 0);
        if (t->kind == W_BURN || (t->kind == W_BENCH && (t->sub == BK_IPI || t->sub == BK_LAT))) {
            t->plot = gtk_drawing_area_new();
            gtk_widget_set_size_request(t->plot, -1, t->kind == W_BURN ? 110 : 150);
            g_signal_connect(t->plot, "draw", G_CALLBACK(draw_plot), t);
            gtk_box_pack_start(GTK_BOX(page), t->plot, FALSE, FALSE, 0);
        }
        tool_tail(t, gtk_widget_get_parent(t->kind == W_BURN ? t->b_start : t->bm_run));
    }
    g_signal_connect(page, "destroy", G_CALLBACK(on_destroy), t);   /* closing the tab stops its run, like closing the window */
    g_ptr_array_add(g_wins, t);
    gtk_widget_show_all(page);
    i = gtk_notebook_insert_page(nb, page, NULL, pos);
    tab_label_new(t);
    gtk_notebook_set_tab_reorderable(nb, page, TRUE);
    if (t->kind == W_BURN) {
        burn_preset(t, ti->sub);
        burn_timer(t);
        g_signal_connect(t->view, "map", G_CALLBACK(on_burn_map), t);
        t->timer = g_timeout_add(1000, burn_timer, t);
        if (getenv("SRS_TEST_BURN_AUTOSTART")) g_timeout_add(1500, burn_autostart, t);
    } else if (t->kind == W_BENCH) {
        srs_out o;
        gctx g;
        out_begin(t, &o, &g, NULL);
        if (t->sub == BK_BENCH || !strcmp(t->id, "numa-speeds")) srs_section_render(srs_section_find(t->sub == BK_BENCH ? "benchmark" : t->id), &o);
        else if (!bench_show_last(t->sub == BK_STORAGE ? st_result(t) : bk_result(t->sub, -1), &o)) so_note(&o, "Not run yet. Press Run.");
    }
    if (select) gtk_notebook_set_current_page(nb, i);
    return t;
}

/* a tool opened from the main window, the tray or the menu entries: its tab (preset: Stress & Burnin's starting layout) */
static int tool_open_tab(wkind k, int sub, int preset)
{
    const toolitem *ti = tool_item_of(k, sub);
    swin *t;
    if (!g_home || !ti || !ti->on) return 0;
    home_go(CAT_BENCH);
    t = tab_add_at(CAT_BENCH, ti->id, 1, 0, -1);
    if (t && t->kind == W_BURN && preset >= 0) burn_preset(t, preset);
    gtk_window_present(GTK_WINDOW(g_home->w->win));
    return t != NULL;
}

/* open tools as tabs of the new main window, unless a classic window asked (its buttons and menu keep their windows) */
static int tool_inline_ok(void)
{
    guint i;
    if (!g_home) return 0;
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        if (!x->embedded && x->kind != W_HOME && x->win && gtk_window_is_active(GTK_WINDOW(x->win))) return 0;
    }
    return 1;
}

/* Quit (Menu, Ctrl+Q, the tray's Quit SRS): a tool tab still running asks first. 1 = go ahead */
static int srs_quit_ok(void)
{
    swin *t = g_home ? bench_running_tab() : NULL;
    if (t && tool_leave_guard(t, "quit SRS")) return 0;
    if (g_home && !t && co_search_tab_running()) {   /* M-7: a CO search's Stop is already being collected: the window waits, as on close (never gone before the red line can show) */
        gtk_window_present(GTK_WINDOW(g_home->w->win));
        co_search_tab_close_when_done(g_home->w->win);
        return 0;
    }
    return !(ctw_checks_busy() && ctwc_ask_stop("quit SRS"));   /* 4.0 C: a CPU check of the CPU Tuning window asks too */
}

/* closing (or hiding) the new main window while a tool tab runs: 1 = keep the window */
static int home_close_guard(GtkWidget *win)
{
    swin *t;
    const char *where = g_opt_close_tray && tray_active() ? "hide the window" : "close SRS";
    if (!g_home || win != g_home->w->win) return 0;
    t = bench_running_tab();
    if (!t && co_search_tab_running()) return 1;   /* a CO search's Stop is being collected: the window waits */
    if (t && tool_leave_guard(t, where)) return 1;
    return ctw_checks_busy() && ctwc_ask_stop(where);   /* 4.0 C: a running CPU check asks too (Stop it / Keep running) */
}

/* the IR Blaster tab: greyed while no dongle is plugged in (its Remotes view checks every 2 s) */
static void strip_rebuild(int cat);
static void tab_dim(swin *t)
{
    GtkStyleContext *sc;
    if (!t->tabtxt) return;
    sc = gtk_widget_get_style_context(t->tabtxt);
    if (t->absent) gtk_style_context_add_class(sc, "dim-label"); else gtk_style_context_remove_class(sc, "dim-label");
}
static void ir_tab_state(int state, gpointer d)
{
    swin *t = d;
    int was = t->absent;
    t->absent = state == IR_ABSENT;
    tab_dim(t);
    if (was != t->absent && t->page && gtk_widget_get_parent(t->page)) strip_rebuild(t->cat);
}

/* the SRS Burner tab: its card was read again (after a change, Refresh): the report too, and the orange dot on the label */
static void gtune_tab_changed(int modified, gpointer d)
{
    swin *t = d;
    int was = t->modded;
    t->modded = modified > 0;
    if (!t->page || !gtk_widget_get_parent(t->page)) return;   /* still being built: tab_label_new comes after */
    if (t->rendered) render(t);
    if (was != t->modded && t->tablbl) tab_label_new(t);
}

/* temp: opened from the item list, search, Details or a lookup (not kept); pos -1 = at the end */
static swin *tab_add_at(int cat, const char *id, int select, int temp, int pos)
{
    GtkNotebook *nb = GTK_NOTEBOOK(g_home->nb[cat]);
    const srs_item *it = srs_section_find(id);
    GtkWidget *page, *bar, *src, *tb;
    swin *t;
    char s[600];
    int i;
    if (!strcmp(id, "numa-speeds")) {   /* 2.3.1: NUMA memory speed runs the Memory Latency benchmark right here */
        static const toolitem numa = { "numa-speeds", W_BENCH, BK_LAT, 1 };
        if ((t = tab_find(cat, id, &i))) { if (select) gtk_notebook_set_current_page(nb, i); return t; }
        return tool_tab_new(cat, &numa, select, pos);
    }
    if (cat == CAT_BENCH) {
        const toolitem *ti;
        id = tool_alias(id);
        if ((ti = tool_item(id)) && ti->on) {
            if ((t = tab_find(cat, id, &i))) { if (select) gtk_notebook_set_current_page(nb, i); return t; }
            (void)temp;
            return tool_tab_new(cat, ti, select, pos);
        }
    }
    if ((t = tab_find(cat, id, &i))) {
        if (!temp && t->temp) { t->temp = 0; tab_label_new(t); tabs_changed(cat); }   /* kept from now on */
        if (select) gtk_notebook_set_current_page(nb, i);
        return t;
    }
    t = g_new0(swin, 1);
    t->kind = W_SECTION;
    t->embedded = 1;
    t->cat = cat;
    t->win = g_home->w->win;
    snprintf(t->id, sizeof t->id, "%s", id);
    t->own_ms = it && it->live_ms > 0 ? (it->live_ms < 500 ? 500 : it->live_ms) : 0;
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    g_object_set_data(G_OBJECT(page), "swin", t);
    t->page = page;

    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(bar), "srs-tool");
    gtk_style_context_add_class(gtk_widget_get_style_context(bar), "srs-tabbar");
    snprintf(s, sizeof s, "Source: %s", it && it->linux_src ? it->linux_src : "-");
    src = label_cls(s, "dim-label srs-cap", 0);
    gtk_label_set_ellipsize(GTK_LABEL(src), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(src, TRUE);
    snprintf(s, sizeof s, "Item [%s] - data from %s%s", id, it && it->linux_src ? it->linux_src : "-",
             it && it->needs_root ? ". Some of it needs root data (Run as root)." : "");
    gtk_widget_set_tooltip_text(src, s);
    gtk_box_pack_start(GTK_BOX(bar), src, TRUE, TRUE, 4);
    tb = bar;   /* the buttons follow on the same row; their texts shorten in a narrow window (tool_btn) */
    /* MNEMONIC-MENU: benchmarks-page, tools-page, item-tab, quick-tune, problems-page (the tab bar shares the window with the launchers; Reset view has
       no Alt+letter: there are not enough letters, and sorting is done with the mouse) */
    if (it && it->needs_root && !so_root_file("collected.txt"))
        tb_add(tb, tool_btn(t, "dialog-password-symbolic", "Needs root data...", "!root",
                           "Parts of this item can only be read as root. Collect them once with one password prompt (read-only)."));
    if (t->own_ms > 0) {
        GtkWidget *sw = gtk_switch_new(), *ll = gtk_label_new_with_mnemonic("_Live");
        snprintf(s, sizeof s, "Refresh this view every %.1f s while it is shown. Menu > Options > Update interval changes the rate for all views.",
                 (g_update_ms > 0 ? g_update_ms : t->own_ms) / 1000.0);
        gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
        gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
        gtk_label_set_mnemonic_widget(GTK_LABEL(ll), sw);
        gtk_widget_set_tooltip_text(sw, s);
        gtk_widget_set_tooltip_text(ll, s);
        g_signal_connect(sw, "notify::active", G_CALLBACK(on_tab_live), t);
        {
            GtkWidget *lv = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);   /* the label and its switch stay together */
            gtk_box_pack_start(GTK_BOX(lv), ll, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(lv), sw, FALSE, FALSE, 4);
            tb_add(tb, lv);
        }
    }
    /* MNEMONIC-END */
    if (!strcmp(id, "sensors")) {   /* MNEMONIC-MENU: item-tab (the Sensors tab only) */
        tb_add(tb, tool_btn(t, NULL, "_Zero", "!zero", "Start the minimum and maximum columns again from now"));
        tb_add(tb, tool_btn(t, NULL, "_Hide unused", "!hide", "Hide or show sensors that read nothing (press again to show them)"));
        tb_add(tb, slog_gui_button());   /* 4.2.1: the CSV sensor log (sensor_log_gui.c; no Alt+letter is free) */
    }   /* MNEMONIC-END */
    if (!strcmp(id, "irqmap")) {   /* 4.3: Where Interrupts Land - the 10 busiest, or every device interrupt (no Alt+letter, like Reset view) */
        GtkWidget *cb = gtk_check_button_new_with_label("Show all");
        const char *ts = getenv("SRS_TESTING");
        gtk_widget_set_tooltip_text(cb, "List every device interrupt, not only the 10 busiest");
        g_object_set_data(G_OBJECT(cb), "target", (gpointer)"!irqall");   /* (its name in the tests' button list) */
        g_signal_connect(cb, "toggled", G_CALLBACK(on_irq_all), t);
        tb_add(tb, cb);
        if (ts && !strcmp(ts, "1") && getenv("SRS_TEST_IRQMAP_SHOW_ALL")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cb), TRUE);   /* tests: switched on */
    }
    /* MNEMONIC-MENU: benchmarks-page, tools-page, item-tab, quick-tune, problems-page, bootcheck-page */
    t->reset_btn = tool_btn(t, "view-sort-ascending-symbolic", "Reset view", "!resetview",
                            "Put the tables back in the item's own order. Click a column heading to sort by it: "
                            "first click smallest or A first (\u25B2), second click largest or Z first (\u25BC).");
    gtk_widget_set_no_show_all(t->reset_btn, TRUE);
    tb_add(tb, t->reset_btn);
    tb_add(tb, tool_btn(t, "view-refresh-symbolic", "Re_fresh", "!refresh", "Read this item again now (F5)"));
    tb_add(tb, tool_btn(t, "edit-copy-symbolic", "_Copy", "!copy",
                       "Copy all of this text. With Options > Redact on, serials, UUIDs, MACs and the computer name are masked."));
    tb_add(tb, tool_btn(t, "help-browser-symbolic", "_Guide", "!guide", "Open the user guide at this item: what each value means (F1)"));
    tb_add(tb, tool_btn(t, "view-dual-symbolic", "Open in _window", "!pop",
                       "Open this item as a classic SRS panel with its SIV-style button row"));
    if (!strcmp(id, "about"))   /* 4.2 C (no Alt+letter: every letter of it is taken on these pages, like Reset view) */
        tb_add(tb, tool_btn(t, "web-browser-symbolic", "Report a Problem...", "!report",
                           "How to report a problem: opens SRS's GitHub page where you choose a form (asks first; sends nothing)"));
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(page), bar, FALSE, FALSE, 0);
    if (!strcmp(id, "sensors")) gtk_box_pack_start(GTK_BOX(page), slog_gui_status(), FALSE, FALSE, 2);   /* 4.2.1: the sensor log's line */
    {
        GtkWidget *sw = make_view(t);
        gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_NONE);
        if (!strcmp(id, "ir-blaster")) {   /* IR Blaster: the remotes and codes (learn, send; shown first), and the report */
            GtkWidget *st = gtk_stack_new(), *ss = gtk_stack_switcher_new();
            gtk_stack_set_homogeneous(GTK_STACK(st), FALSE);
            gtk_stack_add_titled(GTK_STACK(st), ir_manager_new(ir_tab_state, t), "remotes", "Remotes");
            gtk_stack_add_titled(GTK_STACK(st), sw, "report", "Report");
            gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(ss), GTK_STACK(st));
            gtk_widget_set_tooltip_text(ss, "Remotes (where the tab opens): learn, name and send codes with the IR blaster. Report: the "
                                            "IR Blaster item as text, read-only (what Copy and Save Report give).");
            gtk_box_pack_start(GTK_BOX(bar), ss, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(bar), ss, 1);
            gtk_box_pack_start(GTK_BOX(page), st, TRUE, TRUE, 0);
        } else if (!strcmp(id, "gpu-tuning")) {   /* 3.0: SRS Burner: Try a setting (shown first) and the read-only report */
            GtkWidget *st = gtk_stack_new(), *ss = gtk_stack_switcher_new(), *xrow;
            gtk_stack_set_homogeneous(GTK_STACK(st), FALSE);
            GtkWidget *srch[BS_AX_N], *prof, *quick;
            t->tool = gtune_tool_new(gtune_tab_changed, t);
            /* the four searches (3.0 phases 6, 8, 9): one word each on the tab (the full name heads each page). Seven tabs with
               "Safe undervolt", "Safe overclock", "Best efficiency" and "Best VRAM speed" made the window 1704 pixels wide; with
               these and the buttons as wide as their names (.srs-burner-tabs) it is 1493 */
            srch[BS_AX_VOLTAGE] = gtune_search_new(t->tool, BS_AX_VOLTAGE);   /* Find a safe undervolt */
            srch[BS_AX_CLOCK] = gtune_search_new(t->tool, BS_AX_CLOCK);       /* Find a safe overclock */
            srch[BS_AX_POWER] = gtune_search_new(t->tool, BS_AX_POWER);       /* Find best efficiency */
            srch[BS_AX_VRAM] = gtune_search_new(t->tool, BS_AX_VRAM);         /* Find best VRAM speed */
            prof = gtune_profiles_new(t->tool);                               /* 3.0: profiles, Save for LACT, start-up */
            /* (owner, after the RTM build) Quick tune first: the card now, one plan with Test... and Find best... per setting - a
               front end for the pages below, which stay as they are */
            quick = gtune_quick_new(t->tool, srch, prof);
            gtk_stack_add_titled(GTK_STACK(st), quick, "quick", "Quick tune");
            gtk_stack_add_titled(GTK_STACK(st), t->tool, "tune", "Try a setting");
            gtk_stack_add_titled(GTK_STACK(st), srch[BS_AX_VOLTAGE], "search", "Undervolt");
            gtk_stack_add_titled(GTK_STACK(st), srch[BS_AX_CLOCK], "overclock", "Overclock");
            gtk_stack_add_titled(GTK_STACK(st), srch[BS_AX_POWER], "efficiency", "Efficiency");
            gtk_stack_add_titled(GTK_STACK(st), srch[BS_AX_VRAM], "vram", "VRAM speed");
            gtk_stack_add_titled(GTK_STACK(st), prof, "profiles", "Profiles");
            gtk_stack_add_titled(GTK_STACK(st), sw, "report", "Report");
            /* (third Fable check L11) Quick tune is for AMD cards in this version: with an NVIDIA card the tab opens on Try a setting */
            if (gtune_quick_for_nvidia(quick)) gtk_stack_set_visible_child_name(GTK_STACK(st), "tune");
            xrow = gtune_expert_new(st);   /* 3.0: the expert pages' own second row (hidden unless Options > Show expert GPU pages) */
            gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(ss), GTK_STACK(st));
            gtune_expert_switcher(ss);     /* (their pages have no title: no empty buttons on the first row) */
            gtk_style_context_add_class(gtk_widget_get_style_context(ss), "srs-burner-tabs");
            gtk_widget_set_tooltip_text(ss, "Quick tune (where the tab opens; with an NVIDIA card: Try a setting): the card now and one plan, with Test... and Find best... for every "
                                            "setting, Preview, Apply..., profiles and LACT. Try a setting: the \"Modified from stock\" badge, the agreement, one row per "
                                            "setting, Apply with a warning for every change, and the go-back buttons. Undervolt and "
                                            "Overclock (Find a safe undervolt, Find a safe overclock): a search step by step with GPU Burnin, its live table, plot, result and "
                                            "history. Efficiency (Find best efficiency): a table of lower power limits, the best work per watt. VRAM "
                                            "speed (Find best VRAM speed): the memory clock step by step with GPU Burnin's VRAM pattern and a bandwidth probe, "
                                            "and the bandwidth at each memory clock. Report: the SRS "
                                            "Burner item as text, read-only (what Copy and Save Report give).");
            gtk_box_pack_start(GTK_BOX(bar), ss, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(bar), ss, 1);
            gtk_box_pack_start(GTK_BOX(page), xrow, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(page), st, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(page), gtune_live_new(), FALSE, FALSE, 0);   /* 3.0: the live strip under every page (read only) */
        } else if (!strcmp(id, "problems")) {   /* 3.1: Problems and errors - the list and its explanations (shown first) and the report */
            GtkWidget *st = gtk_stack_new(), *ss = gtk_stack_switcher_new();
            gtk_stack_set_homogeneous(GTK_STACK(st), FALSE);
            gtk_stack_add_titled(GTK_STACK(st), explain_page_new(open_item), "problems", "Problems");
            gtk_stack_add_titled(GTK_STACK(st), sw, "report", "Report");
            t->stack = st;
            gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(ss), GTK_STACK(st));
            gtk_widget_set_tooltip_text(ss, "Problems (where the tab opens): the PC's warnings and errors with filters, each explained in plain words, "
                                            "and a box to explain any line. Report: the Problems and errors item as text, read-only (what Copy and "
                                            "Save Report give; a saved report removes identifiers).");
            gtk_box_pack_start(GTK_BOX(bar), ss, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(bar), ss, 1);
            gtk_box_pack_start(GTK_BOX(page), st, TRUE, TRUE, 0);
        } else if (!strcmp(id, "bootcheck")) {   /* 4.3: Boot Check - the page (shown first; --gui-open=bootcheck) and the report */
            GtkWidget *st = gtk_stack_new(), *ss = gtk_stack_switcher_new();
            gtk_stack_set_homogeneous(GTK_STACK(st), FALSE);
            gtk_stack_add_titled(GTK_STACK(st), bootcheck_page_new(), "bootcheck", "Boot Check");
            gtk_stack_add_titled(GTK_STACK(st), sw, "report", "Report");
            gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(ss), GTK_STACK(st));
            gtk_widget_set_tooltip_text(ss, "Boot Check (where the tab opens): how the last start-up ended, what changed since your good settings "
                                            "and since the previous start-up, These are my good settings, Keep, Show older boots and the "
                                            "notification options. Report: the Boot Check item as text, read-only (what Copy and Save Report give).");
            gtk_box_pack_start(GTK_BOX(bar), ss, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(bar), ss, 1);
            gtk_box_pack_start(GTK_BOX(page), st, TRUE, TRUE, 0);
        } else if (!strcmp(id, "startup")) {   /* Startup: the report (read-only, shown first) and the manager (switches, Undo, Add) */
            GtkWidget *st = gtk_stack_new(), *ss = gtk_stack_switcher_new();
            gtk_stack_set_homogeneous(GTK_STACK(st), FALSE);
            gtk_stack_add_titled(GTK_STACK(st), sw, "report", "Report");   /* the first child: the tab opens on it */
            gtk_stack_add_titled(GTK_STACK(st), startup_manage_page(), "manage", "Manage");
            /* choosing Manage opens The Big Top on Startup Apps (the one startup manager since 2.5) */
            g_signal_connect(st, "notify::visible-child-name", G_CALLBACK(on_startup_stack), NULL);
            gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(ss), GTK_STACK(st));
            gtk_widget_set_tooltip_text(ss, "Report (where the tab opens): the Startup programs item as text, read-only (what Copy and "
                                            "Save Report give). Manage: opens The Big Top > Performance > Startup Apps, where startup items are turned "
                                            "off and on, added and removed.");
            gtk_box_pack_start(GTK_BOX(bar), ss, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(bar), ss, 1);   /* first, right after the source line */
            gtk_box_pack_start(GTK_BOX(page), st, TRUE, TRUE, 0);
        } else gtk_box_pack_start(GTK_BOX(page), sw, TRUE, TRUE, 0);
    }
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(t->view), 10);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(t->view), 8);
    g_signal_connect(t->view, "map", G_CALLBACK(on_tab_map), t);
    g_signal_connect(t->view, "unmap", G_CALLBACK(on_tab_unmap), t);
    g_signal_connect(page, "destroy", G_CALLBACK(on_tab_destroy), t);
    g_ptr_array_add(g_wins, t);

    t->temp = temp;
    gtk_widget_show_all(page);
    if (t->stack && getenv("SRS_TEST_PROBLEMS_REPORT") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1"))
        gtk_stack_set_visible_child_name(GTK_STACK(t->stack), "report");   /* tests: Problems and errors opens on its Report */
    i = gtk_notebook_insert_page(nb, page, NULL, pos);
    tab_label_new(t);
    if (t->tool) { render(t); t->rendered = 1; }   /* SRS Burner opens on Try a setting: its report (Copy, the badge line) is drawn at once */
    gtk_notebook_set_tab_reorderable(nb, page, TRUE);
    if (select) gtk_notebook_set_current_page(nb, i);
    return t;
}

static swin *tab_add(int cat, const char *id, int select) { return tab_add_at(cat, id, select, 1, -1); }

/* ---- navigation ---- */
static void facts_update(int cat);
static void ov_update(void);

static void home_subtitle(const char *extra)
{
    char s[400];
    if (!g_home) return;
    snprintf(s, sizeof s, "%s%s%s", g_cats[g_home->cur].title, extra && *extra ? "  -  " : "", extra ? extra : "");
    gtk_header_bar_set_subtitle(GTK_HEADER_BAR(g_home->hb), s);
}

static void home_go(int cat)
{
    GtkListBoxRow *r;
    if (!g_home || cat < 0 || cat >= CAT_N) return;
    r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(g_home->side), cat);
    if (r) gtk_list_box_select_row(GTK_LIST_BOX(g_home->side), r);
}

/* tests only (tests/cpu-tuning-gui-test.sh, its script command "procbtn"; cpu_tuning_gui.c reaches it through a weak declaration): the main window
   goes to the Processor page and its "CPU Tuning..." button is clicked as a user would. 1 = clicked (shown on the page), 0 = not there or not shown */
static GtkWidget *test_find_named(GtkWidget *w, const char *name)
{
    GList *l, *k;
    GtkWidget *hit = NULL;
    if (!w) return NULL;
    if (!g_strcmp0(gtk_widget_get_name(w), name)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !hit; k = k->next) hit = test_find_named(k->data, name);
    g_list_free(l);
    return hit;
}
int srs_test_proc_cputune(void)
{
    GtkWidget *b;
    if (!getenv("SRS_TESTING") || strcmp(getenv("SRS_TESTING"), "1") || !g_home) return 0;
    home_go(CAT_CPU);
    while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
    b = test_find_named(g_home->w->win, "srs-proc-cputune");
    if (!b || !gtk_widget_get_mapped(b) || !gtk_widget_is_sensitive(b)) return 0;
    gtk_button_clicked(GTK_BUTTON(b));
    return 1;
}

static int g_side_back;   /* home_go back to the Benchmarks & Stress page after "Keep running" */
static void on_side_row(GtkListBox *lb, GtkListBoxRow *row, gpointer d)
{
    int c;
    (void)lb; (void)d;
    if (!row || !g_home) return;
    c = gtk_list_box_row_get_index(row);
    if (c != g_home->cur && !g_side_back) {   /* leaving a page with a tool that still runs: stop it, or stay */
        swin *t = page_running_tab(g_home->cur);
        if (t && tool_leave_guard(t, "leave this page")) { int back = g_home->cur; g_side_back = 1; home_go(back); g_side_back = 0; return; }
    }
    g_home->cur = c;
    gtk_stack_set_visible_child_name(GTK_STACK(g_home->stack), g_cats[c].name);
    home_subtitle(NULL);
    if (c == CAT_OVERVIEW) ov_update(); else facts_update(c);
}

static void open_item(const char *id)
{
    int cat;
    if (!g_home) { open_section(id); return; }
    cat = cat_of_id(id);
    home_go(cat);
    tab_add(cat, id, 1);
    gtk_window_present(GTK_WINDOW(g_home->w->win));
}

/* 3.0: the expert VRM page (menu entry, --gui-open=gputune-vrm): the SRS Burner tab open_item raised goes to it - in the
   new window that window's shown tab, not just the newest one (phase 12 triple check); its warning comes first */
static void open_expert_vrm(void)
{
    open_item("gpu-tuning");
    gtune_expert_go_in(g_home ? g_home->w->win : NULL, "vrm");
}

/* 3.1 (design 2.3): Explain an Error... (the menu, the Classic Menu, the tray, --gui-open=explain): Operating system >
   Problems and errors on its Problems page, the keyboard in the Explain a line box. The box is only in the main window:
   from the classic view that window is opened first */
static void open_explain(void)
{
    swin *t;
    int cat;
    if (!g_home) home_open(0);
    if (!g_home) return;
    cat = cat_of_id("problems");
    home_go(cat);
    t = tab_add(cat, "problems", 1);
    gtk_window_present(GTK_WINDOW(g_home->w->win));
    if (t && t->stack) explain_page_focus_line(gtk_stack_get_child_by_name(GTK_STACK(t->stack), "problems"));
}

/* 4.3: Boot Check (--gui-open=bootcheck: the login notification's "Open Boot Check"): Operating system > Boot Check on its
   page. The page is only in the main window: from the classic view that window is opened first (as open_explain) */
static void open_bootcheck(void)
{
    int cat;
    if (!g_home) home_open(0);
    if (!g_home) return;
    cat = cat_of_id("bootcheck");
    home_go(cat);
    tab_add(cat, "bootcheck", 1);
    gtk_window_present(GTK_WINDOW(g_home->w->win));
}

static void on_go_cat(GtkButton *b, gpointer d) { (void)b; home_go(GPOINTER_TO_INT(d)); }

static void on_launch(GtkButton *b, gpointer d)
{
    const char *t = d;
    (void)b;
    if (!strcmp(t, "burn")) open_tool(W_BURN, 0);
    else if (!strcmp(t, "stress")) open_tool(W_BURN, 1);
    else if (!strcmp(t, "stressburn")) open_tool(W_BURN, 3);
    else if (!strcmp(t, "bench")) open_tool(W_BENCH, BK_BENCH);
    else if (!strcmp(t, "ipi")) open_tool(W_BENCH, BK_IPI);
    else if (!strcmp(t, "lat")) open_tool(W_BENCH, BK_LAT);
    else if (!strcmp(t, "pi")) open_tool(W_BENCH, BK_PI);
    else if (!strcmp(t, "crypto")) open_tool(W_BENCH, BK_CRYPTO);
    else if (!strcmp(t, "prime")) open_tool(W_BENCH, BK_PRIME);
    else if (!strcmp(t, "cachemem")) open_tool(W_BENCH, BK_CACHEMEM);
    else if (!strcmp(t, "storagebench")) open_tool(W_BENCH, BK_STORAGE);
    else if (bench_tool_sub(t) >= 0) open_tool(W_BENCH, bench_tool_sub(t));
    else if (!strcmp(t, "idlookup")) open_tool(W_IDLOOKUP, 0);
    else if (!strcmp(t, "find")) open_tool(W_FIND, 0);
    else if (!strcmp(t, "explain")) open_explain();   /* 3.1 */
    else if (!strcmp(t, "save")) save_dialog(0);
    else if (!strcmp(t, "saveall")) save_dialog(1);
    else if (!strcmp(t, "root")) run_root();
    else if (!strcmp(t, "acpieval")) acpi_eval_dialog();
    else if (!strcmp(t, "lists")) lists_update_dialog();
    else if (!strcmp(t, "guide")) open_guide(NULL);
    else if (!strcmp(t, "classic")) open_main(0);
    else if (!strcmp(t, "gputop")) gpu_top_window_open(g_main ? GTK_WINDOW(g_main->win) : NULL);
    else if (!strcmp(t, "cputune")) ctw_open(g_main ? GTK_WINDOW(g_main->win) : NULL);   /* 4.0: the CPU Tuning window */
    else if (!strcmp(t, "gputune")) open_item("gpu-tuning");
}

/* ---- summary tiles ---- */
static void facts_update(int cat)
{
    factsui *u;
    fact f[NFACT];
    int n, i;
    if (!g_home || !(u = &g_home->facts[cat])->box) return;
    n = facts_for(cat, f, 6);   /* one row of tiles at the default size; the rest is in the tabs */
    if (n != u->n) {
        for (i = 0; i < u->n; i++) gtk_widget_destroy(u->tile[i]);
        for (i = 0; i < n; i++) {
            GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_style_context_add_class(gtk_widget_get_style_context(v), "srs-fact");
            u->cap[i] = label_cls("", "dim-label srs-cap", 0);
            u->val[i] = label_cls("", "srs-val", 0);
            gtk_label_set_ellipsize(GTK_LABEL(u->val[i]), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(u->val[i]), 44);
            gtk_box_pack_start(GTK_BOX(v), u->cap[i], FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(v), u->val[i], FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(u->box), v, TRUE, TRUE, 0);
            u->tile[i] = v;
            gtk_widget_show_all(v);
        }
        u->n = n;
    }
    for (i = 0; i < n; i++) {
        char tip[800];
        gtk_label_set_text(GTK_LABEL(u->cap[i]), f[i].cap);
        gtk_label_set_text(GTK_LABEL(u->val[i]), f[i].val);
        snprintf(tip, sizeof tip, "%s\n%s", f[i].val, f[i].tip);
        gtk_widget_set_tooltip_text(u->tile[i], tip);
    }
}

/* ---- Overview ---- */
static void ov_update(void)
{
    check c[NCHECK];
    int i, warn = 0, bad = 0, unk = 0, k;
    char s[600], up[64], *pn;
    time_t now = time(NULL);
    struct tm tm;
    if (!g_home || !g_home->ov_verdict) return;
    checks_collect(c);
    for (i = 0; i < NCHECK; i++) {
        checkui *u = &g_home->ck[i];
        gtk_widget_set_visible(u->dot, c[i].show);
        gtk_widget_set_visible(u->name, c[i].show);
        gtk_widget_set_visible(u->text, c[i].show);
        gtk_widget_set_visible(u->btn, c[i].show);
        if (!c[i].show) continue;
        if (c[i].level == LV_WARN) warn++;
        if (c[i].level == LV_BAD) bad++;
        if (c[i].level == LV_UNK) unk++;
        set_level_class(u->dot, c[i].level);
        gtk_label_set_text(GTK_LABEL(u->dot), c[i].level == LV_UNK ? "○" : "●");
        gtk_label_set_text(GTK_LABEL(u->name), c[i].name);
        snprintf(s, sizeof s, "%s%s", c[i].level == LV_OK ? "OK: " : c[i].level == LV_WARN ? "Check: " : c[i].level == LV_BAD ? "Problem: " : "Unknown: ", c[i].text);
        gtk_label_set_text(GTK_LABEL(u->text), s);
        gtk_widget_set_tooltip_text(u->text, c[i].tip);
        gtk_widget_set_tooltip_text(u->dot, c[i].tip);
        g_object_set_data(G_OBJECT(u->btn), "item", (gpointer)c[i].item);
    }
    if (bad + warn == 0 && unk) snprintf(s, sizeof s, "Nothing wrong found (%d check%s could not be made)", unk, unk > 1 ? "s" : "");
    else if (bad + warn == 0) snprintf(s, sizeof s, "Everything looks fine");
    else snprintf(s, sizeof s, "%d thing%s to look at", bad + warn, bad + warn > 1 ? "s" : "");
    gtk_label_set_text(GTK_LABEL(g_home->ov_verdict), s);
    gtk_image_set_from_icon_name(GTK_IMAGE(g_home->ov_icon), bad ? icon_pick("dialog-error-symbolic") : warn ? icon_pick("dialog-warning-symbolic")
                                 : icon_pick("emblem-ok-symbolic|object-select-symbolic"), GTK_ICON_SIZE_DIALOG);
    set_level_class(g_home->ov_icon, bad ? LV_BAD : warn ? LV_WARN : unk ? LV_UNK : LV_OK);
    localtime_r(&now, &tm);
    strftime(up, sizeof up, "%H:%M:%S", &tm);
    snprintf(s, sizeof s, "Checked at %s from the sensors, the drives' SMART data and the kernel's error counters. Hover over a line for the limits.", up);
    gtk_label_set_text(GTK_LABEL(g_home->ov_vsub), s);

    fmt_uptime(up, sizeof up);
    pn = os_pretty_name();
    {
        const char *bd = sys_board(), *bios = strstr(bd, " BIOS ");
        snprintf(s, sizeof s, "%.*s   ·   %s   ·   up %s", (int)(bios ? (size_t)(bios - bd) : strlen(bd)), bd, pn ? pn : "Linux", up);
    }
    g_free(pn);
    gtk_label_set_text(GTK_LABEL(g_home->ov_sub), s);

    for (k = 0; k < NCARD; k++) {
        cardui *u = &g_home->card[k];
        fact f[NFACT];
        int n = facts_for(g_card_cats[k], f, NFACT), j;
        double lv = -1;
        gtk_label_set_text(GTK_LABEL(u->main), n ? f[0].val : "-");
        gtk_widget_set_tooltip_text(u->main, n ? f[0].tip : NULL);
        for (j = 0; j < 4; j++) {
            int on = j + 1 < n;
            gtk_widget_set_visible(u->k[j], on);
            gtk_widget_set_visible(u->v[j], on);
            if (!on) continue;
            gtk_label_set_text(GTK_LABEL(u->k[j]), f[j + 1].cap);
            gtk_label_set_text(GTK_LABEL(u->v[j]), f[j + 1].val);
            gtk_widget_set_tooltip_text(u->v[j], f[j + 1].tip);
        }
        for (j = 0; j < n; j++) if (f[j].level >= 0) { lv = f[j].level; break; }
        gtk_widget_set_visible(u->bar, lv >= 0);
        if (lv >= 0) gtk_level_bar_set_value(GTK_LEVEL_BAR(u->bar), lv > 1 ? 1 : lv);
    }
}

static void on_check_btn(GtkButton *b, gpointer d) { const char *it = g_object_get_data(G_OBJECT(b), "item"); (void)d; if (it) open_item(it); }

static GtkWidget *build_overview(void)
{
    GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL), *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *h, *hb, *grid, *fb, *t;
    int i;
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 20);
    gtk_container_add(GTK_CONTAINER(sc), vb);

    h = label_cls("This PC", "srs-h1", 0);
    gtk_box_pack_start(GTK_BOX(vb), h, FALSE, FALSE, 0);
    g_home->ov_sub = label_cls("", "dim-label", 0);
    gtk_label_set_ellipsize(GTK_LABEL(g_home->ov_sub), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), g_home->ov_sub, FALSE, FALSE, 0);

    /* in a virtual machine or a Flatpak / Snap sandbox: one line each that says so, before the health check
       (which then has less to judge); the button opens the Hypervisor item with the list of what is limited */
    for (i = 0; i < 2; i++) {
        const char *nt = srs_runenv_notice(i);
        GtkWidget *bx, *l, *b;
        char txt[300];
        if (!nt) continue;
        snprintf(txt, sizeof txt, "%s", nt);
        if (strstr(txt, " - see what is limited")) *strstr(txt, " - see what is limited") = 0;   /* the button says it */
        bx = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_style_context_add_class(gtk_widget_get_style_context(bx), "srs-health");
        gtk_widget_set_name(bx, i ? "srs-sandbox-notice" : "srs-vm-notice");
        gtk_box_pack_start(GTK_BOX(bx), gtk_image_new_from_icon_name(icon_pick("dialog-information-symbolic|dialog-warning-symbolic"), GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
        l = label_cls(txt, "srs-val", 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_widget_set_margin_top(l, 6);
        gtk_widget_set_margin_bottom(l, 4);
        gtk_box_pack_start(GTK_BOX(bx), l, TRUE, TRUE, 0);
        b = gtk_button_new_with_label("What is limited");
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(b, i ? "Open the Hypervisor item: what a sandbox hides from SRS, and how to get everything"
                                         : "Open the Hypervisor item: which readings a virtual machine cannot give");
        g_object_set_data(G_OBJECT(b), "item", (gpointer)"hypervisor");
        g_signal_connect(b, "clicked", G_CALLBACK(on_check_btn), NULL);
        gtk_box_pack_start(GTK_BOX(bx), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), bx, FALSE, FALSE, 0);
    }

    /* "Is my PC OK?" */
    t = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(t), "srs-health");
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    g_home->ov_icon = gtk_image_new();
    gtk_widget_set_valign(g_home->ov_icon, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(hb), g_home->ov_icon, FALSE, FALSE, 0);
    {
        GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_box_pack_start(GTK_BOX(v), label_cls("Is my PC OK?", "dim-label srs-cap", 0), FALSE, FALSE, 0);
        g_home->ov_verdict = label_cls("", "srs-h2", 0);
        gtk_box_pack_start(GTK_BOX(v), g_home->ov_verdict, FALSE, FALSE, 0);
        g_home->ov_vsub = label_cls("", "dim-label srs-cap", 0);
        gtk_label_set_line_wrap(GTK_LABEL(g_home->ov_vsub), TRUE);
        gtk_box_pack_start(GTK_BOX(v), g_home->ov_vsub, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hb), v, TRUE, TRUE, 0);
    }
    gtk_widget_set_margin_top(hb, 10);
    gtk_widget_set_margin_bottom(hb, 6);
    gtk_box_pack_start(GTK_BOX(t), hb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(t), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 2);
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    for (i = 0; i < NCHECK; i++) {
        checkui *u = &g_home->ck[i];
        u->dot = label_cls("○", "srs-dot srs-unk", 0.5);
        u->name = label_cls("", "srs-val", 0);
        u->text = label_cls("", NULL, 0);
        gtk_label_set_line_wrap(GTK_LABEL(u->text), TRUE);
        gtk_widget_set_hexpand(u->text, TRUE);
        u->btn = gtk_button_new_with_label("Details");
        gtk_button_set_relief(GTK_BUTTON(u->btn), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(u->btn, "Show the full readings this line is based on");
        g_signal_connect(u->btn, "clicked", G_CALLBACK(on_check_btn), NULL);
        gtk_widget_set_no_show_all(u->dot, TRUE);
        gtk_widget_set_no_show_all(u->name, TRUE);
        gtk_widget_set_no_show_all(u->text, TRUE);
        gtk_widget_set_no_show_all(u->btn, TRUE);
        gtk_grid_attach(GTK_GRID(grid), u->dot, 0, i, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), u->name, 1, i, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), u->text, 2, i, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), u->btn, 3, i, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(t), grid, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);

    /* key facts: one card per category */
    gtk_box_pack_start(GTK_BOX(vb), label_cls("At a glance", "srs-h2", 0), FALSE, FALSE, 4);
    fb = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fb), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(fb), TRUE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fb), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fb), 3);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(fb), 12);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(fb), 12);
    for (i = 0; i < NCARD; i++) {
        cardui *u = &g_home->card[i];
        int c = g_card_cats[i], j;
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *g2, *b;
        char lab[100];
        gtk_style_context_add_class(gtk_widget_get_style_context(card), "srs-card");
        gtk_widget_set_size_request(card, 300, -1);
        gtk_box_pack_start(GTK_BOX(head), gtk_image_new_from_icon_name(icon_pick(g_cats[c].icons), GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(head), label_cls(g_cats[c].title, "dim-label", 0), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), head, FALSE, FALSE, 0);
        u->main = label_cls("", "srs-big", 0);
        gtk_label_set_line_wrap(GTK_LABEL(u->main), TRUE);
        gtk_label_set_lines(GTK_LABEL(u->main), 2);
        gtk_label_set_ellipsize(GTK_LABEL(u->main), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(u->main), 30);
        gtk_box_pack_start(GTK_BOX(card), u->main, FALSE, FALSE, 0);
        g2 = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(g2), 12);
        gtk_grid_set_row_spacing(GTK_GRID(g2), 3);
        for (j = 0; j < 4; j++) {
            u->k[j] = label_cls("", "dim-label", 0);
            u->v[j] = label_cls("", NULL, 0);
            gtk_label_set_ellipsize(GTK_LABEL(u->v[j]), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(u->v[j]), 24);
            gtk_widget_set_hexpand(u->v[j], TRUE);
            gtk_widget_set_no_show_all(u->k[j], TRUE);
            gtk_widget_set_no_show_all(u->v[j], TRUE);
            gtk_grid_attach(GTK_GRID(g2), u->k[j], 0, j, 1, 1);
            gtk_grid_attach(GTK_GRID(g2), u->v[j], 1, j, 1, 1);
        }
        gtk_box_pack_start(GTK_BOX(card), g2, FALSE, FALSE, 0);
        u->bar = gtk_level_bar_new_for_interval(0, 1);
        gtk_level_bar_add_offset_value(GTK_LEVEL_BAR(u->bar), GTK_LEVEL_BAR_OFFSET_LOW, 0.9);
        gtk_level_bar_add_offset_value(GTK_LEVEL_BAR(u->bar), GTK_LEVEL_BAR_OFFSET_HIGH, 0.97);
        gtk_level_bar_set_inverted(GTK_LEVEL_BAR(u->bar), FALSE);
        gtk_widget_set_no_show_all(u->bar, TRUE);
        gtk_box_pack_start(GTK_BOX(card), u->bar, FALSE, FALSE, 2);
        snprintf(lab, sizeof lab, "%s details", g_cats[c].title);
        b = gtk_button_new_with_label(lab);
        gtk_widget_set_halign(b, GTK_ALIGN_START);
        snprintf(lab, sizeof lab, "Open the %s page: every detail, live readings and the expert items", g_cats[c].title);
        gtk_widget_set_tooltip_text(b, lab);
        g_signal_connect(b, "clicked", G_CALLBACK(on_go_cat), GINT_TO_POINTER(c));
        gtk_box_pack_end(GTK_BOX(card), b, FALSE, FALSE, 0);
        gtk_flow_box_insert(GTK_FLOW_BOX(fb), card, -1);
        gtk_widget_set_can_focus(gtk_widget_get_parent(card), FALSE);
    }
    gtk_box_pack_start(GTK_BOX(vb), fb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), label_cls("Everything else is on the pages on the left, and in the search box at the top. "
                       "Menu > Classic view opens the SIV-style windows.", "dim-label srs-cap", 0), FALSE, FALSE, 0);
    return sc;
}

/* a launcher card on the Benchmarks and Tools pages: opens an existing tool window (nothing starts by itself) */
/* a launcher row on the Benchmarks and Tools pages: opens an existing tool window (nothing starts by itself) */
/* 2.3.1: the Benchmarks & Stress and Tools sections are compact (a small title, one short line, a small button)
   in every lineup but Basic, which keeps the full descriptions for beginners. Set while those pages are built. */
static int g_launch_compact;
static GtkWidget *launcher_compact(const char *title, const char *text, const char *btn, const char *target, const char *tip)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *l, *b;
    char first[200];
    size_t n = strcspn(text, ".:");   /* the first sentence (or up to a colon) is the short line */
    snprintf(first, sizeof first, "%.*s", (int)(n < sizeof first - 1 ? n : sizeof first - 1), text);
    gtk_widget_set_margin_top(row, 1);
    gtk_widget_set_margin_bottom(row, 1);
    l = label_cls(title, "srs-val srs-cap", 0);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 22);
    gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
    l = label_cls(first, "dim-label srs-cap", 0);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(l, text);
    gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);
    b = gtk_button_new_with_mnemonic(btn);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "srs-mini");
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", G_CALLBACK(on_launch), (gpointer)target);
    gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
    return row;
}
static GtkWidget *launcher(const char *title, const char *text, const char *note, const char *btn, const char *target, const char *tip)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2), *l, *b;
    if (g_launch_compact) { gtk_widget_destroy(row); gtk_widget_destroy(v); return launcher_compact(title, text, btn, target, tip); }
    gtk_widget_set_margin_top(row, 8);
    gtk_widget_set_margin_bottom(row, 8);
    l = label_cls(title, "srs-val", 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);   /* a long title wraps instead of widening the whole window */
    gtk_label_set_max_width_chars(GTK_LABEL(l), 26);
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    l = label_cls(text, NULL, 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 26);   /* two launchers side by side in a normal window, one in a narrow one */
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    if (note) {
        l = label_cls(note, "dim-label srs-cap", 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(l), 30);
        gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), v, TRUE, TRUE, 0);
    b = gtk_button_new_with_mnemonic(btn);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(b, 130, -1);
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", G_CALLBACK(on_launch), (gpointer)target);
    gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
    return row;
}

/* launcher rows: two columns, one in a narrow window (a flow box, so the page never sets a big minimum width) */
static void grid_add3(GtkWidget *fb, GtkWidget *w)
{
    gtk_widget_set_hexpand(w, TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(w), "srs-launch");
    gtk_container_add(GTK_CONTAINER(fb), w);
    gtk_widget_set_can_focus(gtk_widget_get_parent(w), FALSE);   /* the button takes the focus, not its slot */
}

static gint item_title_cmp(gconstpointer a, gconstpointer b)
{
    const srs_item *x = *(const srs_item *const *)a, *y = *(const srs_item *const *)b;
    return g_ascii_strcasecmp(x->title, y->title);
}

#include "gui_tabs.inc"

static GtkWidget *build_cat_page(int cat)
{
    const catdef *d = &g_cats[cat];
    GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *head, *tr, *img, *l, *nb;
    int tight;
    g_launch_compact = (cat == CAT_BENCH || cat == CAT_TOOLS) && strcmp(g_lineup, "Basic") != 0;
    tight = g_launch_compact;
    head = gtk_box_new(GTK_ORIENTATION_VERTICAL, tight ? 3 : 8);
    gtk_widget_set_margin_start(head, tight ? 8 : 20);
    gtk_widget_set_margin_end(head, tight ? 8 : 20);
    gtk_widget_set_margin_top(head, tight ? 4 : 16);
    gtk_widget_set_margin_bottom(head, tight ? 4 : 12);
    tr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    img = gtk_image_new_from_icon_name(icon_pick(d->icons), GTK_ICON_SIZE_DND);
    gtk_box_pack_start(GTK_BOX(tr), img, FALSE, FALSE, 0);
    {
        GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_box_pack_start(GTK_BOX(v), label_cls(d->title, tight ? "srs-h2" : "srs-h1", 0), FALSE, FALSE, 0);
        l = label_cls(d->blurb, "dim-label", 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        if (!tight) gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
        else { gtk_widget_set_tooltip_text(v, d->blurb); gtk_widget_destroy(l); }
        gtk_box_pack_start(GTK_BOX(tr), v, TRUE, TRUE, 0);
    }
    if (cat == CAT_CPU) {   /* (4.0, owner 2026-12-10) the CPU Tuning window from the Processor page too: the same plain launcher as the Tools page's
                               (on_launch "cputune": ctw_open, which brings an open window to the front). In the header, so it shows with the tabs and
                               with All items alike */
        /* no Alt+letter: the page shares the window with the item tabs' buttons (tools/check-mnemonics.py, item-tab), which already use every
           letter of "CPU Tuning" - as Reset view, it is reached with the mouse or Tab */
        GtkWidget *b = gtk_button_new_with_label("CPU Tuning...");
        gtk_widget_set_name(b, "srs-proc-cputune");
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(b, "Open the CPU Tuning window. Nothing is changed by opening it.");
        g_signal_connect(b, "clicked", G_CALLBACK(on_launch), (gpointer)"cputune");
        gtk_box_pack_end(GTK_BOX(tr), b, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(head), tr, FALSE, FALSE, 0);
    if (cat != CAT_BENCH && cat != CAT_TOOLS) {
        factsui *u = &g_home->facts[cat];
        u->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(head), u->box, FALSE, FALSE, 0);
    } else {
        GtkWidget *fb = gtk_flow_box_new();   /* launcher rows in a framed box */
        gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fb), GTK_SELECTION_NONE);
        gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(fb), FALSE);   /* each row as tall as its own launchers */
        gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fb), g_launch_compact ? 2 : 1);   /* compact rows ellipsize: two always fit */
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fb), 2);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(fb), g_launch_compact ? 20 : 32);
        gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(fb), 0);
        gtk_style_context_add_class(gtk_widget_get_style_context(fb), g_launch_compact ? "srs-health-compact" : "srs-health");
        if (cat == CAT_BENCH) {   /* MNEMONIC-MENU: benchmarks-page, quick-tune (one Alt+letter each, also unlike the tab bar's) */
            grid_add3(fb, launcher("CPU Benchmark", "Dhrystone and Whetstone scores per CPU, in ten modes. Compare before and after a BIOS, kernel or cooling change.",
                "Busy for a few seconds to a minute, only while you press Run.", "_Benchmark...", "bench", "Open the Benchmark window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("CPU IPI Delay", "How long the cores take to hand data to each other (core-to-core latency), as a table and heat map.",
                "Busy for a few seconds while it measures.", "IPI _Delay...", "ipi", "Open the IPI Delay window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Memory Latency", "How quickly the caches and the RAM answer, by block size, with a graph.",
                "Busy for a few seconds while it measures.", "Late_ncy...", "lat", "Open the Latency window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Cache & Memory", "How fast the RAM and the L1, L2 and L3 caches read, write and copy, and how long they take to answer.",
                "Uses every CPU thread and the memory bus for about 20 seconds. Asks before it starts.", "C_ache & Memory...", "cachemem",
                "Open the Cache & Memory window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Storage", "How fast the drive that holds a folder you choose reads and writes: sequential, 4K random and response time.",
                "Works on its own temporary test file only; never touches your files. USB drives only when you allow them. Asks before it starts.",
                "S_torage...", "storagebench", "Open the Storage benchmark window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("OS Latency", "How quickly the operating system answers a program: system calls, task switches, "
                "starting threads and programs, wake-ups, timer lateness (with the CPU scheduler in use), page faults and small-file operations.",
                "Busy on one or two CPUs for about 6 seconds. Asks before it starts.", "_OS Latency...", "oslatency",
                "Open the OS Latency window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("CPU Compute", "Floating-point number crunching: matrix multiply, peak multiply-add, FFT, N-body gravity, "
                "Mandelbrot and a small ray tracer, on one thread and on all threads, with the best vector code the CPU has. Every answer is checked.",
                "All threads 100 % busy for about 10 seconds (AVX-512 where the CPU has it). Asks before it starts; \"1 thread only\" keeps it light.",
                "CPU Co_mpute...", "compute", "Open the CPU Compute window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Everyday Work", "The work a PC does all day: compressing files (zlib, zstd, lz4, xz), sorting, checksums, "
                "searching and checking text, and running a small program, on one thread and on all threads. Every result is checked.",
                "All threads busy for about half a minute. Uses generated data, never your files. Asks before it starts.",
                "_Everyday Work...", "work", "Open the Everyday Work window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Network", "On this computer: how fast Linux moves network data between two programs (loopback). "
                "Optional internet speed test: DNS, connect time, download and upload speed against Cloudflare's public speed test.",
                "Loopback: a few CPUs for about 20 seconds, nothing leaves the PC. The internet test asks separately and says how much data it uses.",
                "Networ_k...", "netbench", "Open the Network benchmark window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("GPU Benchmark", "How fast the graphics card computes (FP32, FP16, FP64 and whole-number multiply-add), "
                "how fast its video memory reads, writes and copies, how fast data moves to and from it, and how quickly it answers. "
                "Uses Vulkan; every result is checked.",
                "The GPU works at full load for about 18 seconds. Asks before it starts. Needs a Vulkan driver.",
                "GPU Benc_hmark...", "gpubench", "Open the GPU Benchmark window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL", "Runs the same GPU work through every compute back end "
                "you have installed, on the same graphics card, side by side: SRS's own kernel and the vendor's library (hipBLAS, cuBLAS, "
                "CLBlast), the fastest marked and each as a percentage of Vulkan.",
                "Full GPU load for about 26 seconds per back end (more with large matrices). Asks first. Back ends that are not installed say so.",
                "GPU Com_parison...", "gpucompare", "Open the GPU Compute comparison window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("SRS Burner (GPU Tuning)", "What the graphics card is set to right now (voltage offset, clock offset, memory "
                "clock, power limit) with an orange \"Modified from stock\" badge, and, once you accept the agreement, Try a setting.",
                "At your own risk: every change shows its warning first and goes through SRS's GPU service. Nothing changes until you press Apply.",
                "GPU Tun_ing...", "gputune", "Open the SRS Burner (GPU Tuning) tab. Nothing is changed by opening it."));
            grid_add3(fb, launcher("SRS Pi", "Works out pi to 128 thousand up to 32 million digits and checks every digit. "
                "A classic single-thread test; a wrong digit points to an unstable overclock.",
                "One thread by default. 1 million digits takes a few seconds.", "S_RS Pi...", "pi", "Open the SRS Pi window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Crypto", "How fast the CPU encrypts (AES-128) and hashes (SHA-256), with and without its built-in crypto instructions.",
                "Busy for about 8 seconds.", "Cr_ypto...", "crypto", "Open the Crypto benchmark window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Prime Sieve", "Counts the prime numbers up to 10 billion and checks the count. Simple integer and cache work that scales with threads.",
                "Busy for about a second on all threads.", "Prime Sie_ve...", "prime", "Open the Prime Sieve window. Nothing runs until you press Run and confirm."));
            grid_add3(fb, launcher("Stress & Burnin (CPU and GPU)", "Loads the CPUs, the graphics card or both: timed burn and cool cycles "
                "with a Pass or Fail at the end, or until you press Stop. The built-in GPU Burnin counts every wrong GPU result "
                "(Vulkan, ROCm / HIP, CUDA or OpenCL) and can run for its own time or in sync with the CPU load; a custom GPU command "
                "works too. Live clocks, temperatures, power and fan.",
                "Makes the chosen CPUs and / or the GPU 100 % busy. Asks before it starts; stops at the temperature limits (CPU 90 °C, "
                "GPU 100 °C by default) or on a GPU driver error. Never changes clocks, voltages or fans.",
                "Stress & B_urnin...", "stressburn", "Open the Stress & Burnin window. Nothing starts until you press Start and confirm."));
            /* MNEMONIC-END */
        } else {   /* MNEMONIC-MENU: tools-page */
            grid_add3(fb, launcher("The Big Top", "Live view of the whole PC and each graphics card: a Performance tab like a task manager, "
                "and per card like amdgpu\x5ftop: what its engines are busy with, "
                "video memory, which programs use it, clocks, power, temperatures, fan, PCIe link and the driver's gpu_metrics; "
                "an SMI table shows every card on one line each.",
                "Ctrl+G or the button beside the search. Only reads; changes nothing on the card.", "The _Big Top...", "gputop",
                "Open The Big Top window (GPU Top)"));
            grid_add3(fb, launcher("CPU Tuning", "Live CPU limits (power, current, temperature) and what holds the CPU back, a power and clock chart, "
                "each core's clock, voltage, temperature and Curve Optimizer, and the machine-check count since boot. It can also change the "
                "Curve Optimizer, the limits, boost and the highest clock for a while (put back at the end).",
                "Opening it changes nothing; changes need the CPU agreement and your Apply. Needs the ryzen\x5fsmu driver for the SMU numbers.",
                "CPU _Tuning...", "cputune",
                "Open the CPU Tuning window. Nothing is changed by opening it."));
            grid_add3(fb, launcher("Device ID Lookup", "Turn a PCI or USB ID such as 1002:7550 into the maker and product name.",
                "Ctrl+L. Also: double-click a device line on any page.", "Loo_kup...", "idlookup", "Open the Device ID Lookup window"));
            grid_add3(fb, launcher("Find in a system report", "Search every section of a full text report made by SRS Full System Report (srs-sysreport).",
                "Ctrl+Shift+F", "F_ind...", "find", "Open the Find window"));
            grid_add3(fb, launcher("Save a report", "Write this PC's details to a text file, in SIV's report format.",
                "Options > Redact hides serial numbers, UUIDs, MACs and the computer name in saved reports.", "_Save...", "save",
                "Save SRS's default set of items (Ctrl+S). Menu > Save All Items saves every item."));
            grid_add3(fb, launcher("Collect root data", "Memory stick details, drive health and serial numbers need administrator rights.",
                "One password prompt. Read-only; the results are cached in ~/.cache/srs/root.", "_Run as root...", "root", "Run srs-root with pkexec"));
            grid_add3(fb, launcher("Update hardware lists", "Get the newest PCI, USB and monitor maker name lists from their official sources.",
                "Downloads only when you ask; no root. SRS uses the newer of these and the system's lists.", "_Update...", "lists",
                "Download fresh pci.ids, usb.ids and pnp.ids"));
            grid_add3(fb, launcher("ACPI method evaluation", "Run one ACPI method of the BIOS as root and see its result (for experts).",
                "Can change hardware state. Off until you accept the warning once; every call is logged.", "_Evaluate...", "acpieval",
                "Open the ACPI method evaluation window"));
            grid_add3(fb, launcher("Classic view", "The SIV-style main window with its button rows, every item in its own window.",
                "Menu > Options > Start in classic view makes it the default.", "_Open...", "classic", "Open the classic main window"));
            /* MNEMONIC-END */
        }
        {   /* the launchers scroll (Benchmarks has 16), so they never set a big minimum window size */
            GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
            gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sc), g_launch_compact ? 60 : 160);
            gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sc), g_launch_compact ? 150 : 440);   /* the result tabs below keep most of the page */
            gtk_container_add(GTK_CONTAINER(sc), fb);
            gtk_box_pack_start(GTK_BOX(head), sc, TRUE, TRUE, 0);
        }
    }
    gtk_box_pack_start(GTK_BOX(vb), head, FALSE, FALSE, 0);

    nb = tabs_area(cat);
    page_fill(cat);
    gtk_box_pack_start(GTK_BOX(vb), nb, TRUE, TRUE, 0);
    return vb;
}

/* ---- search: item names / ids (jump), else text in the current tab (F3 = next) ---- */
static void view_find(swin *t, const char *needle, int dir)
{
    GtkTextIter s, e, a, b, cur;
    int n = 0;
    char msg[300];
    if (!t || !t->buf || !*needle) return;
    gtk_text_buffer_get_bounds(t->buf, &s, &e);
    gtk_text_buffer_remove_tag_by_name(t->buf, "hl", &s, &e);
    a = s;
    while (gtk_text_iter_forward_search(&a, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE, &a, &b, NULL)) {
        gtk_text_buffer_apply_tag_by_name(t->buf, "hl", &a, &b);
        a = b;
        n++;
    }
    if (!n) {
        snprintf(msg, sizeof msg, "No \"%s\" on this tab", needle);
        home_subtitle(msg);
        gtk_widget_error_bell(t->win);
        return;
    }
    gtk_text_buffer_get_iter_at_mark(t->buf, &cur, gtk_text_buffer_get_insert(t->buf));
    if (dir > 0) {
        if (!gtk_text_iter_forward_search(&cur, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE, &a, &b, NULL))
            gtk_text_iter_forward_search(&s, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE, &a, &b, NULL);
    } else {
        GtkTextIter sb, se;
        if (gtk_text_buffer_get_selection_bounds(t->buf, &sb, &se)) cur = sb;
        if (!gtk_text_iter_backward_search(&cur, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE, &a, &b, NULL))
            gtk_text_iter_backward_search(&e, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE, &a, &b, NULL);
    }
    gtk_text_buffer_select_range(t->buf, &b, &a);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(t->view), &a, 0.1, FALSE, 0, 0);
    snprintf(msg, sizeof msg, "%d match%s for \"%s\" on this tab (F3 next, Shift+F3 previous)", n, n == 1 ? "" : "es", needle);
    home_subtitle(msg);
}

static gboolean on_match(GtkEntryCompletion *c, GtkTreeModel *m, GtkTreeIter *it, gpointer d)
{
    char *id = NULL;
    (void)c; (void)d;
    gtk_tree_model_get(m, it, 1, &id, -1);
    if (id) {
        if (id[0] == '@') home_go(atoi(id + 1));
        else if (!strcmp(id, "!bigtop")) gpu_top_window_open(g_main ? GTK_WINDOW(g_main->win) : NULL);   /* old words find it too */
        else open_item(id);
        g_free(id);
    }
    gtk_entry_set_text(GTK_ENTRY(g_home->search), "");
    return TRUE;
}

static gboolean match_func(GtkEntryCompletion *c, const char *key, GtkTreeIter *it, gpointer d)
{
    char *hay = NULL, **w, **p, *low;
    gboolean ok = TRUE;
    (void)d;
    gtk_tree_model_get(gtk_entry_completion_get_model(c), it, 2, &hay, -1);
    low = g_utf8_strdown(gtk_entry_get_text(GTK_ENTRY(gtk_entry_completion_get_entry(c))), -1);
    (void)key;
    w = g_strsplit(low, " ", -1);
    for (p = w; *p; p++) if (**p && (!hay || !strstr(hay, *p))) { ok = FALSE; break; }
    g_strfreev(w);
    g_free(low);
    g_free(hay);
    return ok;
}

static void on_search_activate(GtkEntry *e, gpointer d)
{
    const char *t = gtk_entry_get_text(e);
    int c;
    (void)d;
    if (!*t) return;
    if (srs_section_find(t) && !strchr(t, ' ')) { open_item(t); gtk_entry_set_text(e, ""); return; }
    for (c = 0; c < CAT_N; c++) if (!g_ascii_strcasecmp(t, g_cats[c].title)) { home_go(c); gtk_entry_set_text(e, ""); return; }
    if (home_cur_tab()) view_find(home_cur_tab(), t, +1);
    else home_subtitle("Open a page on the left to search its text, or pick an item from the list while you type");
}

static void on_search_stop(GtkSearchEntry *e, gpointer d)
{
    swin *t = home_cur_tab();
    (void)d;
    gtk_entry_set_text(GTK_ENTRY(e), "");
    if (t && t->buf) {
        GtkTextIter s, x;
        gtk_text_buffer_get_bounds(t->buf, &s, &x);
        gtk_text_buffer_remove_tag_by_name(t->buf, "hl", &s, &x);
        gtk_widget_grab_focus(t->view);
    }
    home_subtitle(NULL);
}

static GtkWidget *build_search(void)
{
    GtkWidget *e = gtk_search_entry_new();
    GtkEntryCompletion *comp = gtk_entry_completion_new();
    GtkListStore *ls = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    GtkTreeIter it;
    int i, n = srs_section_count();
    gtk_list_store_insert_with_values(ls, &it, -1, 0, "<b>The Big Top</b>  <small>window: Performance, GPU, SMI (Ctrl+G)</small>", 1, "!bigtop",
                                      2, "the big top gpu top gputop amdgpu_top amdgpu top task manager performance smi gpu activity", -1);
    for (i = 0; i < CAT_N; i++) {
        char id[16], *mk = g_markup_printf_escaped("<b>%s</b>  <small>page</small>", g_cats[i].title), *hay = g_utf8_strdown(g_cats[i].title, -1);
        snprintf(id, sizeof id, "@%d", i);
        gtk_list_store_insert_with_values(ls, &it, -1, 0, mk, 1, id, 2, hay, -1);
        g_free(mk);
        g_free(hay);
    }
    for (i = 0; i < n; i++) {
        const srs_item *s = srs_section_at(i);
        char *mk, *h1, *hay;
        if (!s || !s->id || item_retired(s->id)) continue;
        mk = g_markup_printf_escaped("%s  <small>[%s]  %s%s</small>", s->title, s->id, g_cats[cat_of_id(s->id)].title,
                                     s->bucket == B_ABSENT ? "  (not present)" : s->bucket == B_WINONLY ? "  (Windows-only)" : "");
        h1 = g_strdup_printf("%s %s %s", s->title, s->id, g_cats[cat_of_id(s->id)].title);
        hay = g_utf8_strdown(h1, -1);
        gtk_list_store_insert_with_values(ls, &it, -1, 0, mk, 1, s->id, 2, hay, -1);
        g_free(mk);
        g_free(h1);
        g_free(hay);
    }
    gtk_entry_completion_set_model(comp, GTK_TREE_MODEL(ls));
    g_object_unref(ls);
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(comp), r, TRUE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(comp), r, "markup", 0);
    gtk_entry_completion_set_match_func(comp, match_func, NULL, NULL);
    gtk_entry_completion_set_minimum_key_length(comp, 2);
    gtk_entry_completion_set_popup_single_match(comp, TRUE);
    g_signal_connect(comp, "match-selected", G_CALLBACK(on_match), NULL);
    gtk_entry_set_completion(GTK_ENTRY(e), comp);
    g_object_unref(comp);
    gtk_entry_set_width_chars(GTK_ENTRY(e), 34);
    gtk_entry_set_placeholder_text(GTK_ENTRY(e), "Search items, or text on this page");
    gtk_widget_set_tooltip_text(e, "Type a name like \"temperature\", \"SMART\" or \"BIOS\" and pick an item from the list (Ctrl+F). "
                                   "Press Enter to find the text on the current tab instead; F3 finds the next one. "
                                   "Item ids work too, with an argument: processor:3, volumes:/");
    g_signal_connect(e, "activate", G_CALLBACK(on_search_activate), NULL);
    g_signal_connect(e, "stop-search", G_CALLBACK(on_search_stop), NULL);
    return e;
}

/* ---- header menu ---- */
/* Menu > Copy This Tab. A tab not drawn yet goes through tab_copy, as its own Copy button does: Boot Check opens on
   its page, so its Report may never have come on screen, and copy_all alone then copied an empty text (Redact off). */
static void hmenu_copy(swin *tab)
{
    if (!tab) return;
    if (tab->kind == W_CYCLER) cycler_tab_copy();
    else if (tab->kind == W_COSEARCH) co_search_tab_copy();
    else if (tab->kind == W_MEMTEST) memtest_tab_copy();
    else if (pr_is(tab) || !tab->rendered) tab_copy(tab);
    else copy_all(tab);
}
static void on_hmenu(GtkMenuItem *mi, gpointer d)
{
    const char *t = d;
    swin *tab = home_cur_tab();
    (void)mi;
    if (!strcmp(t, "copy")) hmenu_copy(tab);
    else if (!strcmp(t, "quit")) { if (g_main && srs_quit_ok()) gtk_widget_destroy(g_main->win); }
    else if (!strcmp(t, "about")) open_item("about");
    else if (!strcmp(t, "guide")) open_guide(tab);
    else if (!strcmp(t, "report")) report_problem(g_main ? GTK_WINDOW(g_main->win) : NULL);   /* 4.2 C */
    else on_launch(NULL, (gpointer)t);
}

static GtkWidget *hmenu_add(GtkWidget *m, const char *label, const char *act, guint key, GdkModifierType mods)
{
    GtkWidget *it = gtk_menu_item_new_with_mnemonic(label);
    if (key) gtk_accel_label_set_accel(GTK_ACCEL_LABEL(gtk_bin_get_child(GTK_BIN(it))), key, mods);
    if (act) g_signal_connect(it, "activate", G_CALLBACK(on_hmenu), (gpointer)act);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    return it;
}

/* the main window's menu (the button at the top right, Ctrl+M) */
static GtkWidget *header_menu_new(void)
{
    GtkWidget *m = gtk_menu_new(), *sub, *it;
    /* MNEMONIC-MENU: header-menu */
    hmenu_add(m, "Save _Report...", "save", GDK_KEY_s, GDK_CONTROL_MASK);
    hmenu_add(m, "Save _All Items...", "saveall", 0, 0);
    gtk_widget_set_sensitive(hmenu_add(m, "_Copy This Tab", "copy", 0, 0), home_cur_tab() != NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    sub = gtk_menu_new();
    lineup_menu(sub);
    it = hmenu_add(m, "_Lineup (tabs on each page)", NULL, 0, 0);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), sub);
    sub = gtk_menu_new();
    build_options(sub);
    it = hmenu_add(m, "_Options", NULL, 0, 0);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), sub);
    hmenu_add(m, "Run as roo_t (srs-root)...", "root", 0, 0);
    hmenu_add(m, "ACPI method _evaluation (experts)...", "acpieval", 0, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    hmenu_add(m, "_Find in System Report...", "find", GDK_KEY_f, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    hmenu_add(m, "Device _ID Lookup...", "idlookup", GDK_KEY_l, GDK_CONTROL_MASK);
    hmenu_add(m, "E_xplain an Error...", "explain", 0, 0);   /* 3.1: Problems and errors, the Explain a line box */
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    hmenu_add(m, "Classic _View (SIV-style windows)", "classic", 0, 0);
    sub = gtk_menu_new();
    build_menu(sub);
    it = hmenu_add(m, "Classic _Menu (every item and tool)", NULL, 0, 0);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), sub);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    hmenu_add(m, "User _Guide", "guide", GDK_KEY_F1, 0);
    hmenu_add(m, "Report a _Problem...", "report", 0, 0);   /* 4.2 C */
    hmenu_add(m, "A_bout SRS", "about", 0, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    hmenu_add(m, "_Quit", "quit", GDK_KEY_q, GDK_CONTROL_MASK);
    /* MNEMONIC-END */
    gtk_widget_show_all(m);
    return m;
}

static void on_menu_btn(GtkButton *b, gpointer d)
{
    GtkWidget *m = header_menu_new();
    (void)d;
    gtk_menu_popup_at_widget(GTK_MENU(m), GTK_WIDGET(b), GDK_GRAVITY_SOUTH_EAST, GDK_GRAVITY_NORTH_EAST, NULL);
}

/* ---- privilege badge: what SRS can read right now ---- */
/* euid 0 in the first user namespace (a user namespace's mapped "root" cannot read root data) */
static int real_root(void)
{
    char b[128] = "";
    unsigned a = 1, c = 1;
    if (geteuid() != 0) return 0;
    if (!rd_str("/proc/self/uid_map", b, sizeof b)) return 1;
    return sscanf(b, "%u %u", &a, &c) == 2 && a == 0 && c == 0;
}

static void badge_update(void)
{
    const char *f;
    char tip[900];
    int root, full;
    GStatBuf st;
    if (!g_home || !g_home->badge) return;
    root = real_root();
    f = so_root_file("collected.txt");
    full = root || f;
    gtk_image_set_from_icon_name(GTK_IMAGE(g_home->badge_icon), icon_pick(full ? "security-high-symbolic|channel-secure-symbolic|emblem-ok-symbolic"
                                                                                  : "security-low-symbolic|dialog-password-symbolic"), GTK_ICON_SIZE_BUTTON);
    gtk_label_set_text(GTK_LABEL(g_home->badge_lbl), full ? "Full access" : "Limited (user)");
    set_level_class(g_home->badge_icon, full ? LV_OK : LV_UNK);
    if (root)
        snprintf(tip, sizeof tip, "SRS is running as root: everything it shows is read directly, including drive health (SMART), "
                                  "memory stick details (SPD), serial numbers and BIOS tables.");
    else if (f && !g_stat(f, &st)) {
        char when[64];
        time_t now = time(NULL), m = st.st_mtime;
        struct tm a, b;
        localtime_r(&m, &a);
        localtime_r(&now, &b);
        strftime(when, sizeof when, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "at %H:%M" : "on %Y-%m-%d at %H:%M", &a);
        snprintf(tip, sizeof tip, "Root data collected %s (srs-root, read-only). The items that need root - drive health (SMART), "
                                  "memory stick details (SPD), serial numbers, BIOS and ACPI tables - show it.\n"
                                  "Menu > Run as root collects it again; Options > Refresh root data at boot does it at every start.", when);
    } else
        snprintf(tip, sizeof tip, "SRS runs as your user. Some data can only be read as root: drive health (SMART), memory stick "
                                  "details (SPD), serial numbers and BIOS tables (DMI), ACPI tables, CPU registers (MSRs) and the "
                                  "kernel log.\nRun as root collects them once with one password prompt, read-only (srs-root); "
                                  "Options > Refresh root data at boot does it at every start.");
    if (!full && srs_runenv_no_root()) {   /* Flatpak / strict Snap: there is no Run as root to offer */
        gtk_label_set_text(GTK_LABEL(g_home->badge_lbl), "Limited (sandbox)");
        snprintf(tip, sizeof tip, "SRS runs inside the %s sandbox as your user. The data only root can read - drive health (SMART), "
                                  "memory stick details (SPD), serial numbers and BIOS tables (DMI), ACPI tables, CPU registers "
                                  "(MSRs) and the kernel log - cannot be collected here: a sandbox has no administrator prompt.\n"
                                  "The SRS package for your distribution and the AppImage can (Run as root).", srs_runenv_get()->sb_name);
    }
    gtk_widget_set_tooltip_text(g_home->badge, tip);
    gtk_widget_set_visible(g_home->badge_root, !full && !srs_runenv_no_root());
}

/* ---- refresh, keys, lifetime ---- */
static void home_refresh_data(void)
{
    swin *t;
    if (!g_home) return;
    badge_update();
    cap_flush();
    hs_update();
    if (g_home->cur == CAT_OVERVIEW) ov_update(); else facts_update(g_home->cur);
    if ((t = home_cur_tab())) render(t);
}

static void on_refresh_btn(GtkButton *b, gpointer d) { (void)b; (void)d; home_refresh_data(); }

static gboolean home_tick(gpointer d)
{
    (void)d;
    if (!g_home || g_update_ms < 0 || !gtk_widget_get_visible(g_home->w->win)) return G_SOURCE_CONTINUE;
    hs_update();
    if (g_home->cur == CAT_OVERVIEW) ov_update(); else facts_update(g_home->cur);
    return G_SOURCE_CONTINUE;
}

static int home_key(swin *w, GdkEventKey *ev)
{
    int ctrl = (ev->state & GDK_CONTROL_MASK) != 0, shift = (ev->state & GDK_SHIFT_MASK) != 0, alt = (ev->state & GDK_MOD1_MASK) != 0;
    swin *t = home_cur_tab();
    guint k = gdk_keyval_to_lower(ev->keyval);
    if (alt && !ctrl && k >= GDK_KEY_0 && k <= GDK_KEY_9) { home_go(k == GDK_KEY_0 ? 9 : (int)(k - GDK_KEY_1)); return TRUE; }
    if (alt && !ctrl && (k == GDK_KEY_minus || k == GDK_KEY_equal)) { home_go(k == GDK_KEY_minus ? 10 : 11); return TRUE; }
    if (alt && !ctrl && k == GDK_KEY_BackSpace) { home_go(12); return TRUE; }   /* the 13th page (Tools): the key after = */
    switch (ev->keyval) {
    case GDK_KEY_F1: if (shift) open_item("help"); else open_guide(t ? t : NULL); return TRUE;
    case GDK_KEY_F5: home_refresh_data(); return TRUE;
    case GDK_KEY_F3:
        if (t && *gtk_entry_get_text(GTK_ENTRY(g_home->search))) view_find(t, gtk_entry_get_text(GTK_ENTRY(g_home->search)), shift ? -1 : 1);
        return TRUE;
    default: break;
    }
    if (ctrl) {
        switch (k) {
        case GDK_KEY_f:
            if (shift) open_tool(W_FIND, 0);
            else { gtk_widget_grab_focus(g_home->search); gtk_editable_select_region(GTK_EDITABLE(g_home->search), 0, -1); }
            return TRUE;
        case GDK_KEY_l: open_tool(W_IDLOOKUP, 0); return TRUE;
        case GDK_KEY_g: gpu_top_window_open(GTK_WINDOW(w->win)); return TRUE;
        case GDK_KEY_s: save_dialog(0); return TRUE;
        case GDK_KEY_q: if (srs_quit_ok()) gtk_widget_destroy(w->win); return TRUE;
        case GDK_KEY_m: on_menu_btn(GTK_BUTTON(g_home->menubtn), NULL); return TRUE;
        case GDK_KEY_d: open_item("all-dev"); return TRUE;
        case GDK_KEY_h: toggle_highlight(); return TRUE;
        case GDK_KEY_w: if (t) gtk_widget_destroy(t->page); return TRUE;
        case GDK_KEY_t: if (g_home->cur != CAT_OVERVIEW && g_home->ctl[g_home->cur]) picker_open(g_home->ctl[g_home->cur], g_home->cur, PK_ADD, NULL); return TRUE;
        case GDK_KEY_Page_Up: case GDK_KEY_Page_Down:   /* every tab-bar layout, wherever the focus is */
            if (g_home->cur != CAT_OVERVIEW && g_home->nb[g_home->cur]) {
                GtkNotebook *nb = GTK_NOTEBOOK(g_home->nb[g_home->cur]);
                int n = gtk_notebook_get_n_pages(nb), c = gtk_notebook_get_current_page(nb);
                if (n) gtk_notebook_set_current_page(nb, (c + (k == GDK_KEY_Page_Up ? n - 1 : 1)) % n);
            }
            return TRUE;
        default: break;
        }
    }
    return FALSE;
}

static void home_destroyed(swin *w)
{
    int i;
    (void)w;
    if (!g_home) return;
    if (g_home->tick) g_source_remove(g_home->tick);
    for (i = 0; i < 24; i++) { cap_free(g_cc[i].c); g_cc[i].c = NULL; g_cc[i].id[0] = 0; }
    g_free(g_home);
    g_home = NULL;
    g_home_open = 0;
    load_css();
}

static void home_open(int as_main)
{
    swin *w;
    GtkWidget *hb, *paned, *side, *sw, *lb, *b, *box;
    int c;
    if (g_home) { gtk_window_present(GTK_WINDOW(g_home->w->win)); return; }
    g_home = g_new0(home_t, 1);
    g_home_open = 1;
    load_css();
    w = g_new0(swin, 1);
    w->kind = W_HOME;
    w->is_main = as_main;
    snprintf(w->id, sizeof w->id, "overview");
    g_home->w = w;
    if (as_main) g_main = w;
    make_window(w, "SRS System Information", 1240, 800);
    gtk_style_context_remove_class(gtk_widget_get_style_context(w->win), "siv");
    gtk_style_context_add_class(gtk_widget_get_style_context(w->win), "srs-main");
    gtk_window_set_transient_for(GTK_WINDOW(w->win), NULL);
    hs_update();

    hb = gtk_header_bar_new();
    g_home->hb = hb;
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(hb), TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(hb), "SRS System Information");
    b = gtk_button_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(b, "Menu: save a report, options, run as root, classic view, guide (Ctrl+M)");
    g_signal_connect(b, "clicked", G_CALLBACK(on_menu_btn), NULL);
    g_home->menubtn = b;
    gtk_header_bar_pack_end(GTK_HEADER_BAR(hb), b);
    b = gtk_button_new_from_icon_name(icon_pick("utilities-system-monitor-symbolic|video-display-symbolic|system-run-symbolic"),
                                      GTK_ICON_SIZE_BUTTON);   /* The Big Top (GPU Top): between the search and the menu button */
    gtk_widget_set_tooltip_text(b, "The Big Top: the whole PC live (Performance tab, like a task manager) and each graphics card's "
                                   "activity, memory, processes, clocks, power and temperatures, like amdgpu_top (Ctrl+G)");
    g_signal_connect(b, "clicked", G_CALLBACK(on_launch), (gpointer)"gputop");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(hb), b);
    g_home->search = build_search();
    gtk_header_bar_pack_end(GTK_HEADER_BAR(hb), g_home->search);
    b = gtk_button_new_from_icon_name("view-refresh-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(b, "Read everything on this page again (F5)");
    g_signal_connect(b, "clicked", G_CALLBACK(on_refresh_btn), NULL);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(hb), b);
    {   /* privilege badge: "Full access" with root data, else "Limited (user)" and a Run as root button */
        GtkWidget *bx = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        g_home->badge = gtk_event_box_new();
        g_home->badge_icon = gtk_image_new();
        g_home->badge_lbl = label_cls("", "srs-cap", 0);
        gtk_box_pack_start(GTK_BOX(bx), g_home->badge_icon, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(bx), g_home->badge_lbl, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(g_home->badge), bx);
        gtk_widget_set_margin_start(g_home->badge, 8);
        gtk_header_bar_pack_start(GTK_HEADER_BAR(hb), g_home->badge);
        g_home->badge_root = gtk_button_new_with_label("Run as root...");
        gtk_widget_set_tooltip_text(g_home->badge_root, "Collect the root-only data once with one password prompt (srs-root, read-only)");
        gtk_widget_set_no_show_all(g_home->badge_root, TRUE);
        gtk_widget_set_valign(g_home->badge_root, GTK_ALIGN_CENTER);
        g_signal_connect(g_home->badge_root, "clicked", G_CALLBACK(on_launch), (gpointer)"root");
        gtk_header_bar_pack_start(GTK_HEADER_BAR(hb), g_home->badge_root);
    }
    gtk_window_set_titlebar(GTK_WINDOW(w->win), hb);

    paned = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(side), "srs-side");
    gtk_style_context_add_class(gtk_widget_get_style_context(side), "sidebar");
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    lb = gtk_list_box_new();
    g_home->side = lb;
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_BROWSE);
    for (c = 0; c < CAT_N; c++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        char tip[300];
        gtk_box_pack_start(GTK_BOX(row), gtk_image_new_from_icon_name(icon_pick(g_cats[c].icons), GTK_ICON_SIZE_MENU), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), label_cls(g_cats[c].title, NULL, 0), FALSE, FALSE, 0);
        static const char *const keyname[CAT_N] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Backspace" };
        if (keyname[c]) snprintf(tip, sizeof tip, "%s\n(Alt+%s)", g_cats[c].blurb, keyname[c]);
        else snprintf(tip, sizeof tip, "%s", g_cats[c].blurb);
        gtk_widget_set_tooltip_text(row, tip);
        gtk_list_box_insert(GTK_LIST_BOX(lb), row, -1);
    }
    g_signal_connect(lb, "row-selected", G_CALLBACK(on_side_row), NULL);
    gtk_container_add(GTK_CONTAINER(sw), lb);
    gtk_box_pack_start(GTK_BOX(side), sw, TRUE, TRUE, 0);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    b = gtk_button_new_with_mnemonic("Classic _view");
    gtk_widget_set_tooltip_text(b, "The SIV-style main window and panels, with every button row (Menu > Classic view)");
    g_signal_connect(b, "clicked", G_CALLBACK(on_launch), (gpointer)"classic");
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    g_home->lineup_lbl = label_cls("", "dim-label srs-cap", 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(g_home->lineup_lbl), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), g_home->lineup_lbl, FALSE, FALSE, 2);
    {
        char v[64];
        snprintf(v, sizeof v, "SRS %s", SRS_VERSION);
        gtk_box_pack_start(GTK_BOX(box), label_cls(v, "dim-label srs-cap", 0.5), FALSE, FALSE, 2);
    }
    gtk_box_pack_end(GTK_BOX(side), box, FALSE, FALSE, 0);
    gtk_widget_set_size_request(side, 230, -1);
    gtk_box_pack_start(GTK_BOX(paned), side, FALSE, FALSE, 0);

    tabs_state_load();
    empty_load();
    g_home->stack = gtk_stack_new();
    gtk_stack_set_homogeneous(GTK_STACK(g_home->stack), FALSE);   /* each page its own size: the biggest page does not set the window's minimum */
    gtk_stack_set_transition_type(GTK_STACK(g_home->stack), GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_stack_add_named(GTK_STACK(g_home->stack), build_overview(), g_cats[CAT_OVERVIEW].name);
    for (c = 1; c < CAT_N; c++)
        gtk_stack_add_named(GTK_STACK(g_home->stack), c == CAT_POWER ? power_page_new(open_item) : build_cat_page(c), g_cats[c].name);
    gtk_box_pack_start(GTK_BOX(paned), g_home->stack, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(w->win), paned);
    if (as_main) {
        g_signal_connect(w->win, "delete-event", G_CALLBACK(on_main_delete), NULL);
        g_signal_connect(w->win, "window-state-event", G_CALLBACK(on_main_state), NULL);
    }
    gtk_widget_show_all(w->win);
    layout_apply();
    lineup_label_update();
    if (g_opt_autoscan) empty_scan(0);   /* opt-in: in a child process, at most once a day, which items have nothing to show */
    home_go(CAT_OVERVIEW);
    badge_update();
    ov_update();
    if (as_main) g_idle_add(lineup_first_ask, NULL);
    gtk_widget_grab_focus(lb);
    g_home->tick = g_timeout_add(3000, home_tick, NULL);
    g_signal_connect(w->win, "show", G_CALLBACK(on_home_show), NULL);   /* back from the tray, whichever way */
}


/* tests (2.3.1): SRS_TEST_ALIGN_DUMP=FILE renders each item (SRS_TEST_ALIGN_IDS=a,b,... or "all") in a classic panel and
   writes where every cell after a tab really starts on screen: "id <TAB> line <TAB> block tag <TAB> x1,x2,...". A column
   whose cells start at different x in one block is misaligned (tests/columns-test.py). Read-only items only. */
static void align_dump_one(FILE *f, const char *id)
{
    swin *w = open_section(id);
    GtkTextIter it;
    int line, n;
    if (!w || !w->view) return;
    if (getenv("SRS_TEST_ALIGN_MAIN")) {   /* the new main window's tab font (.srs-main #panel, 9 pt) instead of the classic 8 pt */
        gtk_style_context_remove_class(gtk_widget_get_style_context(w->win), "siv");
        gtk_style_context_add_class(gtk_widget_get_style_context(w->win), "srs-main");
        while (gtk_events_pending()) gtk_main_iteration();   /* the new font first, then measure and draw with it */
        gtk_text_buffer_set_text(w->buf, "", -1);
        render(w);
    }
    while (gtk_events_pending()) gtk_main_iteration();
    if (w->commit_id) { g_source_remove(w->commit_id); w->commit_id = 0; commit_idle(w); }
    while (gtk_events_pending()) gtk_main_iteration();
    n = gtk_text_buffer_get_line_count(w->buf);
    for (line = 0; line < n; line++) {
        GtkTextIter e;
        GSList *tags, *l;
        char tag[32] = "-";
        GString *xs = g_string_new(NULL);
        gtk_text_buffer_get_iter_at_line(w->buf, &it, line);
        tags = gtk_text_iter_get_tags(&it);
        for (l = tags; l; l = l->next) {
            char *nm = NULL;
            g_object_get(l->data, "name", &nm, NULL);
            if (nm && !strncmp(nm, "atabs", 5)) snprintf(tag, sizeof tag, "%s", nm);
            g_free(nm);
        }
        g_slist_free(tags);
        e = it;
        if (!gtk_text_iter_ends_line(&e)) gtk_text_iter_forward_to_line_end(&e);
        while (gtk_text_iter_compare(&it, &e) < 0) {
            if (gtk_text_iter_get_char(&it) == '\t') {
                GtkTextIter nx = it;
                GdkRectangle r;
                gtk_text_iter_forward_char(&nx);
                while (gtk_text_iter_compare(&nx, &e) < 0 && gtk_text_iter_get_char(&nx) == '\t') {   /* an empty cell: its start too */
                    gtk_text_view_get_iter_location(GTK_TEXT_VIEW(w->view), &nx, &r);
                    g_string_append_printf(xs, "%s%d", xs->len ? "," : "", r.x);
                    gtk_text_iter_forward_char(&nx);
                }
                gtk_text_view_get_iter_location(GTK_TEXT_VIEW(w->view), &nx, &r);
                g_string_append_printf(xs, "%s%d", xs->len ? "," : "", r.x);
                it = nx;
                continue;
            }
            gtk_text_iter_forward_char(&it);
        }
        if (xs->len) fprintf(f, "%s\t%d\t%s\t%s\n", id, line, tag, xs->str);
        g_string_free(xs, TRUE);
    }
    gtk_widget_destroy(w->win);
    while (gtk_events_pending()) gtk_main_iteration();
}
/* tests (SRS_TEST_TAB_DUMP=file): the tab that is open on the current page - its page, its name, the tab before it, the
   targets of every button on it and its text - then SRS ends (SRS_TEST_TAB_HOLD: it stays, for a screenshot). Read-only,
   like the tab itself. */
static void tab_dump_buttons(GtkWidget *w, gpointer d)
{
    GString *g = d;
    const char *t = GTK_IS_BUTTON(w) ? g_object_get_data(G_OBJECT(w), "target") : NULL;
    if (t) g_string_append_printf(g, "%s%s", g->len ? "," : "", t);
    else if (GTK_IS_BUTTON(w) && !GTK_IS_SWITCH(w)) g_string_append_printf(g, "%s?", g->len ? "," : "");   /* a button the test does not know */
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), tab_dump_buttons, d);
}
static gboolean tab_dump(gpointer d)
{
    FILE *f;
    GtkNotebook *nb;
    GtkWidget *pg, *prev;
    swin *t, *pt;
    int cat, at;
    char title[200] = "", before[200] = "";
    (void)d;
    if (!g_home) exit(3);
    cat = g_home->cur;
    nb = GTK_NOTEBOOK(g_home->nb[cat]);
    at = gtk_notebook_get_current_page(nb);
    pg = at >= 0 ? gtk_notebook_get_nth_page(nb, at) : NULL;
    t = pg ? g_object_get_data(G_OBJECT(pg), "swin") : NULL;
    if (!t || !t->buf) exit(3);
    {   /* 4.3 Task 33 (tests, SRS_TESTING=1): SRS_TEST_RUNON_PICK=<n> picks entry n of the page's Run on choice first, through
           the drop-down itself (its own handler stores the key) */
        const char *ts = getenv("SRS_TESTING"), *pk = getenv("SRS_TEST_RUNON_PICK");
        if (t->bm_runon && ts && !strcmp(ts, "1") && pk) gtk_combo_box_set_active(GTK_COMBO_BOX(t->bm_runon), atoi(pk));
    }
    if (!(f = fopen(getenv("SRS_TEST_TAB_DUMP"), "w"))) exit(3);
    item_title(t->id, title, sizeof title);
    prev = at > 0 ? gtk_notebook_get_nth_page(nb, at - 1) : NULL;
    pt = prev ? g_object_get_data(G_OBJECT(prev), "swin") : NULL;
    if (pt) item_title(pt->id, before, sizeof before);
    {
        GString *b = g_string_new(NULL);
        GtkTextIter a, e;
        char *txt;
        tab_dump_buttons(pg, b);
        gtk_text_buffer_get_bounds(t->buf, &a, &e);
        txt = gtk_text_buffer_get_text(t->buf, &a, &e, FALSE);
        fprintf(f, "page=%s\ntab=%s\nafter=%s\nitem=%s\nbuttons=%s\n", g_cats[cat].title, title, before, t->id, b->str);
        if (t->kind == W_BENCH && (t->sub == BK_BENCH || t->sub == BK_CACHEMEM)) {   /* 4.3 Task 33: the Run on choice, or "hidden" */
            int i;
            fprintf(f, "runon=");
            if (!t->bm_runon) fprintf(f, "hidden");
            if (t->bm_runon) {
                GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(t->bm_runon));
                GtkTreeIter it;
                gboolean more = gtk_tree_model_get_iter_first(m, &it);
                for (i = 0; more; i++, more = gtk_tree_model_iter_next(m, &it)) {
                    char *l = NULL;
                    gtk_tree_model_get(m, &it, 0, &l, -1);
                    fprintf(f, "%s%s", i ? "|" : "", l ? l : "");
                    g_free(l);
                }
                fprintf(f, " active=%d", gtk_combo_box_get_active(GTK_COMBO_BOX(t->bm_runon)));
            }
            fprintf(f, "\n");
        }
        fprintf(f, "%s\n", txt);
        g_free(txt);
        g_string_free(b, TRUE);
    }
    fclose(f);
    {   /* 4.3 final review X2 (tests, SRS_TESTING=1): SRS_TEST_TAB_COPY=<file> - the tab's Copy, as its button does it
           (on_tab_btn: tab_copy draws a tab not drawn yet - Boot Check opens on its page, not its Report - then copy_all:
           Options > Redact), then what is on the clipboard (this process owns it) into the file */
        const char *ts = getenv("SRS_TESTING"), *cp = getenv("SRS_TEST_TAB_COPY");
        if (ts && !strcmp(ts, "1") && cp && (f = fopen(cp, "w"))) {
            char *c;
            tab_copy(t);
            c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
            fprintf(f, "%s\n", c ? c : "(empty)");
            g_free(c);
            fclose(f);
        }
        /* 4.3 release check I-1 (tests): SRS_TEST_MENU_COPY=<file> - Menu > Copy This Tab on this tab, then the clipboard */
        cp = getenv("SRS_TEST_MENU_COPY");
        if (ts && !strcmp(ts, "1") && cp && (f = fopen(cp, "w"))) {
            char *c;
            hmenu_copy(t);
            c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
            fprintf(f, "%s\n", c ? c : "(empty)");
            g_free(c);
            fclose(f);
        }
    }
    if (getenv("SRS_TEST_TAB_HOLD")) return G_SOURCE_REMOVE;   /* the test takes a screenshot, then ends SRS itself */
    exit(0);
    return G_SOURCE_REMOVE;
}
/* tests (SRS_TESTING=1, SRS_TEST_PROBLEMS_REPORT=FILE): Problems and errors' Report once its worker's reading is in -
   the text of every window with the item - then SRS ends */
static void pr_test_dump(void)
{
    const char *t = getenv("SRS_TESTING");
    FILE *f;
    guint i;
    if (!t || strcmp(t, "1") || !(f = fopen(getenv("SRS_TEST_PROBLEMS_REPORT"), "w"))) return;
    for (i = 0; i < g_wins->len; i++) {
        swin *x = g_ptr_array_index(g_wins, i);
        GtkTextIter a, e;
        char *txt;
        if (!pr_is(x) || !x->buf || !x->rendered) continue;
        gtk_text_buffer_get_bounds(x->buf, &a, &e);
        txt = gtk_text_buffer_get_text(x->buf, &a, &e, FALSE);
        fprintf(f, "---report %s\n%s\n", x->embedded ? "tab" : "panel", txt);
        g_free(txt);
    }
    if (getenv("SRS_TEST_PROBLEMS_COPY")) {   /* what Copy put on the clipboard (this process owns it) */
        char *c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        fprintf(f, "---copy\n%s\n", c ? c : "(empty)");
        g_free(c);
    }
    fprintf(f, "---end\n");
    fclose(f);
    exit(0);
}
/* tests (SRS_TESTING=1, SRS_TEST_EXPLAIN_MENU=header|classic|tray[,report]): that menu as its own builder makes it, its
   "Explain an Error..." entry activated (gtk_menu_item_activate: the entry's own handler); ",report" opens Problems and
   errors on its Report first. Standard error gets the entry's label and accessible name and where the window is then;
   the page's own dump (SRS_TEST_EXPLAIN_GUI_DUMP, explain_gui.c) says which page is shown and where the keyboard is */
static gboolean explain_menu_test(gpointer d)
{
    const char *m = getenv("SRS_TEST_EXPLAIN_MENU");
    GtkWidget *menu, *found = NULL, *dummy = NULL;
    GList *l, *kids;
    AtkObject *ao;
    swin *t;
    if (!d && strstr(m, ",report") && g_home) {   /* first: the tab open on its Report */
        t = tab_add(cat_of_id("problems"), "problems", 0);   /* built unselected: its Problems page is never mapped (read) here */
        if (t && t->stack) gtk_stack_set_visible_child_name(GTK_STACK(t->stack), "report");
        home_go(cat_of_id("problems"));
        t = tab_add(cat_of_id("problems"), "problems", 1);   /* now shown, on its Report */
        fprintf(stderr, "SRS-TEST: explain menu: before: tab %s on %s\n", t ? t->id : "-", t && t->stack ? gtk_stack_get_visible_child_name(GTK_STACK(t->stack)) : "-");
        g_timeout_add(800, explain_menu_test, GINT_TO_POINTER(1));
        return G_SOURCE_REMOVE;
    }
    if (!strncmp(m, "header", 6)) menu = header_menu_new();
    else if (!strncmp(m, "classic", 7)) { menu = gtk_menu_new(); build_menu(menu); gtk_widget_show_all(menu); }
    else if (!strncmp(m, "tray", 4)) menu = tray_menu_new(&dummy);
    else { fprintf(stderr, "SRS-TEST: explain menu: unknown menu %s\n", m); exit(4); }
    g_object_ref_sink(menu);
    kids = gtk_container_get_children(GTK_CONTAINER(menu));
    for (l = kids; l; l = l->next)
        if (GTK_IS_MENU_ITEM(l->data) && gtk_menu_item_get_label(l->data) && strstr(gtk_menu_item_get_label(l->data), "plain an Error")) found = l->data;
    g_list_free(kids);
    if (!found) { fprintf(stderr, "SRS-TEST: explain menu %s: no Explain an Error entry\n", m); exit(4); }
    ao = gtk_widget_get_accessible(found);
    fprintf(stderr, "SRS-TEST: explain menu %s: label=%s underline=%d accessible=%s\n", m, gtk_menu_item_get_label(GTK_MENU_ITEM(found)),
            gtk_menu_item_get_use_underline(GTK_MENU_ITEM(found)), ao && atk_object_get_name(ao) ? atk_object_get_name(ao) : "(none)");
    gtk_menu_item_activate(GTK_MENU_ITEM(found));
    t = g_home ? home_cur_tab() : NULL;
    fprintf(stderr, "SRS-TEST: explain menu %s: now page=%s tab=%s\n", m, g_home ? g_cats[g_home->cur].title : "(no main window)", t ? t->id : "-");
    gtk_widget_destroy(menu);
    g_object_unref(menu);
    return G_SOURCE_REMOVE;
}
/* tests (SRS_TESTING=1, SRS_TEST_REPORT_ENTRY=header|about-tab|about-panel): press Report a Problem in the window's Menu
   (built by its own builder; gtk_menu_item_activate runs the entry's own handler), on the About tab or on the classic
   About panel (gtk_button_clicked); the dialog answers itself (SRS_TEST_REPORT_ANSWER), then SRS ends */
static GtkWidget *rp_find_btn(GtkWidget *w)
{
    GtkWidget *r = NULL;
    if (GTK_IS_BUTTON(w) && g_object_get_data(G_OBJECT(w), "target") && !strcmp(g_object_get_data(G_OBJECT(w), "target"), "!report")) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *k = gtk_container_get_children(GTK_CONTAINER(w)), *l;
        for (l = k; l && !r; l = l->next) r = rp_find_btn(l->data);
        g_list_free(k);
    }
    return r;
}
static const char *rp_btn_label(GtkWidget *b)
{
    GtkWidget *c = gtk_bin_get_child(GTK_BIN(b));
    if (gtk_button_get_label(GTK_BUTTON(b))) return gtk_button_get_label(GTK_BUTTON(b));
    if (c && GTK_IS_CONTAINER(c)) {   /* a tab-bar button: an icon and a label */
        GList *k = gtk_container_get_children(GTK_CONTAINER(c)), *l;
        const char *s = NULL;
        for (l = k; l && !s; l = l->next) if (GTK_IS_LABEL(l->data)) s = gtk_label_get_label(l->data);
        g_list_free(k);
        return s ? s : "-";
    }
    return c && GTK_IS_LABEL(c) ? gtk_label_get_label(GTK_LABEL(c)) : "-";
}
static gboolean report_entry_test(gpointer d)
{
    const char *e = getenv("SRS_TEST_REPORT_ENTRY");
    (void)d;
    if (!strcmp(e, "header")) {
        GtkWidget *menu = header_menu_new(), *found = NULL;
        const char *before = "-", *after = "-";
        GList *k, *l;
        AtkObject *ao;
        g_object_ref_sink(menu);
        k = gtk_container_get_children(GTK_CONTAINER(menu));
        for (l = k; l; l = l->next) {
            const char *lab = GTK_IS_MENU_ITEM(l->data) && !GTK_IS_SEPARATOR_MENU_ITEM(l->data) ? gtk_menu_item_get_label(l->data) : NULL;
            if (!lab) continue;
            if (found && !strcmp(before, "-")) before = lab;
            if (!found && strstr(lab, "Report a")) found = l->data;
            else if (!found) after = lab;
        }
        g_list_free(k);
        if (!found) { fprintf(stderr, "SRS-TEST: report entry header: no Report a Problem entry\n"); exit(4); }
        ao = gtk_widget_get_accessible(found);
        fprintf(stderr, "SRS-TEST: report entry header: label=%s underline=%d accessible=%s\n", gtk_menu_item_get_label(GTK_MENU_ITEM(found)),
                gtk_menu_item_get_use_underline(GTK_MENU_ITEM(found)), ao && atk_object_get_name(ao) ? atk_object_get_name(ao) : "(none)");
        fprintf(stderr, "SRS-TEST: report entry header: after=%s before=%s\n", after, before);
        gtk_menu_item_activate(GTK_MENU_ITEM(found));
        gtk_widget_destroy(menu);
        g_object_unref(menu);
    } else if (!strcmp(e, "about-tab") || !strcmp(e, "about-panel")) {
        GList *tl = gtk_window_list_toplevels(), *l;
        GtkWidget *b = NULL;
        for (l = tl; l && !b; l = l->next)
            if (!strcmp(e, "about-tab") ? g_home && l->data == g_home->w->win : !g_home || l->data != g_home->w->win) b = rp_find_btn(l->data);
        g_list_free(tl);
        if (!b) { fprintf(stderr, "SRS-TEST: report entry %s: no Report a Problem button\n", e); exit(4); }
        fprintf(stderr, "SRS-TEST: report entry %s: label=%s\n", e, rp_btn_label(b));
        gtk_button_clicked(GTK_BUTTON(b));
    } else { fprintf(stderr, "SRS-TEST: report entry: unknown entry %s\n", e); exit(4); }
    fprintf(stderr, "SRS-TEST: report entry %s: done\n", e);
    exit(0);
    return G_SOURCE_REMOVE;
}
static gboolean align_dump(gpointer d)
{
    FILE *f = fopen(getenv("SRS_TEST_ALIGN_DUMP"), "w");
    const char *ids = getenv("SRS_TEST_ALIGN_IDS");
    (void)d;
    if (f) {
        if (!ids || !strcmp(ids, "all")) {
            int i, n = srs_section_count();
            for (i = 0; i < n; i++) {   /* ping sends packets: not here */
                const srs_item *it = srs_section_at(i);
                if (it && it->id && strcmp(it->id, "ping")) { align_dump_one(f, it->id); fflush(f); }
            }
        } else {
            char *v = g_strdup(ids), *t, *sv = NULL;
            for (t = strtok_r(v, ",", &sv); t; t = strtok_r(NULL, ",", &sv)) { align_dump_one(f, t); fflush(f); }
            g_free(v);
        }
        fclose(f);
    }
    exit(0);
    return G_SOURCE_REMOVE;
}
/* srs-gui --gpu-burn-child: the built-in GPU Burnin of the Stress & Burnin window, as its own process. Reports through
   the --live file (gb_live) about twice a second, writes the result and the history line like the CLI gpu-burn
   (~/.cache/srs/bench-gpuburn.txt), and ends cleanly on SIGTERM / SIGINT (Stop, or SRS closing). */
static volatile int g_gbc_cancel;
static const char *g_gbc_live;
static gpuburn_snap g_gbc_snap;
static void gbc_sig(int sig) { (void)sig; g_gbc_cancel = 1; }
static void gbc_write(int done, int rc, const char *why)
{
    char tmp[800];
    FILE *f;
    gb_live l;
    if (!g_gbc_live) return;
    memset(&l, 0, sizeof l);
    l.magic = GB_LIVE_MAGIC;
    l.size = sizeof l;
    l.done = done;
    l.rc = rc;
    snprintf(l.why, sizeof l.why, "%s", why ? why : "");
    l.snap = g_gbc_snap;
    snprintf(tmp, sizeof tmp, "%s.tmp", g_gbc_live);
    if (!(f = fopen(tmp, "wb"))) return;
    {   /* closed once, whatever the write did (3.0 Codex review run 3 F24: a flush that failed in fclose was closed again) */
        int wrote = fwrite(&l, sizeof l, 1, f) == 1, closed = fclose(f) == 0;
        if (wrote && closed) rename(tmp, g_gbc_live);   /* the reader never sees half a file */
        else unlink(tmp);
    }
}
static void gbc_cb(const gpuburn_snap *sn, void *ud)
{
    (void)ud;
    g_gbc_snap = *sn;
    gbc_write(0, 0, "");
}
static int gpu_burn_child_main(int argc, char **argv)
{
    gpuburn_cfg c;
    srs_out o;
    struct sigaction sa;
    char why[1024] = "";   /* (fix round 2, R-4: the ROCm refusal is about 470 bytes) */
    int i, rc;
    gpuburn_cfg_default(&c);
    for (i = 2; i + 1 < argc; i += 2) {
        const char *a = argv[i], *v = argv[i + 1];
        if (!strcmp(a, "--backend")) c.backend = atoi(v);
        else if (!strcmp(a, "--device")) c.device = atoi(v);
        else if (!strcmp(a, "--pci")) snprintf(c.device_pci, sizeof c.device_pci, "%s", v);
        else if (!strcmp(a, "--prec")) c.prec = atoi(v) == GP_FP64 ? GP_FP64 : GP_FP32;
        else if (!strcmp(a, "--seconds")) c.seconds = atof(v);
        else if (!strcmp(a, "--limit")) c.limit_c = atof(v);
        else if (!strcmp(a, "--live")) g_gbc_live = v;
        else if (!strcmp(a, "--rocm-opencl-rdna4")) gb_rocm_choice_set(!strcmp(v, "allow") ? GB_ROCM_ALLOW : !strcmp(v, "skip") ? GB_ROCM_AVOID : GB_ROCM_ASK);
    }
    if (c.backend < GPUBURN_AUTO || c.backend >= GB_N) c.backend = GPUBURN_AUTO;
    /* (3.0 Codex review run 3 F12: written so that a value that is no number - NaN - is replaced too) */
    if (!(c.seconds >= 1)) c.seconds = 1;
    if (!(c.seconds <= 86400)) c.seconds = 86400;
    if (!(c.limit_c >= 50 && c.limit_c <= 120)) c.limit_c = 100;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = gbc_sig;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    gpu_quiet_layers();
    if (getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1")) c.software_only = 1;
    if (getenv("SRS_TEST_GB_NMAX")) c.n_max = atoi(getenv("SRS_TEST_GB_NMAX"));   /* tests: small matrices on lavapipe */
    c.cb = gbc_cb;
    so_text_init(&o, stdout);
    gbc_write(0, 0, "");
    rc = bench_gpuburn(&c, &o, &g_gbc_cancel, why, sizeof why);
    if (why[0]) fprintf(stderr, "GPU Burnin: %s\n", why);
    gbc_write(1, rc, why);
    fflush(stdout);
    fflush(stderr);
    /* _exit: a driver thread left behind after a hung call must not keep the process alive in exit handlers */
    _exit(rc == 0 ? GPUB_EXIT_PASS : rc == 1 ? GPUB_EXIT_STOPPED : rc == 2 ? GPUB_EXIT_FAIL : rc == -1 ? GPUB_EXIT_NOTSTARTED : GPUB_EXIT_EARLY);
}

int main(int argc, char **argv)
{
    const char *autop;
    char *base = g_path_get_basename(argv[0]);
    snprintf(g_image, sizeof g_image, "%s", base);
    g_free(base);
    if (argc > 1 && !strcmp(argv[1], "--power-recorder")) return power_recorder_main(argc, argv);   /* Power & Cost, no window */
    if (argc > 1 && !strcmp(argv[1], "--boot-check-notify")) return bootcheck_notify_main(argc > 2 ? argv[2] : NULL);   /* 4.3: Boot Check's login notification, no window */
    if (argc > 1 && !strcmp(argv[1], "--gpu-burn-child")) return gpu_burn_child_main(argc, argv);   /* Stress & Burnin's GPU part */
    if (argc > 1 && !strcmp(argv[1], "--gpu-compare-child")) return gpu_compare_child_main(argc, argv);   /* 2.6.0: GPU Compute comparison */
    if (argc > 1 && !strcmp(argv[1], "--gpu-rocm-check")) return gpu_rocm_check_main(0);
    if (argc > 1 && !strcmp(argv[1], "--gpu-rocm-check-auto")) return gpu_rocm_check_main(1);   /* 4.0: lists OpenCL names only, opens nothing */
    if (argc > 1 && !strcmp(argv[1], "--test-rocm-pre-check") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) {   /* tests: the GUI's pre-check alone, no window */
        GtkWidget *tw = NULL;
        swin *tabw = NULL;
        if (argc > 3 && !strcmp(argv[3], "tab")) {   /* an embedded tab: its swin is freed (removed from g_wins) while the window lives on */
            tabw = g_new0(swin, 1);
            g_wins = g_ptr_array_new();
            g_ptr_array_add(g_wins, tabw);
            g_timeout_add(400, test_tab_gone_idle, tabw);
        }
        if (argc > 3 && !strcmp(argv[3], "window") && gtk_init_check(&argc, &argv)) {   /* a window that is closed while the check waits (close button / tray Exit / quit) */
            tw = gtk_window_new(GTK_WINDOW_TOPLEVEL);
            gtk_widget_show(tw);
            g_timeout_add(400, test_destroy_idle, tw);
        }
        if (argc > 2 && !strcmp(argv[2], "hip")) printf("rocm pre-check: %d\n", rocm_burn_check(GB_HIP, argc > 3 ? argv[3] : "", NULL, NULL));   /* 4.0: HIP, from /sys */
        else if (argc > 2 && !strcmp(argv[2], "cuda")) printf("rocm pre-check: %d\n", rocm_burn_check(GB_CUDA, argc > 3 ? argv[3] : "", NULL, NULL));   /* ZLUDA's CUDA */
        else printf("rocm pre-check: %d\n", rocm_rdna4_listed(argc > 2 && !strcmp(argv[2], "auto"), tw, tabw));
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--test-rocm-dialog") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && gtk_init_check(&argc, &argv)) {
        /* tests: the ROCm question's dialog, built as the run shows it, its texts and buttons printed (nothing waits for an answer) */
        GtkWidget *m = rocm_dialog_new(), *area = gtk_dialog_get_action_area(GTK_DIALOG(m));
        GList *bl = gtk_container_get_children(GTK_CONTAINER(area)), *it;
        gchar *pt = NULL, *st = NULL;
        g_object_get(m, "text", &pt, "secondary-text", &st, NULL);
        printf("title: %s\ntext: %s\nsecondary: %s\n", gtk_window_get_title(GTK_WINDOW(m)), pt ? pt : "", st ? st : "");
        for (it = bl; it; it = it->next) if (GTK_IS_BUTTON(it->data)) printf("button: %s\n", gtk_button_get_label(GTK_BUTTON(it->data)));
        g_list_free(bl);
        g_free(pt);
        g_free(st);
        gtk_widget_destroy(m);
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--tray")) { static char gt[] = "--gui-tray"; argv[1] = gt; }   /* srs-gui --tray = --gui-tray */
    if (argc > 1 && strncmp(argv[1], "--g", 3)) return srs_cli_main(argc, argv);   /* CLI mode, like SIV64X -save */
    if (argc > 1 && !strcmp(argv[1], "--gui-scan-empty")) return scan_empty_main();   /* child of the main window */
    if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && getenv("SRS_TEST_SETTINGS_REDACT")) {
        /* tests only (3.0, owner: reports redacted by default): the Redact option as SRSDEF.ini gives it, then the file
           saved as any change of an option saves it; no window, no display needed */
        settings_load();
        printf("SRS-TEST: redact reports = %d\n", g_opt_redact);
        settings_save();
        return 0;
    }
    gethostname(g_host, sizeof g_host);
    srs_problems_async = pr_async;   /* 3.1: Problems and errors' report reads its logs in a worker thread */
    srs_mce_async = mc_async;        /* 4.0.1: the Machine Checks item reads the journal in a worker thread */
    srs_resets_async = rh_async;     /* 4.2.1: the Reset history item reads the journal in a worker thread */
    bootcheck_bootroot_on = bootroot_on;   /* 4.3: the Boot Check page's status line (asked in its worker) */
    bootcheck_login_hint = bootcheck_hint;   /* 4.3: its one-time line "Check at login is off." */
    if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) bootcheck_option_test = bootcheck_option_probe;   /* 4.3 tests */
    /* GTK_THEME (e.g. adw-gtk3-dark) would override the in-app theme choice: remember it for
       "Follow desktop", then let the Theme option drive Adwaita light / dark for this process */
    if (getenv("GTK_THEME")) snprintf(g_env_theme, sizeof g_env_theme, "%s", getenv("GTK_THEME"));
    g_unsetenv("GTK_THEME");
    gtk_init(&argc, &argv);
    gpu_quiet_layers();   /* before any thread: no Vulkan overlay layers (MangoHud ...) in the GPU benchmarks */
    g_gpu_software_only = getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1");
    {   /* 3.2: see on_quit_signal (after gpu_quiet_layers: GLib's signal watch starts a thread). A signal SRS was started with ignored (nohup, a backgrounded script) stays ignored */
        static const int qs[3] = { SIGTERM, SIGHUP, SIGINT };
        int i;
        for (i = 0; i < 3; i++) {
            struct sigaction old;
            if (sigaction(qs[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN) continue;
            g_unix_signal_add_full(G_PRIORITY_HIGH, qs[i], on_quit_signal, GINT_TO_POINTER(qs[i]), NULL);
        }
    }
    settings_load();
    {   /* which main window: the new one, or the classic SIV-style one (--gui-classic / Options) */
        int i;
        g_classic_session = g_opt_classic;
        for (i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--gui-classic")) g_classic_session = 1;
            else if (!strcmp(argv[i], "--gui-new")) g_classic_session = 0;
        }
    }
    if (!g_theme_set) g_theme = g_classic_session ? TH_LIGHT : TH_SYSTEM;   /* no Theme= yet: classic stays light, new follows the desktop */
    bootcheck_login_default();   /* 4.3: Check each boot and tell me what changed, never set yet: on where the boot unit is on,
                                    on a new install (it writes its own SRSDEF.ini keys only) */
    bootcheck_login_refresh();   /* (an AppImage that moved: the entry follows it) */
    theme_apply();
    text_size_apply(0);   /* at start: nothing is shown yet, the reports' tab stops are made at this size */
    gdk_event_handler_set(text_size_events, NULL, NULL);   /* Ctrl + mouse wheel */
    {
        char *icon = g_build_filename(g_get_user_data_dir(), "icons", "hicolor", "256x256", "apps", "srs.png", NULL);
        if (g_file_test(icon, G_FILE_TEST_EXISTS)) gtk_window_set_default_icon_from_file(icon, NULL);
        g_free(icon);
    }
    g_wins = g_ptr_array_new();
    ctw_set_copy_hook(clip_redacted_rc);   /* 4.0: at startup, before any window or tab: CPU Tuning's Copy report is masked by Options > Redact */
    ctw_set_open_item_hook(open_item);   /* 4.0: CPU Tuning > Curve Optimizer > Open CO Search (shown only when the item exists) */
    {
        int i, start_hidden = g_opt_start_tray;
        for (i = 1; i < argc; i++) if (!strcmp(argv[i], "--gui-tray")) { start_hidden = 1; g_opt_tray = 1; }   /* autostart */
        if (g_classic_session) open_main(1); else home_open(1);
        tray_apply();
        perf_tray_start();   /* the meter icons, when Telemetry Icons is on */
        g_timeout_add_seconds(1, load_ui_tick, NULL);   /* one load at a time: Run / Start of the other pages */
        if (start_hidden) srs_hide_all();   /* only hides when a tray icon really exists */
    }
    if (getenv("SRS_TEST_ALIGN_DUMP")) g_timeout_add(1500, align_dump, NULL);   /* tests: column alignment */
    if (getenv("SRS_TEST_TAB_DUMP")) g_timeout_add(2500, tab_dump, NULL);       /* tests: the tab opened with --gui-open */
    if (getenv("SRS_TEST_EXPLAIN_MENU") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1"))
        g_timeout_add(1500, explain_menu_test, NULL);                            /* tests: the menus' Explain an Error... */
    if (getenv("SRS_TEST_SAVE_REPORT") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1"))
        g_timeout_add(1500, save_report_test, NULL);                             /* tests: Save Report, and its failure (4.3.2) */
    if (getenv("SRS_TEST_REPORT_ENTRY") && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1"))
        g_timeout_add(1500, report_entry_test, NULL);                            /* tests: Report a Problem... (4.2 C) */
    autop = getenv("SRS_OPEN");   /* comma-separated items or tool names to open at start */
    {
        int i;
        for (i = 1; i < argc; i++) if (!strncmp(argv[i], "--gui-open=", 11)) autop = argv[i] + 11;   /* menu entries / jump list */
    }
    if (autop) {
        char tmp[2048], *t, *save;
        snprintf(tmp, sizeof tmp, "%s", autop);
        for (t = strtok_r(tmp, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
            if (!strcmp(t, "burnin")) open_tool(W_BURN, 0);
            else if (!strcmp(t, "stress")) open_tool(W_BURN, 1);
            else if (!strcmp(t, "stressburn")) open_tool(W_BURN, 3);
            else if (!strcmp(t, "acpieval")) acpi_eval_dialog();
            else if (!strcmp(t, "lists")) lists_update_dialog();
            else if (!strcmp(t, "bench")) open_tool(W_BENCH, BK_BENCH);
            else if (!strcmp(t, "ipi")) open_tool(W_BENCH, BK_IPI);
            else if (!strcmp(t, "latency")) open_tool(W_BENCH, BK_LAT);
            else if (!strcmp(t, "pi")) open_tool(W_BENCH, BK_PI);
            else if (!strcmp(t, "crypto")) open_tool(W_BENCH, BK_CRYPTO);
            else if (!strcmp(t, "prime")) open_tool(W_BENCH, BK_PRIME);
            else if (!strcmp(t, "cachemem")) open_tool(W_BENCH, BK_CACHEMEM);
            else if (!strcmp(t, "storagebench")) open_tool(W_BENCH, BK_STORAGE);
            else if (bench_tool_sub(t) >= 0) open_tool(W_BENCH, bench_tool_sub(t));
            else if (!strcmp(t, "idlookup")) open_tool(W_IDLOOKUP, 0);
            else if (!strcmp(t, "find")) open_tool(W_FIND, 0);
            else if (!strcmp(t, "explain")) open_explain();   /* 3.1: Problems and errors, the Explain a line box */
            else if (!strcmp(t, "bootcheck")) open_bootcheck();   /* 4.3: the Boot Check page, also from the classic view */
            else if (!strcmp(t, "menu")) popup_menu(g_main->win);
            else if (!strcmp(t, "cudatoolkit")) g_idle_add(ctk_open_idle, GINT_TO_POINTER(0));   /* Options > NVIDIA CUDA toolkit */
            else if (!strcmp(t, "cudaask")) g_idle_add(ctk_open_idle, GINT_TO_POINTER(1));       /* the question before a CUDA run */
            else if (!strcmp(t, "loadterms")) g_idle_add(terms_open_idle, NULL);                  /* Options > Load test terms */
            else if (!strcmp(t, "power-cost") && g_home) home_go(CAT_POWER);
            else if (!strcmp(t, "gputop")) gpu_top_window_open(g_main ? GTK_WINDOW(g_main->win) : NULL);
            else if (!strcmp(t, "cputune")) ctw_open(g_main ? GTK_WINDOW(g_main->win) : NULL);   /* 4.0: --gui-open=cputune, the CPU Tuning window */
            else if (!strcmp(t, "gputune")) open_item("gpu-tuning");   /* --gui-open=gputune: the SRS Burner (GPU Tuning) tab */
            else if (!strcmp(t, "gputune-vrm")) open_expert_vrm();   /* 3.0: the VRM page, warning first */
            else if (!strcmp(t, "traysettings")) perf_tray_settings_dialog(g_main ? GTK_WINDOW(g_main->win) : NULL);
            else open_item(t);
        }
    }
    gtk_main();
    cycler_tab_shutdown();   /* 3.2: a Core Cycler Stop under way ends first, so its record says "stopped" */
    co_search_tab_shutdown();   /* 4.0 A: so does a CO search */
    memtest_tab_shutdown();   /* 4.0: the same for Memory Test */
    if (cpw_shutdown) cpw_shutdown();   /* 4.0 D: a live CPU session ends (start values back) before the CPU Tuning window goes */
    ctw_shutdown();   /* 4.0: the CPU Tuning window's sampler stops */
    ctw_exit_offer();   /* 4.0: an ec_sys SRS loaded: Unload it? (only SRS's own marker) */
    perf_tray_shutdown();   /* take the meter icons off the tray */
    return 0;
}
