/* tests/memtest_unit.c - Memory Test (SRS 4.0, chain B Task 5): sizing, the safety-net decision, machine-check unit classes,
 * hwpoison lines, EDAC and the read-only system readers. Everything reads a made-up root (SRS_TEST_SYSFS_ROOT) or the
 * SRS_TEST_MEMTEST_* hooks; nothing touches the real /sys or /proc.
 * Task 6: the engine child and its pipe protocol. This binary is also the engine (main runs mtk_engine_main for
 * --memtest-engine, the way SRS's own binary will); the t_eng_* tests start it through mtk_spawn over real pipes, always
 * in test mode on a made-up size (SRS_TESTING=1, SRS_TEST_MEMTEST_MB=64, at most 4 workers x 16 MiB), with HOME and
 * XDG_CACHE_HOME in a temporary folder (the engine log lands there), and reap every child they start (by its PID).
 * usage: memtest-unit <tests/kmsg_fixtures>   (MEMTEST_UNIT_ONLY="t_a t_b" runs only those tests)
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "bench_cachemem.h"
#include "mce_watch.h"
#include "memtest_engine.h"
#include "memtest_fault.h"
#include "memtest_sys.h"
#include "sec.h"
#include "srs.h"
#include "tests/memtest_oracle.h"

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
    int cpus[16];                                       /* a made-up topology is not filtered by the real affinity */
    int n = mtest_cpus_allowed(cpus, 16);
    CHECK_EQ(n, 4); CHECK(cpus[0] == 0 && cpus[1] == 2 && cpus[2] == 1 && cpus[3] == 3);   /* one per core first, then siblings */
    CHECK_EQ(mtest_cpus_allowed(cpus, 3), 3);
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

/* ------------------------------------------------------------------ Task 6 carried items: guard, CPUs, hwpoison drain */

static void t_guard_unreadable(void)
{
    mtest_guard_st g;
    mtest_guard_init(&g, 4 * 1072);
    CHECK_EQ(g.start_mib, 4 * 1072); CHECK_EQ(g.now_mib, 4 * 1072); CHECK_EQ(g.shrinking, 0);
    for (int i = 1; i < MTEST_GUARD_UNREADABLE_MAX; i++) {
        CHECK_EQ(mtest_guard(&g, -1, 0.0, 1072), MTG_OK);                  /* recorded, not "fine" for ever */
        CHECK_EQ(g.unreadable, i);
    }
    CHECK_EQ(g.unreadable_seen, MTEST_GUARD_UNREADABLE_MAX - 1);
    CHECK_EQ(mtest_guard(&g, 4000, 0.0, 1072), MTG_OK);                    /* readable again: the run of misses resets */
    CHECK_EQ(g.unreadable, 0); CHECK_EQ(g.unreadable_seen, MTEST_GUARD_UNREADABLE_MAX - 1);
    int r = MTG_OK, n = 0;
    while ((r = mtest_guard(&g, -1, 0.0, 1072)) == MTG_OK && n < 20) n++;
    CHECK_EQ(r, MTG_STOP); CHECK_EQ(n, MTEST_GUARD_UNREADABLE_MAX - 1);     /* the 5th miss in a row stops the run */
    CHECK(strstr(g.why, "free memory could not be read") != NULL);
    CHECK_EQ(g.now_mib, 4 * 1072);                                         /* nothing given back on the way */
    mtest_guard_init(&g, 4 * 1072);
    CHECK_EQ(mtest_guard(&g, -1, 11.0, 1072), MTG_SHRINK);                 /* pressure still counts while unreadable */
    CHECK_EQ(g.unreadable, 1);
    mtest_guard_init(&g, 4 * 1072);
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_SHRINK);
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_SHRINK);
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_SHRINK);
    CHECK_EQ(mtest_guard(&g, 300, 0.0, 1072), MTG_STOP);                   /* below 25 %: the why says so */
    CHECK(strstr(g.why, "25 %") != NULL);
    mtest_guard_st z; memset(&z, 0, sizeof z);                             /* never initialised: a trigger stops */
    CHECK_EQ(mtest_guard(&z, 300, 0.0, 1072), MTG_STOP);
}

static void t_cpus_allowed_fallback(void)
{
    fresh_root();                                                          /* a made-up root with no topology */
    setenv("SRS_TEST_MEMTEST_NOAFFINITY", "1", 1);                         /* and the affinity read fails */
    int cpus[2048];
    int n = mtest_cpus_allowed(cpus, 2048);
    long on = sysconf(_SC_NPROCESSORS_ONLN);
    CHECK(on > 0); CHECK_EQ(n, on);                                        /* never CPUs 0..1023 */
    for (int i = 0; i < n && i < 2048; i++) CHECK_EQ(cpus[i], i);
    for (int c = 0; c < 4; c++) {                                          /* a made-up topology: 2 cores x 2 threads */
        char rel[120], v[8];
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpu%d/topology/core_id", c); snprintf(v, sizeof v, "%d\n", c / 2); wr(rel, v);
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", c); wr(rel, "0\n");
    }
    unsetenv("SRS_TEST_MEMTEST_NOAFFINITY");
    cpu_set_t old, one; CPU_ZERO(&one); CPU_SET(0, &one);
    int saved = sched_getaffinity(0, sizeof old, &old) == 0;
    if (saved) sched_setaffinity(0, sizeof one, &one);                     /* the real affinity is not mixed in */
    n = mtest_cpus_allowed(cpus, 16);
    if (saved) sched_setaffinity(0, sizeof old, &old);
    CHECK_EQ(n, 4); CHECK(cpus[0] == 0 && cpus[1] == 2 && cpus[2] == 1 && cpus[3] == 3);
}

static void t_memfail_drain(void)
{
    char p[500]; snprintf(p, sizeof p, "%s/memtest-memfail.txt", fxdir);
    char why[200];
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", p, 1);
    mce_watch *w = mce_open(why, sizeof why);
    CHECK(w != NULL);
    if (!w) return;
    mce_event ev[8];
    mce_poll(w, ev, 8);                                                    /* three lines, never read ... */
    mce_poll(w, ev, 8);
    CHECK_EQ(mce_memfail_lost(w), 3);                                      /* ... are counted as lost, not dropped */
    mce_close(w);
    w = mce_open(why, sizeof why);
    mtest_mce_sample s;
    CHECK_EQ(mtest_mce_poll(w, &s), 0);                                    /* the poll and the drain in one call */
    CHECK_EQ(s.nmf, 3); CHECK(s.pfn[0] == 0x2c4d1ULL); CHECK_EQ(s.t_us[0], 7300100000LL);
    CHECK_EQ(mtest_mce_poll(w, &s), 0);
    CHECK_EQ(s.nmf, 0); CHECK_EQ(s.mf_lost, 0); CHECK_EQ(s.log_lost, 0);
    mce_close(w);
    CHECK_EQ(mtest_mce_poll(NULL, &s), -1);
    unsetenv("SRS_TEST_CYCLER_KMSG");
}

static void t_mf_burst_short(void)
{
    char why[200];
    mf_faults *f = mf_parse("burst:100", why, sizeof why);
    CHECK(f != NULL);
    if (!f) return;
    uint64_t *a = calloc(4096, 8);
    CHECK_EQ(mf_burst_short(f, why, sizeof why), 0);
    mf_begin_step(f, 0);
    mf_before_verify(f, 0, MT_RANDOM, a, 0, 50);                           /* only 50 words to verify */
    CHECK_EQ(mf_burst_list(f, NULL, NULL, 0), 50);
    CHECK_EQ(mf_burst_short(f, why, sizeof why), 1);
    CHECK(strstr(why, "100") != NULL && strstr(why, "50") != NULL);
    mf_begin_step(f, 0);
    CHECK_EQ(mf_burst_short(f, why, sizeof why), 0);                       /* the flag belongs to one step */
    mf_before_verify(f, 0, MT_RANDOM, a, 0, 4096);
    CHECK_EQ(mf_burst_list(f, NULL, NULL, 0), 100);
    CHECK_EQ(mf_burst_short(f, why, sizeof why), 0);                       /* a full burst clears it */
    CHECK_EQ(mf_param(f, "burst", 0), 100);
    free(a); mf_free(f);
    CHECK((1L << 20) / 8 / 2 >= MF_BURST_MAX);                             /* the 1 MiB test-mode minimum still holds it */
}

/* ------------------------------------------------------------------ the engine child (Task 6) */

static char eng_dir[400];
typedef struct { int pid, cmd, ev; unsigned char acc[MTK_LEN]; size_t accn; int n; size_t words; int dumped; } eng_t;

/* the child's environment, set before each fork: test mode, a made-up size, scratch HOME / XDG_CACHE_HOME, a made-up
   MemAvailable (8 GiB) for the lock floor; every other hook off unless a test sets it */
static void eng_env(void)
{
    const char *t = getenv("TMPDIR");
    if (!eng_dir[0]) {
        snprintf(eng_dir, sizeof eng_dir, "%s/memtest-eng-XXXXXX", t && *t ? t : "/tmp");
        if (!mkdtemp(eng_dir)) { printf("mkdtemp failed\n"); exit(2); }
    }
    char p[600];
    static const char *const off[] = { "SRS_TEST_SYSFS_ROOT", "SRS_TEST_MEMTEST_FAULT", "SRS_TEST_MEMTEST_NOLOCK",
        "SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "SRS_TEST_MEMTEST_PROTO", "SRS_TEST_MEMTEST_NOAFFINITY", "SRS_TEST_CYCLER_KMSG",
        "SRS_TEST_MEMTEST_PSI", "SRS_TEST_MEMTEST_BLOCK_DELAY_MS" };
    for (size_t i = 0; i < sizeof off / sizeof *off; i++) unsetenv(off[i]);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_MEMTEST_MB", "64", 1);
    snprintf(p, sizeof p, "%s/home", eng_dir); mkdir(p, 0700); setenv("HOME", p, 1);
    snprintf(p, sizeof p, "%s/cache", eng_dir); mkdir(p, 0700); setenv("XDG_CACHE_HOME", p, 1);
    snprintf(p, sizeof p, "%s/memavail", eng_dir);
    FILE *f = fopen(p, "w"); if (f) { fputs("8388608\n", f); fclose(f); }
    setenv("SRS_TEST_MEMTEST_MEMAVAIL", p, 1);
}
static void eng_log(eng_t *e)
{
    if (e->dumped) return;
    e->dumped = 1;
    char p[600]; snprintf(p, sizeof p, "%s/cache/srs/memtest-engine.log", eng_dir);
    FILE *f = fopen(p, "r");
    if (!f) { printf("  (no engine log at %s)\n", p); return; }
    static char ring[40][400]; int n = 0;                                  /* the last 40 lines */
    while (fgets(ring[n % 40], sizeof ring[0], f)) n++;
    fclose(f);
    printf("  --- engine log (last lines) ---\n");
    for (int i = n > 40 ? n - 40 : 0; i < n; i++) printf("  | %s", ring[i % 40]);
}
static int eng_start(eng_t *e)
{
    memset(e, 0, sizeof *e); e->pid = -1; e->cmd = e->ev = -1;
    char why[200];
    if (mtk_spawn(&e->pid, &e->cmd, &e->ev, why, sizeof why)) { printf("mtk_spawn: %s\n", why); fails++; return -1; }
    return 0;
}
/* the next event within ms milliseconds, checked: 1 got one, 0 timed out, -1 EOF / a bad record */
static int eng_get(eng_t *e, mtk_msg *m, int ms)
{
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int r = mtk_recv(e->ev, m, e->acc, &e->accn);
        if (r < 0) return -1;
        if (r == 1) {
            char why[200];
            if (mtk_check(m, e->n, e->words, why, sizeof why)) { printf("bad record: %s\n", why); fails++; return -1; }
            return 1;
        }
        struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
        int left = ms - (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) return 0;
        struct pollfd pf = { e->ev, POLLIN, 0 };
        poll(&pf, 1, left);
    }
}
/* skip PROGRESS / HOLD / ERROR records until one of type t (or FAIL / STEP_END / EOF / the time limit) */
static int eng_wait(eng_t *e, int t, mtk_msg *m, int ms)
{
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
        int left = ms - (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) return 0;
        int r = eng_get(e, m, left);
        if (r <= 0) return r;
        if ((int)m->type == t || m->type == MTK_FAIL) return 1;
    }
}
static void eng_cmd(eng_t *e, const mtk_msg *m)
{
    if (mtk_send(e->cmd, m)) { printf("mtk_send failed\n"); fails++; }
}
static int eng_alloc(eng_t *e, int n, long per, const int *cpus, mtk_msg *ready)
{
    mtk_msg m; mtk_init(&m, MTK_ALLOC);
    m.u.alloc.nworkers = n; m.u.alloc.lock = 1; m.u.alloc.huge = 1; m.u.alloc.per_mib = per; m.u.alloc.gran_mib = 1;
    cpu_set_t set; CPU_ZERO(&set);
    int have = sched_getaffinity(0, sizeof set, &set) == 0, c = 0;
    for (int w = 0; w < n; w++) {
        if (cpus) { m.u.alloc.cpu[w] = (uint16_t)cpus[w]; continue; }
        while (have && c < CPU_SETSIZE - 1 && !CPU_ISSET(c, &set)) c++;
        m.u.alloc.cpu[w] = (uint16_t)c++;
    }
    eng_cmd(e, &m);
    e->n = n; e->words = (size_t)per * 131072;
    int r = eng_wait(e, MTK_READY, ready, 8000);
    if (r != 1 || ready->type != MTK_READY) {
        printf("no READY (%d, type %u%s%s)\n", r, r == 1 ? ready->type : 0, r == 1 && ready->type == MTK_FAIL ? ": " : "",
               r == 1 && ready->type == MTK_FAIL ? ready->u.fail.why : "");
        fails++; eng_log(e); return -1;
    }
    return 0;
}
/* QUIT, then reap: the exit status (waitpid form); a child that does not end in 3 s is SIGKILLed (by its PID only) */
static int eng_finish(eng_t *e, int quit)
{
    int st = -1;
    if (e->pid <= 0) return -1;
    if (quit && e->cmd >= 0) { mtk_msg m; mtk_init(&m, MTK_QUIT); mtk_send(e->cmd, &m); }
    if (e->cmd >= 0) close(e->cmd);
    e->cmd = -1;
    for (int i = 0; i < 300; i++) {
        mtk_msg m;
        if (e->ev >= 0) while (mtk_recv(e->ev, &m, e->acc, &e->accn) == 1) {}
        pid_t r = waitpid(e->pid, &st, WNOHANG);
        if (r == e->pid) break;
        if (i == 299) { printf("engine %d did not end: killed\n", e->pid); fails++; kill(e->pid, SIGKILL); waitpid(e->pid, &st, 0); }
        struct timespec ts = { 0, 10000000 }; nanosleep(&ts, NULL);
    }
    if (e->ev >= 0) close(e->ev);
    e->ev = -1; e->pid = -1;
    return st;
}
/* the normal end: QUIT, exit 0 (ASan/LSan in the child report into the log and make the exit non-zero) */
static void eng_quit(eng_t *e)
{
    int st = eng_finish(e, 1);
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
        printf("FAIL engine exit status 0x%x (want exit 0)\n", st); fails++; checks++; eng_log(e);
    } else checks++;
}
static void eng_stepmsg(mtk_msg *m, int test, int step, unsigned long long units, unsigned long long chunk_words, int cross)
{
    mtk_init(m, MTK_STEP);
    mtest_step *s = &m->u.step.st;
    s->num = step + 1; s->test = test; s->enabled = 1; s->time_pct = 100; s->seed = 0x1234ABCDULL; s->rounds = 4;
    s->stride_s = 3; s->cross = cross; s->wait_s = 1;
    m->u.step.step = step; m->u.step.seq = step; m->u.step.cycle = 0; m->u.step.units = units;
    m->u.step.chunk_words = chunk_words; m->u.step.isa = CM_ISA_AUTO; m->u.step.hold_s = 0; m->u.step.main_pct = 100;
}
typedef struct { int nerr, nprog, nhold, nbus, prog_w[MTK_MAX_W], shrunk_before_end; mtk_msg err0, bus, end, shrunk; int got_end; } eng_run;
/* run one step: send it, collect until STEP_END (or FAIL / EOF / ms) */
static int eng_collect(eng_t *e, eng_run *r, int ms)
{
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
        int left = ms - (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) return 0;
        mtk_msg m; int g = eng_get(e, &m, left);
        if (g <= 0) return g;
        switch (m.type) {
        case MTK_ERROR: if (!r->nerr++) r->err0 = m; break;
        case MTK_PROGRESS: r->nprog++; if (m.u.progress.worker >= 0 && m.u.progress.worker < MTK_MAX_W) r->prog_w[m.u.progress.worker]++; break;
        case MTK_HOLD: r->nhold++; break;
        case MTK_SIGBUS: if (!r->nbus++) r->bus = m; break;
        case MTK_SHRUNK: r->shrunk = m; r->shrunk_before_end = 1; break;
        case MTK_STEP_END: r->end = m; r->got_end = 1; return 1;
        case MTK_FAIL: r->end = m; return 1;
        default: break;
        }
    }
}
static int eng_step(eng_t *e, const mtk_msg *step, eng_run *r, int ms)
{
    memset(r, 0, sizeof *r);
    eng_cmd(e, step);
    int g = eng_collect(e, r, ms);
    if (g != 1) { printf("no STEP_END (%d)\n", g); fails++; eng_log(e); }
    return g;
}
static long proc_status_kb(int pid, const char *key)
{
    char p[64], l[200]; snprintf(p, sizeof p, "/proc/%d/status", pid);
    FILE *f = fopen(p, "r"); long v = -1; size_t kl = strlen(key);
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, key, kl) && l[kl] == ':') { v = atol(l + kl + 1); break; }
    fclose(f);
    return v;
}
/* the lock-limit rule: raise the soft limit to the hard one; 1 = mib MiB can be locked fully here */
static int can_lock(long mib)
{
    struct rlimit rl;
    if (getrlimit(RLIMIT_MEMLOCK, &rl)) return 0;
    if (rl.rlim_cur != rl.rlim_max) { rl.rlim_cur = rl.rlim_max; setrlimit(RLIMIT_MEMLOCK, &rl); }
    if (rl.rlim_max == RLIM_INFINITY || rl.rlim_max >= (rlim_t)(mib + 4) << 20) return 1;
    printf("skip (lock limit %lu KB)\n", (unsigned long)(rl.rlim_max >> 10));
    return 0;
}

static void t_mtk_check_bad(void)
{
    char why[200]; mtk_msg m;
    mtk_init(&m, MTK_PROGRESS); m.u.progress.worker = 1; m.u.progress.units_done = 1; m.u.progress.units_total = 2;
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), 0);
    m.magic = 0x12345678; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1); CHECK(strstr(why, "magic") != NULL);
    mtk_init(&m, MTK_PROGRESS); m.ver = 2; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_PROGRESS); m.len = 1000; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, 99); CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1); CHECK(strstr(why, "type") != NULL);
    mtk_init(&m, 6); CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, 0); CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_PROGRESS); m.u.progress.worker = 2;
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1); CHECK(strstr(why, "worker") != NULL);   /* worker >= n */
    m.u.progress.worker = -1; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_PROGRESS); m.u.progress.units_done = 3; m.u.progress.units_total = 2;
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_ERROR); m.u.error.e.worker = 0; m.u.error.e.kind = MTE_READ; m.u.error.e.test = MT_RANDOM;
    m.u.error.e.offset = 999 * 8; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), 0);
    m.u.error.e.offset = 1000 * 8; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);  /* outside the area */
    CHECK(strstr(why, "offset") != NULL);
    m.u.error.e.offset = 12; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);        /* not a word */
    m.u.error.e.offset = 8; m.u.error.e.worker = 5; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    m.u.error.e.worker = 0; m.u.error.e.kind = 7; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_FAIL); memset(m.u.fail.why, 'x', sizeof m.u.fail.why);
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);                                 /* no NUL */
    mtk_init(&m, MTK_ALLOC); m.u.alloc.nworkers = 0; m.u.alloc.per_mib = 16;
    CHECK_EQ(mtk_check(&m, 0, 0, why, sizeof why), -1);
    m.u.alloc.nworkers = MTK_MAX_W + 1; CHECK_EQ(mtk_check(&m, 0, 0, why, sizeof why), -1);
    m.u.alloc.nworkers = 2; m.u.alloc.per_mib = 0; CHECK_EQ(mtk_check(&m, 0, 0, why, sizeof why), -1);
    m.u.alloc.per_mib = 16; m.u.alloc.gran_mib = 1; CHECK_EQ(mtk_check(&m, 0, 0, why, sizeof why), 0);
    mtk_init(&m, MTK_SHRINK); m.u.shrink.keep = 0; CHECK_EQ(mtk_check(&m, 4, 0, why, sizeof why), -1);
    m.u.shrink.keep = 5; CHECK_EQ(mtk_check(&m, 4, 0, why, sizeof why), -1);
    m.u.shrink.keep = 2; CHECK_EQ(mtk_check(&m, 4, 0, why, sizeof why), 0);
    eng_stepmsg(&m, MT_RANDOM, 0, 4, 0, 0); CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), 0);
    m.u.step.st.test = MT_NTESTS; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    eng_stepmsg(&m, MT_RANDOM, 0, 4, 2000, 0); CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);  /* chunk > area */
    mtk_init(&m, MTK_READY); m.u.ready.workers = 2; m.u.ready.huge_pct = 101;
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_SIGBUS); m.u.sigbus.worker = 2; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    m.u.sigbus.worker = -1; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), 0);          /* not in a test area */
    mtk_init(&m, MTK_STEP_END); m.u.end.status = 3; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    /* mtk_recv: a short record at EOF is discarded */
    int pf[2]; CHECK_EQ(pipe(pf), 0);
    mtk_init(&m, MTK_HOLD); m.u.hold.left_s = 7;
    CHECK_EQ(mtk_send(pf[1], &m), 0);
    CHECK(write(pf[1], &m, 100) == 100);
    close(pf[1]);
    unsigned char acc[MTK_LEN]; size_t an = 0; mtk_msg g; int r, got = 0, guard = 0;
    while ((r = mtk_recv(pf[0], &g, acc, &an)) >= 0 && guard++ < 100) if (r == 1) { got++; CHECK_EQ(g.u.hold.left_s, 7); }
    CHECK_EQ(got, 1); CHECK_EQ(r, -1);
    close(pf[0]);
}

static void t_eng_env_refused(void)
{
    eng_t e; mtk_msg m;
    static const struct { const char *testing, *var, *val, *want; } c[] = {
        { NULL, "SRS_TEST_MEMTEST_MB", "32", "test settings found outside test mode - not started" },
        { "0", "SRS_TEST_SYSFS_ROOT", "/tmp", "test settings found outside test mode - not started" },
        { NULL, "SRS_TEST_MEMTEST_FAULT", "oom", "test settings found outside test mode - not started" },
        { "1", "SRS_TEST_MEMTEST_MB", NULL, "tests run only on a made-up size" },
        { "1", "SRS_TEST_MEMTEST_MB", "4096", "tests run only on a made-up size" },
    };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        eng_env();
        unsetenv("SRS_TEST_MEMTEST_MEMAVAIL"); unsetenv("SRS_TEST_MEMTEST_MB");
        if (c[i].testing) setenv("SRS_TESTING", c[i].testing, 1); else unsetenv("SRS_TESTING");
        if (c[i].val) setenv(c[i].var, c[i].val, 1);
        if (eng_start(&e)) continue;
        int r = eng_get(&e, &m, 3000);                                     /* no ALLOC is ever sent */
        CHECK_EQ(r, 1);
        CHECK_EQ(m.type, MTK_FAIL);
        if (r == 1 && m.type == MTK_FAIL && !strstr(m.u.fail.why, c[i].want)) { printf("FAIL why '%s'\n", m.u.fail.why); fails++; }
        int st = eng_finish(&e, 0);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 1);
    }
    eng_env();                                                             /* the ALLOC total must fit the made-up size */
    setenv("SRS_TEST_MEMTEST_MB", "16", 1);
    if (eng_start(&e)) return;
    mtk_init(&m, MTK_ALLOC); m.u.alloc.nworkers = 2; m.u.alloc.per_mib = 16; m.u.alloc.gran_mib = 1; m.u.alloc.lock = 1;
    eng_cmd(&e, &m); e.n = 2;
    CHECK_EQ(eng_get(&e, &m, 3000), 1); CHECK_EQ(m.type, MTK_FAIL);
    CHECK(strstr(m.u.fail.why, "tests run only on a made-up size") != NULL);
    int st = eng_finish(&e, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 1);
    eng_env();
}

static void t_eng_ready(void)
{
    eng_env();
    int full = can_lock(32);
    eng_t e; mtk_msg rd;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.workers, 2); CHECK_EQ(rd.u.ready.per_mib, 16);
    if (full) { CHECK_EQ(rd.u.ready.locked_mib, 32); CHECK_EQ(rd.u.ready.lock_partial, 0); }
    CHECK(rd.u.ready.huge_pct >= 0 && rd.u.ready.huge_pct <= 100);
    CHECK(!strcmp(rd.u.ready.version, SRS_VERSION));
    char p[64], b[32] = ""; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", e.pid);
    FILE *f = fopen(p, "r"); if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    CHECK_EQ(atoi(b), 1000);
    if (full) CHECK(proc_status_kb(e.pid, "VmLck") >= 32 * 1024);
    eng_quit(&e);
}

static void t_eng_llc(void)
{
    eng_env();
    fresh_root();                                                          /* a made-up root without a cache directory */
    eng_t e; mtk_msg rd;
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.llc_fallback, 1); CHECK(rd.u.ready.llc_bytes == MTEST_LLC_FALLBACK);
    eng_quit(&e);
    wr("sys/devices/system/cpu/cpu0/cache/index3/size", "32768K\n");
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.llc_fallback, 0); CHECK(rd.u.ready.llc_bytes == (32ULL << 20));
    eng_quit(&e);
    unsetenv("SRS_TEST_SYSFS_ROOT");
}

static void t_eng_step_clean(void)
{
    eng_env();
    eng_t e; mtk_msg rd, s; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 3, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.end.type, MTK_STEP_END);
        CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.units_done, 3); CHECK_EQ(r.end.u.end.status, MTJ_DONE);
        CHECK_EQ(r.end.u.end.jobs, 2); CHECK_EQ(r.end.u.end.worker_bus, -1); CHECK_EQ(r.nerr, 0);
        CHECK(r.prog_w[0] > 0 && r.prog_w[1] > 0);
    }
    eng_stepmsg(&s, MT_MARCH, 1, 0, 0, 0);                                 /* units 0: the engine computes them */
    s.u.step.st.time_pct = 1;
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.rounded_up, 1); CHECK_EQ(r.end.u.end.units_done, 1);
    }
    eng_quit(&e);
}

static void t_eng_step_fault(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:0", 1);
    eng_t e; mtk_msg rd, s; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 1, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) {
        oracle_params p; memset(&p, 0, sizeof p);
        p.seed = s.u.step.st.seed; p.step = 0; p.seq = 0; p.cycle = 0; p.rep = 0; p.worker = 0; p.lo = 0; p.hi = e.words;
        p.stride_s = 3; p.rounds = 4;
        unsigned long long off[64];
        int want = oracle_stuck_hits(MT_RANDOM, &p, 1000, 46, 0, off, 64);
        CHECK(want > 0);
        CHECK_EQ(r.end.u.end.errors, want); CHECK_EQ(r.nerr, want);
        CHECK(r.err0.u.error.e.offset == 8000); CHECK_EQ(r.err0.u.error.e.worker, 0);
        CHECK((r.err0.u.error.e.read ^ r.err0.u.error.e.expect) == (1ULL << 46));
        CHECK_EQ(r.end.u.end.bit[46], want);
    }
    eng_quit(&e);
}

static void t_eng_limit_256(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:600", 1);
    eng_t e; mtk_msg rd, s; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 1, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.nerr, 256); CHECK_EQ(r.end.u.end.errors, 600); CHECK_EQ(r.end.u.end.burst_short, 0);
    }
    eng_quit(&e);
}

static void t_eng_burst_refused(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:5000", 1);
    eng_t e; mtk_msg rd, s; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 4, 4096, 0);                             /* 4096 words verified per burst */
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.end.type, MTK_FAIL);
        CHECK(strstr(r.end.u.fail.why, "burst") != NULL && strstr(r.end.u.fail.why, "4096") != NULL);
    }
    eng_stepmsg(&s, MT_BLOCK_MOVE, 1, 4, 8192, 0);                         /* a move test verifies half the chunk */
    if (eng_step(&e, &s, &r, 8000) == 1) { CHECK_EQ(r.end.type, MTK_FAIL); CHECK(strstr(r.end.u.fail.why, "4096") != NULL); }
    eng_stepmsg(&s, MT_RANDOM, 2, 1, 0, 1);                                /* the engine goes on: a whole-area chunk */
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.end.type, MTK_STEP_END); CHECK_EQ(r.end.u.end.errors, 5000);
        CHECK(strstr(r.end.u.end.note, "cross-check off") != NULL);        /* asked for, but one worker: said so */
    }
    eng_quit(&e);
}

/* one step = one job: a give-back in the middle of a burst step, then a stopped step sent again (a resume) */
static void t_eng_one_job(void)
{
    for (int cross = 0; cross < 2; cross++) {
        eng_env();
        setenv("SRS_TEST_MEMTEST_FAULT", "burst:600", 1);
        eng_t e; mtk_msg rd, s, k; eng_run r;
        if (eng_start(&e) || eng_alloc(&e, 4, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
        eng_stepmsg(&s, MT_RANDOM, 0, 16 * 24, 131072, cross);            /* 1 MiB chunks, 24 repetitions */
        memset(&r, 0, sizeof r);
        eng_cmd(&e, &s);
        mtk_msg m; int g;
        while ((g = eng_get(&e, &m, 8000)) == 1 && m.type != MTK_PROGRESS && m.type != MTK_STEP_END) {}
        CHECK(g == 1 && m.type == MTK_PROGRESS);
        mtk_init(&k, MTK_SHRINK); k.u.shrink.keep = 2; eng_cmd(&e, &k);
        if (eng_collect(&e, &r, 15000) == 1) {
            CHECK_EQ(r.end.type, MTK_STEP_END);
            CHECK_EQ(r.shrunk_before_end, 1);                              /* the give-back landed mid-step */
            CHECK_EQ(r.shrunk.u.shrunk.workers, 2); CHECK_EQ(r.shrunk.u.shrunk.mib_total, 32);
            CHECK_EQ(r.end.u.end.errors, 600);                             /* the burst fired once, no stale-peer errors */
            CHECK_EQ(r.end.u.end.jobs, 4); CHECK_EQ(r.end.u.end.status, MTJ_DONE);
            CHECK_EQ(r.end.u.end.units_done, 16 * 24);
        } else { printf("cross %d: no STEP_END\n", cross); fails++; eng_log(&e); }
        eng_stepmsg(&s, MT_RANDOM, 1, 16 * 24, 131072, cross);            /* stopped early ... */
        memset(&r, 0, sizeof r);
        eng_cmd(&e, &s);
        mtk_init(&k, MTK_STOP); eng_cmd(&e, &k);
        if (eng_collect(&e, &r, 8000) == 1) CHECK_EQ(r.end.u.end.status, MTJ_STOPPED);
        eng_stepmsg(&s, MT_RANDOM, 1, 16, 131072, cross);                 /* ... and sent again: one whole new job */
        if (eng_step(&e, &s, &r, 8000) == 1) {
            CHECK_EQ(r.end.u.end.errors, 600); CHECK_EQ(r.end.u.end.jobs, 2); CHECK_EQ(r.end.u.end.status, MTJ_DONE);
        }
        eng_quit(&e);
    }
}

static void t_eng_sigbus(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "sigbus:1000", 1);
    eng_t e; mtk_msg rd, s; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 2, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.nbus, 1); CHECK_EQ(r.bus.u.sigbus.worker, 0); CHECK_EQ(r.bus.u.sigbus.code, BUS_MCEERR_AR);
        CHECK(r.bus.u.sigbus.addr != 0 && r.bus.u.sigbus.addr % 8 == 0);
        CHECK_EQ(r.end.u.end.status, MTJ_DONE); CHECK_EQ(r.end.u.end.worker_bus, 0);
        CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.units_done, 2);   /* worker 1 finished */
    }
    eng_stepmsg(&s, MT_RANDOM, 1, 2, 0, 0);                                /* worker 0's area is gone for the run */
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK_EQ(r.end.u.end.jobs, 1); CHECK_EQ(r.prog_w[0], 0); CHECK(r.prog_w[1] > 0); CHECK_EQ(r.end.u.end.worker_bus, -1);
    }
    eng_quit(&e);
}

/* the barrier rule: the hook fires mid-unit (right after worker 0's first write), worker 0 stands in at every barrier,
   the ring is re-paired at the next chunk boundary over the workers left, and nothing read in the dropped area counts */
static void t_eng_sigbus_cross(void)
{
    for (int nw = 2; nw <= 3; nw++) {
        eng_env();
        setenv("SRS_TEST_MEMTEST_FAULT", "sigbus:1000", 1);
        eng_t e; mtk_msg rd, s; eng_run r;
        if (eng_start(&e) || eng_alloc(&e, nw, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
        eng_stepmsg(&s, MT_RANDOM, 0, 6, 131072, 1);                       /* 1 MiB chunks: a stale chunk is short */
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        if (eng_step(&e, &s, &r, 5000) == 1) {
            clock_gettime(CLOCK_MONOTONIC, &t1);
            CHECK(t1.tv_sec - t0.tv_sec < 5);                              /* no barrier deadlock */
            CHECK_EQ(r.end.type, MTK_STEP_END);
            CHECK_EQ(r.nbus, 1); CHECK_EQ(r.bus.u.sigbus.worker, 0);
            CHECK_EQ(r.end.u.end.status, MTJ_DONE); CHECK_EQ(r.end.u.end.units_done, 6);   /* worker 1 (and 2) DONE */
            CHECK_EQ(r.end.u.end.worker_bus, 0);
            CHECK_EQ(r.end.u.end.errors, 0);                               /* stale data in the dropped area not counted */
            CHECK_EQ(r.nerr, 0);
            CHECK(r.end.u.end.not_counted > 0);                            /* the rest of that unit read the stale chunk */
            CHECK(r.end.u.end.not_counted <= 4ULL * 131072);               /* re-paired at the next chunk boundary */
        }
        eng_stepmsg(&s, MT_RANDOM, 1, 6, 131072, 1);                       /* the next cross step: worker 0 stands in */
        if (eng_step(&e, &s, &r, 5000) == 1) {
            CHECK_EQ(r.end.type, MTK_STEP_END); CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.jobs, nw - 1);
            CHECK_EQ(r.end.u.end.status, MTJ_DONE);
            if (nw == 2) CHECK(strstr(r.end.u.end.note, "cross-check off") != NULL);   /* one area left: it checks itself */
            else CHECK(r.end.u.end.note[0] == 0);                          /* workers 1 and 2 check each other */
        }
        eng_quit(&e);
    }
}

static void t_eng_shrink(void)
{
    eng_env();
    int full = can_lock(64);
    eng_t e; mtk_msg rd, s, k; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 4, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    long lck0 = proc_status_kb(e.pid, "VmLck");
    mtk_init(&k, MTK_SHRINK); k.u.shrink.keep = 2; eng_cmd(&e, &k);
    mtk_msg m;
    CHECK_EQ(eng_wait(&e, MTK_SHRUNK, &m, 3000), 1);
    CHECK_EQ(m.type, MTK_SHRUNK); CHECK_EQ(m.u.shrunk.workers, 2); CHECK_EQ(m.u.shrunk.mib_total, 32);
    long lck1 = proc_status_kb(e.pid, "VmLck");
    if (full) { CHECK(lck0 >= 64 * 1024); CHECK(lck0 - lck1 == 32 * 1024); }
    eng_stepmsg(&s, MT_RANDOM, 0, 2, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) {
        CHECK(r.prog_w[0] > 0); CHECK_EQ(r.prog_w[2], 0); CHECK_EQ(r.prog_w[3], 0);   /* R-h: released workers idle */
        CHECK_EQ(r.end.u.end.jobs, 2); CHECK_EQ(r.end.u.end.errors, 0);
    }
    eng_stepmsg(&s, MT_RANDOM, 1, 2, 0, 1);                                /* cross-check over the two left */
    if (eng_step(&e, &s, &r, 8000) == 1) { CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.status, MTJ_DONE); }
    eng_quit(&e);
}

static void t_eng_stop_hold(void)
{
    eng_env();
    eng_t e; mtk_msg rd, s, k; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_FADE, 0, 0, 0, 0); s.u.step.hold_s = 30; s.u.step.st.wait_s = 30;
    memset(&r, 0, sizeof r);
    eng_cmd(&e, &s);
    struct timespec ts = { 1, 0 }; nanosleep(&ts, NULL);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    mtk_init(&k, MTK_STOP); eng_cmd(&e, &k);
    if (eng_collect(&e, &r, 2000) == 1) {
        clock_gettime(CLOCK_MONOTONIC, &t1);
        CHECK_EQ(r.end.type, MTK_STEP_END); CHECK_EQ(r.end.u.end.status, MTJ_STOPPED);
        CHECK((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 < 2000);
        CHECK(r.nhold >= 1);                                               /* HOLD each second */
    } else { printf("no STEP_END within 2 s of STOP\n"); fails++; eng_log(&e); }
    eng_quit(&e);
}

static void t_eng_nolock(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_NOLOCK", "1", 1);
    eng_t e; mtk_msg rd;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.lock_partial, 1); CHECK_EQ(rd.u.ready.locked_mib, 0);
    CHECK(strstr(rd.u.ready.why, "lock") != NULL);
    mtk_msg s; eng_run r;
    eng_stepmsg(&s, MT_OWN_ADDRESS, 0, 1, 0, 0);
    if (eng_step(&e, &s, &r, 8000) == 1) CHECK(r.end.u.end.nonresident_pages == 0);   /* touched: all resident */
    eng_quit(&e);
    eng_env();                                                             /* the lock floor: MemAvailable unreadable */
    char p[600]; snprintf(p, sizeof p, "%s/no-such-file", eng_dir);
    setenv("SRS_TEST_MEMTEST_MEMAVAIL", p, 1);
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.lock_partial, 1); CHECK(strstr(rd.u.ready.why, "free memory could not be read") != NULL);
    eng_quit(&e);
    eng_env();                                                             /* ... and below 512 MiB */
    snprintf(p, sizeof p, "%s/memavail", eng_dir);
    FILE *f = fopen(p, "w"); if (f) { fputs("409600\n", f); fclose(f); }
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.lock_partial, 1); CHECK(strstr(rd.u.ready.why, "512") != NULL);
    eng_quit(&e);
}

static void t_eng_affinity_subset(void)
{
    eng_env();
    cpu_set_t old, two; CPU_ZERO(&two); CPU_SET(0, &two); CPU_SET(1, &two);
    if (sched_getaffinity(0, sizeof old, &old) || !CPU_ISSET(0, &old) || !CPU_ISSET(1, &old) || !CPU_ISSET(2, &old) ||
        !CPU_ISSET(3, &old)) { printf("skip (cpus 0-3 not all allowed here)\n"); return; }
    eng_t e; mtk_msg rd;
    sched_setaffinity(0, sizeof two, &two);                                /* as `taskset -c 0,1`: the child inherits it */
    int sr = eng_start(&e);
    sched_setaffinity(0, sizeof old, &old);
    static const int cpus[4] = { 0, 1, 2, 3 };
    if (sr || eng_alloc(&e, 4, 16, cpus, &rd)) { eng_finish(&e, 0); return; }
    CHECK_EQ(rd.u.ready.pin_failed, 2);
    CHECK(strstr(rd.u.ready.why, "CPUs 2, 3") != NULL);
    if (!strstr(rd.u.ready.why, "CPUs 2, 3")) printf("  why: %s\n", rd.u.ready.why);
    eng_quit(&e);
}

static void t_eng_pdeathsig(void)
{
    eng_env();
    int pf[2];
    if (pipe(pf)) { fails++; return; }
    prctl(PR_SET_CHILD_SUBREAPER, 1);                                      /* the orphaned engine comes back to us */
    pid_t mid = fork();
    if (mid == 0) {                                                        /* the middle process starts the engine */
        close(pf[0]);
        eng_t e; mtk_msg rd;
        int pid = -1;
        if (!eng_start(&e) && !eng_alloc(&e, 1, 16, NULL, &rd)) pid = e.pid;
        if (write(pf[1], &pid, sizeof pid) != sizeof pid) _exit(3);
        for (;;) pause();
    }
    close(pf[1]);
    int epid = -1;
    if (mid < 0 || read(pf[0], &epid, sizeof epid) != sizeof epid) epid = -1;
    close(pf[0]);
    CHECK(epid > 0);
    kill(mid, SIGKILL); waitpid(mid, NULL, 0);
    int gone = 0;
    for (int i = 0; i < 100 && epid > 0; i++) {                            /* within 1 s */
        int st; pid_t r = waitpid(epid, &st, WNOHANG);
        if (r == epid) { gone = 1; CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL); break; }
        struct timespec ts = { 0, 10000000 }; nanosleep(&ts, NULL);
    }
    CHECK_EQ(gone, 1);
    if (!gone && epid > 0) { kill(epid, SIGKILL); waitpid(epid, NULL, 0); }
    prctl(PR_SET_CHILD_SUBREAPER, 0);
}

static void t_eng_hooks(void)
{
    eng_env();                                                             /* oom: SIGKILL right after READY */
    setenv("SRS_TEST_MEMTEST_FAULT", "oom", 1);
    eng_t e; mtk_msg rd, s, k; eng_run r;
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    int st = eng_finish(&e, 0);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL);
    eng_env();                                                             /* hang:random: worker 0 never finishes a chunk */
    setenv("SRS_TEST_MEMTEST_FAULT", "hang:random", 1);
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 1000000, 131072, 0);
    memset(&r, 0, sizeof r);
    eng_cmd(&e, &s);
    CHECK_EQ(eng_collect(&e, &r, 800), 0);                                 /* no STEP_END */
    CHECK_EQ(r.prog_w[0], 0); CHECK(r.prog_w[1] > 0);
    mtk_init(&k, MTK_STOP); eng_cmd(&e, &k);
    if (eng_collect(&e, &r, 2000) == 1) CHECK_EQ(r.end.u.end.status, MTJ_STOPPED);
    eng_quit(&e);
    static const char *const proto[2] = { "garbage", "short" };
    for (int i = 0; i < 2; i++) {                                          /* one bad record, then the end */
        eng_env();
        setenv("SRS_TEST_MEMTEST_PROTO", proto[i], 1);
        if (eng_start(&e)) return;
        mtk_msg m; mtk_init(&m, MTK_ALLOC); m.u.alloc.nworkers = 1; m.u.alloc.per_mib = 16; m.u.alloc.gran_mib = 1;
        eng_cmd(&e, &m);
        int got = 0, rr, guard = 0; char why[200];
        while ((rr = mtk_recv(e.ev, &m, e.acc, &e.accn)) >= 0 && guard++ < 300) {
            if (rr == 1) { got++; CHECK_EQ(mtk_check(&m, 1, 0, why, sizeof why), -1); }
            else { struct pollfd pf = { e.ev, POLLIN, 0 }; poll(&pf, 1, 10); }
        }
        CHECK_EQ(got, i == 0 ? 1 : 0); CHECK_EQ(rr, -1);
        eng_finish(&e, 0);
    }
    eng_env();
}

/* Review Focus 5: STOP during a slow allocate+lock (a 200 ms sleep per granule): the engine frees everything and ends */
static void t_eng_stop_in_alloc(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "200", 1);
    eng_t e; mtk_msg m;
    if (eng_start(&e)) return;
    mtk_init(&m, MTK_ALLOC); m.u.alloc.nworkers = 2; m.u.alloc.per_mib = 16; m.u.alloc.gran_mib = 1; m.u.alloc.lock = 1;
    eng_cmd(&e, &m); e.n = 2;
    struct timespec ts = { 0, 500000000 }; nanosleep(&ts, NULL);         /* 16 granules x 200 ms: still locking */
    CHECK(proc_status_kb(e.pid, "VmLck") < 32 * 1024);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    mtk_init(&m, MTK_STOP); eng_cmd(&e, &m);
    int st = eng_finish(&e, 0);                                            /* no READY, no record: it ends */
    clock_gettime(CLOCK_MONOTONIC, &t1);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    CHECK((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 < 2000);
    eng_env();
}

/* ------------------------------------------------------------------ fix round 1: the heartbeat inside a unit */

static unsigned long long blk_calls;
static void count_block(void *u) { (void)u; blk_calls++; }
static void t_algo_beat(void)
{
    size_t words = (5u << 20) / 2;                                         /* 2.5 Mi words: 2 beats per whole sweep */
    uint64_t *a = calloc(words, 8);
    CHECK(a != NULL);
    if (!a) return;
    for (int t = 0; t < MT_NTESTS; t++) {
        mtest_step st; memset(&st, 0, sizeof st);
        st.test = t; st.enabled = 1; st.time_pct = 100; st.seed = 77; st.rounds = 4; st.stride_s = 3;
        mtest_job j; memset(&j, 0, sizeof j);
        unsigned long long beat = 0; blk_calls = 0;
        j.st = &st; j.area = a; j.words = words; j.units = 1; j.nworkers = 1; j.isa = CM_ISA_AUTO; j.llc_bytes = 1 << 20;
        j.beat = &beat; j.on_block = count_block;
        mtest_jobres r;
        mtest_algo_run(&j, &r);
        CHECK_EQ(r.errors, 0); CHECK_EQ(r.status, MTJ_DONE);
        CHECK(beat >= 1); CHECK_EQ(blk_calls, beat);                       /* every test beats inside its unit */
        if (beat < 1) printf("  no beat in %s\n", mtest_test_id[t]);
        if (t == MT_OWN_ADDRESS) CHECK_EQ(beat, 8);                        /* 4 sweeps x (3 blocks - 1) */
        if (t == MT_MARCH) CHECK_EQ(beat, 12);                             /* 6 sweeps x 2 */
    }
    mtest_job j; memset(&j, 0, sizeof j);                                 /* NULL beat and on_block: nothing called */
    mtest_step st; memset(&st, 0, sizeof st); st.test = MT_RANDOM; st.enabled = 1; st.time_pct = 100;
    j.st = &st; j.area = a; j.words = words; j.units = 1; j.nworkers = 1;
    blk_calls = 0; mtest_jobres r; mtest_algo_run(&j, &r);
    CHECK_EQ(blk_calls, 0); CHECK_EQ(r.errors, 0);
    free(a);
}

/* a test-mode unit made slow (400 ms per block, 8 blocks): PROGRESS keeps coming at least once a second although one
   unit takes about 3 s, longer than a shrunk watchdog window of 1.5 s */
static double tnow(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static void t_eng_heartbeat(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_BLOCK_DELAY_MS", "400", 1);
    eng_t e; mtk_msg rd, s, m;
    if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 1, 0, 0);                                /* one whole-area unit: 8 sweeps of 2 blocks */
    eng_cmd(&e, &s);
    double t0 = tnow(), last = t0, gap = 0; int nprog = 0, end = 0;
    while (tnow() - t0 < 9) {
        int g = eng_get(&e, &m, 2000);
        if (g != 1) break;
        if (m.type == MTK_PROGRESS) { double t = tnow(); if (t - last > gap) gap = t - last; last = t; nprog++; }
        if (m.type == MTK_STEP_END) { end = 1; if (tnow() - last > gap) gap = tnow() - last; break; }
    }
    double took = tnow() - t0;
    CHECK_EQ(end, 1);
    CHECK(took > 2.5);                                                     /* the unit really was slow */
    CHECK(gap < 1.5);                                                      /* a heartbeat at least every ~1 s */
    CHECK(nprog >= 2);
    if (gap >= 1.5 || took <= 2.5) printf("  unit %.2f s, longest gap without PROGRESS %.2f s, %d PROGRESS\n", took, gap, nprog);
    CHECK_EQ(m.u.end.errors, 0); CHECK_EQ(m.u.end.units_done, 1);
    eng_quit(&e);
}

/* Stop and give-back take effect within a block, not a unit (non-cross; Stop also in a cross-check step) */
static void t_eng_stop_in_block(void)
{
    for (int cross = 0; cross < 2; cross++) {
        eng_env();
        setenv("SRS_TEST_MEMTEST_BLOCK_DELAY_MS", "400", 1);
        eng_t e; mtk_msg rd, s, k; eng_run r;
        if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
        eng_stepmsg(&s, MT_RANDOM, 0, 3, 0, cross);                        /* three units of ~3 s each */
        memset(&r, 0, sizeof r);
        eng_cmd(&e, &s);
        struct timespec ts = { 1, 0 }; nanosleep(&ts, NULL);
        double t0 = tnow();
        mtk_init(&k, MTK_STOP); eng_cmd(&e, &k);
        if (eng_collect(&e, &r, 4000) == 1) {
            double dt = tnow() - t0;
            CHECK_EQ(r.end.type, MTK_STEP_END); CHECK_EQ(r.end.u.end.status, MTJ_STOPPED);
            CHECK(dt < 1.0);                                               /* one block is 0.4 s; a unit is ~3 s */
            if (dt >= 1.0) printf("  cross %d: STOP took %.2f s\n", cross, dt);
            CHECK_EQ(r.end.u.end.errors, 0);                               /* the stopped unit's stale reads not counted */
            CHECK_EQ(r.end.u.end.units_done, 0);
        } else { printf("  cross %d: no STEP_END after STOP\n", cross); fails++; eng_log(&e); }
        eng_quit(&e);
    }
    eng_env();                                                             /* a give-back inside a unit (non-cross) */
    setenv("SRS_TEST_MEMTEST_BLOCK_DELAY_MS", "400", 1);
    eng_t e; mtk_msg rd, s, k, m;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_RANDOM, 0, 1, 0, 0);
    eng_cmd(&e, &s);
    struct timespec ts = { 1, 0 }; nanosleep(&ts, NULL);
    double t0 = tnow();
    mtk_init(&k, MTK_SHRINK); k.u.shrink.keep = 1; eng_cmd(&e, &k);
    CHECK_EQ(eng_wait(&e, MTK_SHRUNK, &m, 3000), 1);
    CHECK_EQ(m.type, MTK_SHRUNK); CHECK_EQ(m.u.shrunk.workers, 1);
    double dt = tnow() - t0;
    CHECK(dt < 1.0);
    if (dt >= 1.0) printf("  give-back took %.2f s\n", dt);
    eng_run r; memset(&r, 0, sizeof r);
    if (eng_collect(&e, &r, 6000) == 1) { CHECK_EQ(r.end.u.end.status, MTJ_DONE); CHECK_EQ(r.end.u.end.errors, 0); CHECK_EQ(r.end.u.end.units_done, 1); }
    eng_quit(&e);
    eng_env();
}

/* M-1: SRS started with some of fds 0..2 closed: the engine's log and pipes must never land there (events intact, and
   the engine's own lines reach its log file) */
static int log_has_pid(int pid)
{
    char p[600], l[400], want[64];
    snprintf(p, sizeof p, "%s/cache/srs/memtest-engine.log", eng_dir);
    snprintf(want, sizeof want, "memtest-engine[%d]: started", pid);
    FILE *f = fopen(p, "r"); int hit = 0;
    while (f && fgets(l, sizeof l, f)) hit |= strstr(l, want) != NULL;
    if (f) fclose(f);
    return hit;
}
static void t_eng_closed_stdio(void)
{
    static const int sets[3][3] = { { 1, -1, -1 }, { 0, -1, -1 }, { 0, 1, 2 } };   /* stdout; stdin; all three */
    for (int c = 0; c < 3; c++) {
        eng_env();
        fflush(stdout);
        pid_t p = fork();
        if (p == 0) {
            for (int k = 0; k < 3; k++) if (sets[c][k] >= 0) close(sets[c][k]);
            int f0 = fails, epid = -1;
            eng_t e; mtk_msg rd, s; eng_run r;
            if (eng_start(&e) || eng_alloc(&e, 1, 16, NULL, &rd)) { eng_finish(&e, 0); _exit(2); }
            epid = e.pid;
            eng_stepmsg(&s, MT_OWN_ADDRESS, 0, 1, 0, 0);
            if (eng_step(&e, &s, &r, 8000) != 1 || r.end.type != MTK_STEP_END || r.end.u.end.errors) fails++;
            eng_quit(&e);
            if (!log_has_pid(epid)) _exit(3);
            _exit(fails == f0 ? 0 : 1);
        }
        int st = -1;
        if (p > 0) waitpid(p, &st, 0);
        CHECK(p > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0);
        if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) printf("  closed set %d: helper exit status 0x%x (2 alloc, 1 records, 3 log)\n", c, st);
    }
    eng_env();
}

/* alias memory only when the alias fault asks for it */
static void t_eng_alias_only_when_asked(void)
{
    for (int al = 0; al < 2; al++) {
        eng_env();
        if (al) setenv("SRS_TEST_MEMTEST_FAULT", "alias:1:3", 1);
        eng_t e; mtk_msg rd;
        if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
        char p[64]; snprintf(p, sizeof p, "/proc/%d/maps", e.pid);
        FILE *f = fopen(p, "r"); char l[512]; int hits = 0;
        while (f && fgets(l, sizeof l, f)) hits += strstr(l, "srs-memtest-alias") != NULL;
        if (f) fclose(f);
        if (al) CHECK(hits > 0); else CHECK_EQ(hits, 0);
        eng_quit(&e);
    }
    eng_env();
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--memtest-engine")) return mtk_engine_main(argc, argv);   /* the engine child (Task 6) */
    alarm(240);
    signal(SIGPIPE, SIG_IGN);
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
        { "t_guard_unreadable", t_guard_unreadable }, { "t_cpus_allowed_fallback", t_cpus_allowed_fallback },
        { "t_memfail_drain", t_memfail_drain }, { "t_mf_burst_short", t_mf_burst_short }, { "t_mtk_check_bad", t_mtk_check_bad },
        { "t_eng_env_refused", t_eng_env_refused }, { "t_eng_ready", t_eng_ready }, { "t_eng_llc", t_eng_llc },
        { "t_eng_step_clean", t_eng_step_clean }, { "t_eng_step_fault", t_eng_step_fault }, { "t_eng_limit_256", t_eng_limit_256 },
        { "t_eng_burst_refused", t_eng_burst_refused }, { "t_eng_one_job", t_eng_one_job }, { "t_eng_sigbus", t_eng_sigbus },
        { "t_eng_sigbus_cross", t_eng_sigbus_cross }, { "t_eng_shrink", t_eng_shrink }, { "t_eng_stop_hold", t_eng_stop_hold },
        { "t_eng_nolock", t_eng_nolock }, { "t_eng_affinity_subset", t_eng_affinity_subset }, { "t_eng_pdeathsig", t_eng_pdeathsig },
        { "t_eng_hooks", t_eng_hooks }, { "t_eng_alias_only_when_asked", t_eng_alias_only_when_asked },
        { "t_eng_stop_in_alloc", t_eng_stop_in_alloc }, { "t_algo_beat", t_algo_beat },
        { "t_eng_heartbeat", t_eng_heartbeat }, { "t_eng_stop_in_block", t_eng_stop_in_block },
        { "t_eng_closed_stdio", t_eng_closed_stdio },
    };
    const char *only = getenv("MEMTEST_UNIT_ONLY");                       /* a debugging aid: run the named tests only */
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        if (only && *only && !strstr(only, t[i].name)) continue;
        int f0 = fails; t[i].fn();
        printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", t[i].name); fflush(stdout);
    }
    if (root[0]) rmtree(root);
    if (eng_dir[0]) rmtree(eng_dir);
    printf("memtest-unit: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
