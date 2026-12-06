/* tests/memtest_unit.c - Memory Test (SRS 4.0, chain B Task 5): sizing, the safety-net decision, machine-check unit classes,
 * hwpoison lines, EDAC and the read-only system readers. Everything reads a made-up root (SRS_TEST_SYSFS_ROOT) or the
 * SRS_TEST_MEMTEST_* hooks; nothing touches the real /sys or /proc and nothing loads memory.
 * usage: memtest-unit <tests/kmsg_fixtures>
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mce_watch.h"
#include "memtest_sys.h"
#include "sec.h"

/* so_root_file (sec_core.c) is linked for the timings line; its section registry is not part of this test */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); checks++; \
    if (a_ != b_) { fails++; printf("FAIL %s:%d: %s = %lld, want %lld\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)

static const char *fxdir = "tests/kmsg_fixtures";
static char root[256];

static void wr(const char *rel, const char *txt)
{
    char p[600], d[600];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    snprintf(d, sizeof d, "%s", p);
    for (char *s = d + strlen(root) + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(d, 0755); *s = '/'; }
    FILE *f = fopen(p, "w");
    if (!f) { printf("cannot write %s\n", p); exit(2); }
    fputs(txt, f);
    fclose(f);
}
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { printf("cannot read %s\n", path); exit(2); }
    char *b = calloc(1, 1 << 16);
    size_t n = fread(b, 1, (1 << 16) - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}
static char *fixture(const char *name)
{
    char p[400];
    snprintf(p, sizeof p, "%s/%s", fxdir, name);
    return slurp(p);
}
static void rmtree(const char *p)
{
    char c[700];
    if (strncmp(p, "/tmp/", 5) && !getenv("TMPDIR")) return;
    snprintf(c, sizeof c, "rm -rf '%s'", p);
    if (system(c)) {}
}
static void fresh_root(void)
{
    if (root[0]) rmtree(root);
    const char *t = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/memtest-unit-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(root)) { printf("mkdtemp failed\n"); exit(2); }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
}

/* ------------------------------------------------------------------ sizing */

static mtest_size_in owner_pc(void)
{
    mtest_size_in in; memset(&in, 0, sizeof in);
    in.avail_mib = 20480; in.total_mib = 32768; in.gran_mib = 16; in.workers_asked = 16; in.ncpu_allowed = 32;
    return in;
}
static int warn_has(const mtest_size_out *o, const char *s)
{
    for (int i = 0; i < o->warn_n; i++) if (strstr(o->warn[i], s)) return 1;
    return 0;
}

static void t_size_owner_pc(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 0); CHECK_EQ(o.workers, 16); CHECK_EQ(o.headroom_mib, 3276); CHECK_EQ(o.per_mib, 1072);
    CHECK_EQ(o.total_mib, 17152); CHECK_EQ(o.warn_n, 0);
}
static void t_size_window(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.per_worker_max_mib = 1232; in.workers_asked = 8;
    mtest_size(&in, &o);
    CHECK_EQ(o.per_mib, 1232); CHECK_EQ(o.total_mib, 9856); CHECK_EQ(o.refuse, 0);
    CHECK(warn_has(&o, "Only")); CHECK(warn_has(&o, "of 32 GB"));
    CHECK(warn_has(&o, "9.6 GB"));                         /* how much is tested, then how much is installed */
}
static void t_size_profile_headroom(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.profile_headroom_mib = 6000;
    mtest_size(&in, &o);
    CHECK_EQ(o.headroom_mib, 6000); CHECK_EQ(o.total_mib, (20480 - 6000) / 16 / 16 * 16 * 16);
    in.profile_headroom_mib = 1000; in.total_mib = 8192; in.avail_mib = 6000;      /* 2048 floor beats 819 and 1000 */
    mtest_size(&in, &o);
    CHECK_EQ(o.headroom_mib, 2048);
}
static void t_size_more_than_auto(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.user_total_mib = 19000;
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 0); CHECK_EQ(o.total_mib, 18944);   /* 19000 / 16 = 1187 -> 1184 per worker */
    CHECK(o.warn_n >= 1 && !strncmp(o.warn[0], "this leaves only", 16));
    CHECK(strstr(o.warn[0], "1536 MB") != NULL);
    CHECK(strstr(o.warn[0], "Start anyway?") != NULL);
    in.user_total_mib = 10000;                              /* below auto: no such warning */
    mtest_size(&in, &o);
    CHECK(!warn_has(&o, "this leaves only")); CHECK_EQ(o.total_mib, 9984);
    in.user_total_mib = 0; in.user_per_worker_mib = 1200;   /* per worker asked: 16 x 1200 = 19200 */
    mtest_size(&in, &o);
    CHECK_EQ(o.per_mib, 1200); CHECK(warn_has(&o, "this leaves only"));
}
static void t_size_too_small(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.avail_mib = 2500;
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 1); CHECK(strstr(o.why, "memory out of range") != NULL);
    in.avail_mib = 2048 + 16 * 15; in.total_mib = 8192;     /* 240 MiB over 16 workers = 15 each: below 16 */
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 1);
    in.avail_mib = 2048 + 16 * 16;                          /* exactly 16 each */
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 0); CHECK_EQ(o.per_mib, 16);
}
static void t_size_workers_clamped(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.workers_asked = 32; in.ncpu_allowed = 4;
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, 4); CHECK(warn_has(&o, "4 workers"));
    in = owner_pc(); in.workers_asked = 0; in.ncpu_allowed = 8; in.leave_one = 1;
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, 7);
    in.workers_asked = 8;                                   /* asked for all 8 but one is left to the desktop */
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, 7); CHECK(o.warn_n >= 1);
    in = owner_pc(); in.workers_asked = 0; in.ncpu_allowed = 1; in.leave_one = 1;
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, 1);                                 /* never none */
}
static void t_size_workers_256(void)
{
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_size_in in = owner_pc(); mtest_size_out o;
    in.workers_asked = 0; in.ncpu_allowed = 300; in.avail_mib = 200000; in.total_mib = 262144;
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, MTEST_MAX_WORKERS); CHECK(warn_has(&o, "using 256 workers, the most SRS runs"));
    in.workers_asked = 300;
    mtest_size(&in, &o);
    CHECK_EQ(o.workers, 256); CHECK(warn_has(&o, "using 256 workers"));
}
static void t_size_test_mode_no_half_warning(void)
{
    mtest_size_in in = owner_pc(); mtest_size_out o;
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_MEMTEST_MB", "32", 1);
    in.workers_asked = 4; in.ncpu_allowed = 4;
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 0); CHECK_EQ(o.total_mib, 32); CHECK_EQ(o.per_mib, 8); CHECK_EQ(o.workers, 4);
    CHECK(!warn_has(&o, "Only"));                           /* 32 MiB is far below 50 % of 32 GB: skipped in test mode */
    setenv("SRS_TEST_MEMTEST_MB", "3", 1);                  /* 1 MiB granularity: 3 over 4 workers = 0 each: out of range */
    mtest_size(&in, &o);
    CHECK_EQ(o.refuse, 1);
    unsetenv("SRS_TESTING");                                /* without SRS_TESTING the hook is ignored */
    mtest_size(&in, &o);
    CHECK(o.total_mib > 1000);
    unsetenv("SRS_TEST_MEMTEST_MB");
    setenv("SRS_TESTING", "1", 1);
}

/* ------------------------------------------------------------------ the safety net */

static void t_guard_sequence(void)
{
    mtest_guard_st g; memset(&g, 0, sizeof g);
    g.start_mib = g.now_mib = 16 * 1072;
    CHECK_EQ(mtest_guard(&g, 4000, 0.0, 1072), MTG_OK);
    CHECK_EQ(mtest_guard(&g, 511, 0.0, 1072), MTG_SHRINK);          /* < 512 triggers (512 itself does not) */
    CHECK_EQ(g.now_mib, 15 * 1072);
    CHECK_EQ(mtest_guard(&g, 900, 0.0, 1072), MTG_SHRINK);          /* shrinking continues up to 1536 */
    CHECK_EQ(mtest_guard(&g, 1536, 0.0, 1072), MTG_SHRINK);
    CHECK_EQ(g.now_mib, 13 * 1072);
    CHECK_EQ(mtest_guard(&g, 1537, 0.0, 1072), MTG_OK);             /* above 1536: done */
    CHECK_EQ(g.shrinking, 0); CHECK_EQ(g.now_mib, 13 * 1072);
    CHECK_EQ(mtest_guard(&g, 1000, 0.0, 1072), MTG_OK);             /* between the two limits, not shrinking: no trigger */
    memset(&g, 0, sizeof g); g.start_mib = g.now_mib = 16 * 1072;
    CHECK_EQ(mtest_guard(&g, 400, 0.0, 1072), MTG_SHRINK);          /* the brief's sequence */
    CHECK_EQ(mtest_guard(&g, 900, 0.0, 1072), MTG_SHRINK);
    CHECK_EQ(mtest_guard(&g, 1600, 0.0, 1072), MTG_OK);
    CHECK_EQ(mtest_guard(&g, 4000, 12.5, 1072), MTG_SHRINK);        /* PSI full avg10 above 10 */
    CHECK_EQ(mtest_guard(&g, 4000, 10.0, 1072), MTG_OK);            /* PSI exactly 10.0 is not above, and avail is high */
}
static void t_guard_psi_and_stop(void)
{
    mtest_guard_st g; memset(&g, 0, sizeof g);
    g.start_mib = g.now_mib = 16 * 1072;
    CHECK_EQ(mtest_guard(&g, -1, 0.0, 1072), MTG_OK);               /* MemAvailable unreadable (-1): not a trigger */
    CHECK_EQ(mtest_guard(&g, -1, 11.0, 1072), MTG_SHRINK);          /* but the pressure still counts */
    CHECK_EQ(mtest_guard(&g, -1, 0.0, 1072), MTG_OK);
    memset(&g, 0, sizeof g); g.start_mib = g.now_mib = 16 * 1072;
    CHECK_EQ(mtest_guard(&g, 4000, 10.0, 1072), MTG_OK);            /* exactly 10.0 is not above */
    CHECK_EQ(mtest_guard(&g, 4000, 12.5, 1072), MTG_SHRINK);
    CHECK_EQ(mtest_guard(&g, 4000, 0.5, 1072), MTG_OK);             /* calm again and avail > 1536 */
    memset(&g, 0, sizeof g); g.start_mib = g.now_mib = 16 * 1072;
    int n = 0;
    while (mtest_guard(&g, 300, 0.0, 1072) == MTG_SHRINK && n < 40) n++;
    CHECK_EQ(n, 12);                                               /* 16 -> 4 workers = exactly 25 %, then STOP */
    CHECK_EQ(g.now_mib, 4 * 1072);
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_STOP);
    CHECK_EQ(g.now_mib, 4 * 1072);
    memset(&g, 0, sizeof g); g.start_mib = g.now_mib = 1072;        /* one worker: nothing to give back */
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_STOP);
}

/* ------------------------------------------------------------------ machine-check classes and hwpoison lines */

static mce_event first_event(const char *txt)
{
    mce_event ev[8]; memset(ev, 0, sizeof ev);
    int n = mce_parse_text(txt, ev, 8);
    CHECK(n >= 1);
    return ev[0];
}
static void t_mce_class(void)
{
    char *u = fixture("memtest-umc.txt"), *l = fixture("memtest-l3.txt"), *c = fixture("memtest-core.txt");
    mce_event e = first_event(u);
    CHECK_EQ(e.cpu, 5); CHECK_EQ(mce_class(&e), MCE_C_MEM);
    e = first_event(l);  CHECK_EQ(e.cpu, 6); CHECK_EQ(mce_class(&e), MCE_C_FABRIC);
    e = first_event(c);  CHECK_EQ(e.cpu, 2); CHECK_EQ(e.shared, 0); CHECK_EQ(mce_class(&e), MCE_C_CORE);
    e = first_event("mce: [Hardware Error]: Machine check events logged\n");   /* a header only: no CPU, no unit */
    CHECK_EQ(e.cpu, -1); CHECK_EQ(mce_class(&e), MCE_C_UNTIED);
    mce_event x; memset(&x, 0, sizeof x);                          /* hand-made edges */
    x.cpu = 3; x.shared = 1; strcpy(x.what, "Coherent Station");   CHECK_EQ(mce_class(&x), MCE_C_FABRIC);
    x.what[0] = 0;                                                  CHECK_EQ(mce_class(&x), MCE_C_UNTIED);
    x.cpu = -1; strcpy(x.what, "L3 Cache");                         CHECK_EQ(mce_class(&x), MCE_C_UNTIED);
    x.shared = 0;                                                   CHECK_EQ(mce_class(&x), MCE_C_CORE);
    CHECK_EQ(mce_class(NULL), MCE_C_UNTIED);
    free(u); free(l); free(c);
}

/* read a whole file through mce_open + mce_poll + mce_flush; the hwpoison lines of that poll go to pfn / t */
static int run_watch(const char *file, mce_event *ev, int maxev, unsigned long long *pfn, long long *t, int maxm, int *nfail_lost)
{
    char why[200];
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", file, 1);
    mce_watch *w = mce_open(why, sizeof why);
    if (!w) { printf("mce_open: %s\n", why); fails++; return -1; }
    int n = mce_poll(w, ev, maxev);
    int nm = pfn ? mce_memfail(w, pfn, t, maxm) : 0;
    n += mce_flush(w, ev + n, maxev - n);
    if (nfail_lost) *nfail_lost = mce_memfail_lost(w);
    mce_close(w);
    unsetenv("SRS_TEST_CYCLER_KMSG");
    return pfn ? nm : n;
}
static void t_memfail_lines(void)
{
    char p[500]; unsigned long long pfn[8]; long long t[8]; mce_event ev[8]; int lost = -1;
    snprintf(p, sizeof p, "%s/memtest-memfail.txt", fxdir);
    int n = run_watch(p, ev, 8, pfn, t, 8, &lost);
    CHECK_EQ(n, 3); CHECK_EQ(lost, 0);
    for (int i = 0; i < 3; i++) CHECK(pfn[i] == 0x2c4d1ULL);
    CHECK_EQ(t[0], 7300100000LL); CHECK_EQ(t[1], 7300250000LL); CHECK_EQ(t[2], 7300375000LL);
    {   /* t_us may be NULL; max limits what is returned */
        char why[200];
        setenv("SRS_TEST_CYCLER_KMSG", p, 1);
        mce_watch *w = mce_open(why, sizeof why);
        mce_poll(w, ev, 8);
        CHECK_EQ(mce_memfail(w, pfn, NULL, 2), 2);
        CHECK_EQ(mce_memfail(w, pfn, t, 8), 3);               /* asking again gives the same lines until the next poll */
        mce_poll(w, ev, 8);
        CHECK_EQ(mce_memfail(w, pfn, t, 8), 0);               /* the next poll read nothing new */
        mce_close(w);
        unsetenv("SRS_TEST_CYCLER_KMSG");
    }
    static const char *const mcef[] = { "memtest-umc.txt", "memtest-l3.txt", "memtest-core.txt" };
    for (size_t i = 0; i < sizeof mcef / sizeof *mcef; i++) {      /* the machine-check fixtures hold none */
        snprintf(p, sizeof p, "%s/%s", fxdir, mcef[i]);
        CHECK_EQ(run_watch(p, ev, 8, pfn, t, 8, NULL), 0);
    }
}
static void t_memfail_overflow(void)
{
    char p[600]; fresh_root();
    FILE *f; snprintf(p, sizeof p, "%s/many.txt", root);
    f = fopen(p, "w");
    for (int i = 0; i < 40; i++) fprintf(f, "3,%d,%d,-;Memory failure: 0x%x: recovery action for clean LRU page: Recovered\n", 5000 + i, 1000 + i, 0x100 + i);
    fclose(f);
    unsigned long long pfn[64]; long long t[64]; mce_event ev[8]; int lost = 0;
    int n = run_watch(p, ev, 8, pfn, t, 64, &lost);
    CHECK_EQ(n, 32); CHECK_EQ(lost, 8); CHECK(pfn[0] == 0x100 && pfn[31] == 0x11f);
}
static void t_memfail_poll_identical(void)
{
    char a[600], b[600]; fresh_root();
    char *u = fixture("memtest-umc.txt"), *m = fixture("memtest-memfail.txt");
    char *lines[64]; int nl = 0;
    for (char *s = strtok(u, "\n"); s && nl < 64; s = strtok(NULL, "\n")) lines[nl++] = s;
    snprintf(a, sizeof a, "%s/plain.txt", root); snprintf(b, sizeof b, "%s/mixed.txt", root);
    FILE *fa = fopen(a, "w"), *fb = fopen(b, "w");
    char *mm[8]; int nm = 0;
    for (char *s = strtok(m, "\n"); s && nm < 8; s = strtok(NULL, "\n")) if (s[0] != '#') mm[nm++] = s;
    for (int i = 0; i < nl; i++) {
        if (lines[i][0] == '#') continue;
        fprintf(fa, "%s\n", lines[i]); fprintf(fb, "%s\n", lines[i]);
        if (i == 4 || i == 8) for (int k = 0; k < nm; k++) fprintf(fb, "%s\n", mm[k]);   /* inside and between the blocks */
    }
    fclose(fa); fclose(fb);
    mce_event e1[16], e2[16]; memset(e1, 0, sizeof e1); memset(e2, 0, sizeof e2);
    int n1 = run_watch(a, e1, 16, NULL, NULL, 0, NULL), n2 = run_watch(b, e2, 16, NULL, NULL, 0, NULL);
    CHECK_EQ(n1, 2); CHECK_EQ(n2, 2);
    CHECK(n1 == n2 && memcmp(e1, e2, (size_t)n1 * sizeof e1[0]) == 0);   /* byte-identical */
    free(u); free(m);
}

/* ------------------------------------------------------------------ EDAC and the readers */

static void t_edac_tree(void)
{
    fresh_root();
    mtest_edac e; memset(&e, 0, sizeof e);
    CHECK_EQ(mtest_edac_read(&e, 1), 0); CHECK_EQ(e.present, 0); CHECK_EQ(e.n, 0);     /* no mc* at all */
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_label", "DIMM_B1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ce_count", "2\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ue_count", "0\n");
    CHECK_EQ(mtest_edac_read(&e, 1), 0);
    CHECK_EQ(e.present, 1); CHECK_EQ(e.n, 2); CHECK(!strcmp(e.label[0], "DIMM_A1") && !strcmp(e.label[1], "DIMM_B1"));
    CHECK_EQ(e.ce0[1], 2);
    CHECK_EQ(mtest_edac_read(&e, 0), 0);                                                 /* nothing changed */
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "3\n");
    CHECK_EQ(mtest_edac_read(&e, 0), 1);                                                 /* a rise */
    CHECK_EQ(e.ce0[0], 0); CHECK_EQ(e.ce[0], 3); CHECK(!strcmp(e.label[0], "DIMM_A1")); CHECK_EQ(e.ce[1], 2);
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ue_count", "1\n");
    CHECK_EQ(mtest_edac_read(&e, 0), 1); CHECK_EQ(e.ue[1], 1);
    CHECK_EQ(mtest_edac_read(&e, 1), 0); CHECK_EQ(e.ce0[0], 3);                          /* a new baseline */
}

static void t_sys_readers(void)
{
    fresh_root();
    wr("sys/devices/system/cpu/cpu0/cache/index0/size", "32K\n");
    wr("sys/devices/system/cpu/cpu0/cache/index2/size", "1024K\n");
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "96M\n");
    wr("sys/class/hwmon/hwmon3/name", "spd5118\n");
    wr("sys/class/hwmon/hwmon3/temp1_input", "41000\n");
    wr("sys/class/hwmon/hwmon4/name", "spd5118\n");
    wr("sys/class/hwmon/hwmon4/temp1_input", "43000\n");
    wr("sys/class/hwmon/hwmon5/name", "k10temp\n");
    wr("sys/class/hwmon/hwmon5/temp1_input", "91000\n");
    wr("sys/class/power_supply/AC/type", "Mains\n");
    wr("sys/class/power_supply/BAT0/type", "Battery\n");
    wr("sys/class/power_supply/BAT0/status", "Discharging\n");
    int fb = -1;
    CHECK(mtest_llc_bytes() == (96ULL << 20)); CHECK(mtest_llc_read(&fb) == (96ULL << 20)); CHECK_EQ(fb, 0);
    CHECK_EQ(mtest_dimm_temp_c(), 43); CHECK_EQ(mtest_on_battery(), 1);
    wr("sys/class/power_supply/BAT0/status", "Charging\n");
    CHECK_EQ(mtest_on_battery(), 0);
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "32768K\n");
    CHECK(mtest_llc_bytes() == (32ULL << 20));
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "1G\n");
    CHECK(mtest_llc_bytes() == (1ULL << 30));
}
static void t_llc_never_zero(void)
{
    fresh_root();
    int fb = 0; unsigned long long v = mtest_llc_read(&fb);                   /* no cache directory at all */
    CHECK(v != 0); CHECK(v == MTEST_LLC_FALLBACK); CHECK_EQ(fb, 1); CHECK(mtest_llc_bytes() != 0);
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "0K\n");              /* read, but 0 */
    v = mtest_llc_read(&fb); CHECK(v == MTEST_LLC_FALLBACK); CHECK_EQ(fb, 1);
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "junk\n");
    v = mtest_llc_read(&fb); CHECK(v == MTEST_LLC_FALLBACK); CHECK_EQ(fb, 1);
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "99999999999999999999999K\n");   /* overflows */
    v = mtest_llc_read(&fb); CHECK(v != 0); CHECK_EQ(fb, 1);
    CHECK(mtest_llc_read(NULL) != 0);                                           /* the flag is optional */
}
static void t_readers_ignore_root_outside_test_mode(void)
{
    fresh_root();
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "7M\n");
    wr("sys/class/hwmon/hwmon3/name", "spd5118\n");
    wr("sys/class/hwmon/hwmon3/temp1_input", "41000\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "MADE_UP_9\n");
    wr("proc/meminfo", "MemTotal: 2048 kB\nMemAvailable: 1024 kB\n");
    CHECK(mtest_llc_bytes() == (7ULL << 20)); CHECK_EQ(mtest_memtotal_mib(), 2);
    unsetenv("SRS_TESTING");                                                    /* the made-up root is now ignored */
    CHECK(mtest_llc_bytes() != (7ULL << 20));
    CHECK(mtest_dimm_temp_c() != 41);
    CHECK(mtest_memtotal_mib() != 2);
    mtest_edac e; memset(&e, 0, sizeof e);
    mtest_edac_read(&e, 1);
    CHECK(e.n == 0 || strcmp(e.label[0], "MADE_UP_9") != 0);
    setenv("SRS_TESTING", "0", 1);
    CHECK(mtest_llc_bytes() != (7ULL << 20));
    setenv("SRS_TESTING", "1", 1);
}
static void t_no_sensors(void)
{
    fresh_root();
    CHECK_EQ(mtest_dimm_temp_c(), -1); CHECK_EQ(mtest_on_battery(), 0);
    wr("sys/class/hwmon/hwmon0/name", "spd5118\n");                            /* a name but no reading */
    CHECK_EQ(mtest_dimm_temp_c(), -1);
}
static void t_meminfo_hooks(void)
{
    fresh_root();
    wr("proc/meminfo", "MemTotal:       32768000 kB\nMemFree:         1000000 kB\nMemAvailable:   20480000 kB\n");
    CHECK_EQ(mtest_memtotal_mib(), 32768000 / 1024); CHECK_EQ(mtest_memavail_mib(), 20480000 / 1024);
    char p[700]; snprintf(p, sizeof p, "%s/avail.txt", root);
    wr("avail.txt", "1048576\n");
    setenv("SRS_TEST_MEMTEST_MEMAVAIL", p, 1);
    CHECK_EQ(mtest_memavail_mib(), 1024);
    wr("avail.txt", "524288\n");                                                 /* re-read at every sample */
    CHECK_EQ(mtest_memavail_mib(), 512);
    unsetenv("SRS_TESTING");
    CHECK(mtest_memavail_mib() != 512);                                         /* hooks need SRS_TESTING=1 */
    setenv("SRS_TESTING", "1", 1);
    unsetenv("SRS_TEST_MEMTEST_MEMAVAIL");
    double v = -1;
    CHECK_EQ(mtest_psi_full10(&v), -1);                                         /* no pressure file in the made-up root */
    wr("proc/pressure/memory", "some avg10=1.50 avg60=0.80 avg300=0.20 total=12345\nfull avg10=12.50 avg60=3.00 avg300=1.00 total=999\n");
    CHECK_EQ(mtest_psi_full10(&v), 0); CHECK(v > 12.49 && v < 12.51);
    snprintf(p, sizeof p, "%s/psi.txt", root);
    wr("psi.txt", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.25 avg60=0.00 avg300=0.00 total=0\n");
    setenv("SRS_TEST_MEMTEST_PSI", p, 1);
    CHECK_EQ(mtest_psi_full10(&v), 0); CHECK(v > 0.24 && v < 0.26);
    unsetenv("SRS_TEST_MEMTEST_PSI");
}
static void t_heavy_programs(void)
{
    fresh_root();
    struct { int pid; const char *comm; long rss; } p[] = {
        { 100, "qemu-system-x86", 6500000 }, { 101, "firefox", 3000000 }, { 102, "firefox", 2000000 },   /* 5 GB together */
        { 103, "chromium", 1000000 }, { 104, "memtester", 100000 }, { 105, "bash", 90000000 },
        { 106, "wineserver", 800000 }, { 107, "steam", 400000 }, { 108, "stressapptest", 300000 },
        { 109, "kate", 9000000 }, { 110, "qemu-img", 50000 },
    };
    for (size_t i = 0; i < sizeof p / sizeof *p; i++) {
        char rel[100], txt[200];
        snprintf(rel, sizeof rel, "proc/%d/comm", p[i].pid); snprintf(txt, sizeof txt, "%s\n", p[i].comm); wr(rel, txt);
        snprintf(rel, sizeof rel, "proc/%d/status", p[i].pid);
        snprintf(txt, sizeof txt, "Name:\t%s\nVmRSS:\t%ld kB\nVmSwap:\t0 kB\n", p[i].comm, p[i].rss); wr(rel, txt);
    }
    char lines[8][120];
    int n = mtest_heavy_programs(lines, 5);
    CHECK_EQ(n, 5);
    CHECK(!strcmp(lines[0], "qemu-system-x86 (6.2 GB)"));
    CHECK(!strcmp(lines[1], "firefox (4.8 GB)"));                                 /* the browser's processes added up */
    CHECK(!strcmp(lines[2], "wineserver (781 MB)"));
    CHECK(strstr(lines[3], "steam") && strstr(lines[4], "stressapptest"));
    int all = mtest_heavy_programs(lines, 8);                                     /* chromium (< 4 GiB) and kate/bash are not loaders */
    CHECK(all == 7);
    for (int i = 0; i < all; i++) CHECK(!strstr(lines[i], "chromium") && !strstr(lines[i], "bash") && !strstr(lines[i], "kate"));
    CHECK(strstr(lines[5], "memtester") != NULL && strstr(lines[6], "qemu-img (48 MB)") != NULL);   /* loaders at any size */
}
static void t_cpus_allowed_and_lines(void)
{
    fresh_root();
    for (int c = 0; c < 4; c++) {
        char rel[120], v[8];
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpu%d/topology/core_id", c); snprintf(v, sizeof v, "%d\n", c / 2); wr(rel, v);
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", c); wr(rel, "0\n");
    }
    cpu_set_t set; CPU_ZERO(&set);
    int have4 = sched_getaffinity(0, sizeof set, &set) == 0 && CPU_ISSET(0, &set) && CPU_ISSET(1, &set) && CPU_ISSET(2, &set) && CPU_ISSET(3, &set);
    int cpus[16];
    int n = mtest_cpus_allowed(cpus, 16);
    if (have4) {
        CHECK_EQ(n, 4); CHECK(cpus[0] == 0 && cpus[1] == 2 && cpus[2] == 1 && cpus[3] == 3);   /* one per core first, then siblings */
        CHECK_EQ(mtest_cpus_allowed(cpus, 3), 3);
    } else printf("skip (cpus 0-3 not all allowed here)\n");
    wr("proc/cpuinfo", "processor\t: 0\nvendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: AMD Made-Up 16-Core Processor\nstepping\t: 2\n\nprocessor\t: 1\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: AMD Made-Up 16-Core Processor\nstepping\t: 2\n");
    char b[200];
    mtest_cpu_line(b, sizeof b);
    CHECK(!strcmp(b, "AMD Made-Up 16-Core Processor (family 25, model 97, stepping 2)"));
    /* the timings line: srs-root's umc.txt in the cache dir under HOME */
    char home[700]; snprintf(home, sizeof home, "%s/home", root);
    wr("home/.cache/srs/root/umc.txt",
       "ch0 0x50000 00000000\nch0 0x50008 00000001\nch0 0x50200 00050bb8\nch0 0x50204 2626601e\nch0 0x50208 00260092\n"
       "ch0 0x50260 01e00230\nch0 0x50DF0 0001fd08\n");
    if (geteuid() == 0) { printf("skip (root: so_root_file may collect root data)\n"); return; }
    char *oh = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    setenv("HOME", home, 1);
    mtest_timings_line(b, sizeof b);
    CHECK(!strcmp(b, "CL30 tRCD38 tRP38 tRAS96 tRFC 560 (DDR5-6000)"));
    setenv("HOME", root, 1);                                                      /* no cache there */
    mtest_timings_line(b, sizeof b);
    CHECK(b[0] == 0);
    if (oh) { setenv("HOME", oh, 1); free(oh); } else unsetenv("HOME");
}
static void t_child_mem(void)
{
    fresh_root();
    long sw = -1, lck = -1; int hp = -1;
    CHECK_EQ(mtest_child_mem(4242, &sw, &lck, &hp), -1);
    wr("proc/4242/status", "Name:\tsrs\nVmLck:\t  4096 kB\nVmRSS:\t 5000 kB\nVmSwap:\t   128 kB\n");
    wr("proc/4242/smaps_rollup", "00400000-ffffffffff601000 ---p 00000000 00:00 0   [rollup]\nRss:                8000 kB\nPss:                8000 kB\nAnonHugePages:      6000 kB\n");
    CHECK_EQ(mtest_child_mem(4242, &sw, &lck, &hp), 0);
    CHECK_EQ(sw, 128); CHECK_EQ(lck, 4096); CHECK_EQ(hp, 75);
    wr("proc/4242/smaps_rollup", "Rss:                   0 kB\nAnonHugePages:      0 kB\n");
    CHECK_EQ(mtest_child_mem(4242, &sw, &lck, &hp), 0); CHECK_EQ(hp, 0);          /* no divide by zero */
    CHECK_EQ(mtest_child_mem(4242, NULL, NULL, NULL), 0);
}
static void t_ref_bw(void)
{
    fresh_root();
    char home[700], other[700]; snprintf(home, sizeof home, "%s/xdg", root);
    snprintf(other, sizeof other, "%s/elsewhere", root);
    char *oh = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    setenv("HOME", home, 1);                 /* bench.c writes $HOME/.cache/srs/bench-history.tsv */
    setenv("XDG_CACHE_HOME", other, 1);      /* a different directory that must not matter */
    double bw = 0;
    CHECK_EQ(mtest_ref_bw(&bw), -1);                                              /* no file */
    wr("xdg/.cache/srs/bench-history.tsv",
       "time\ttest\tsettings\tresult\tbuild\n"
       "2026-12-01 10:00:00\tsrspi\tthreads=16\t3.2 s\tgcc\n"
       "2026-12-02 10:00:00\tcachemem\tthreads=16 seconds=1.0 code=avx2\tmem 70069 93395 67442 72.5ns | L1 1 2 3 4.0ns | L2 1 2 3 4.0ns | L3 1 2 3 4.0ns\tgcc 15.2\n"
       "2026-12-03 10:00:00\tcachemem\tthreads=16 seconds=1.0 code=avx2\tmem 0 0 0 0.0ns | L1 0 0 0 0.0ns | L2 0 0 0 0.0ns | L3 0 0 0 0.0ns STOPPED\tgcc 15.2\n"
       "2026-12-04 10:00:00\tsrspi\tthreads=16\t3.1 s\tgcc\n");
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 67442e6);
    wr("xdg/.cache/srs/bench-history.tsv",
       "time\ttest\tsettings\tresult\tbuild\n"
       "2026-12-02 10:00:00\tcachemem\tx\tmem 70069 93395 67442 72.5ns | L1 1 2 3 4.0ns STOPPED\tgcc\n"
       "2026-12-03 10:00:00\tcachemem\tx\tmem 71000 94000 68000 70.0ns | L1 1 2 3 4.0ns\tgcc\n"
       "2026-12-04 10:00:00\tcachemem\tx\tL1 1 2 3 4.0ns\tgcc\n");
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 68000e6);                         /* the newest usable row, not the newest row */
    wr("xdg/.cache/srs/bench-history.tsv", "time\ttest\tsettings\tresult\tbuild\n2026-12-01 10:00:00\tsrspi\tx\t3.2 s\tgcc\n");
    CHECK_EQ(mtest_ref_bw(&bw), -1);                                              /* no cachemem row */
    unsetenv("XDG_CACHE_HOME");
    if (oh) { setenv("HOME", oh, 1); free(oh); } else unsetenv("HOME");
}

int main(int argc, char **argv)
{
    alarm(120);
    if (argc > 1) fxdir = argv[1];
    static const struct { const char *name; void (*fn)(void); } t[] = {
        { "t_size_owner_pc", t_size_owner_pc }, { "t_size_window", t_size_window },
        { "t_size_profile_headroom", t_size_profile_headroom }, { "t_size_more_than_auto", t_size_more_than_auto },
        { "t_size_too_small", t_size_too_small }, { "t_size_workers_clamped", t_size_workers_clamped },
        { "t_size_workers_256", t_size_workers_256}, { "t_size_test_mode_no_half_warning", t_size_test_mode_no_half_warning },
        { "t_guard_sequence", t_guard_sequence }, { "t_guard_psi_and_stop", t_guard_psi_and_stop },
        { "t_mce_class", t_mce_class }, { "t_memfail_lines", t_memfail_lines }, { "t_memfail_overflow", t_memfail_overflow },
        { "t_memfail_poll_identical", t_memfail_poll_identical },
        { "t_edac_tree", t_edac_tree }, { "t_sys_readers", t_sys_readers }, { "t_llc_never_zero", t_llc_never_zero },
        { "t_readers_ignore_root_outside_test_mode", t_readers_ignore_root_outside_test_mode }, { "t_no_sensors", t_no_sensors }, { "t_meminfo_hooks", t_meminfo_hooks }, { "t_heavy_programs", t_heavy_programs },
        { "t_cpus_allowed_and_lines", t_cpus_allowed_and_lines }, { "t_child_mem", t_child_mem }, { "t_ref_bw", t_ref_bw },
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        int f0 = fails; t[i].fn();
        printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", t[i].name); fflush(stdout);
    }
    if (root[0]) rmtree(root);
    printf("memtest-unit: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
