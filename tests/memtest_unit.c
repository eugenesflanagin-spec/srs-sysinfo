/* tests/memtest_unit.c - Memory Test (SRS 4.0, chain B Task 5): sizing, the safety-net decision, machine-check unit classes,
 * hwpoison lines, EDAC and the read-only system readers. Everything reads a made-up root (SRS_TEST_SYSFS_ROOT) or the
 * SRS_TEST_MEMTEST_* hooks; nothing touches the real /sys or /proc.
 * Task 6: the engine child and its pipe protocol. This binary is also the engine (main runs mtk_engine_main for
 * --memtest-engine, the way SRS's own binary will); the t_eng_* tests start it through mtk_spawn over real pipes, always
 * in test mode on a made-up size (SRS_TESTING=1, SRS_TEST_MEMTEST_MB=64, at most 4 workers x 16 MiB), with HOME and
 * XDG_CACHE_HOME in a temporary folder (the engine log lands there), and reap every child they start (by its PID).
 * Task 7: the controller (memtest.c). The t_ctl_* tests run whole short runs on a made-up root (2 cores x 2 threads, an
 * empty kernel log, check_interval 2), SRS_TEST_MEMTEST_MB=32, 1-4 workers, each run a few seconds; the state, cache,
 * home and runtime folders are in the scratch folder (XDG_STATE_HOME too: memtest.lock and memtest-run.json never land
 * in the real one). load_gate.c's in-process probes are stand-ins here; its lock-file rows are real lock files held by
 * child processes (killed and reaped by PID). t_ctl_interlock_outside re-execs this binary without SRS_TESTING.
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
#include "load_gate.h"
#include "memtest.h"
#include "memtest_engine.h"
#include "memtest_fault.h"
#include "memtest_sys.h"
#include "run_record.h"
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
        { 109, "kate", 9000000 }, { 110, "qemu-img", 50000 }, { 111, "steamos-manager", 13000 },   /* idle: under 100 MB */
        { 112, "steamwebhelper", 101376 }, { 113, "qemu-ga", 102399 },   /* 99.0 MB and 99.999 MB: still below the floor */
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
    CHECK(all == 6);
    for (int i = 0; i < all; i++)
        CHECK(!strstr(lines[i], "chromium") && !strstr(lines[i], "bash") && !strstr(lines[i], "kate") &&
              !strstr(lines[i], "steamos-manager") && !strstr(lines[i], "qemu-img") && !strstr(lines[i], "qemu-ga"));   /* idle, under 100 MB */
    CHECK(strstr(lines[5], "memtester") != NULL);                                 /* another memory tester at any size */
    wr("proc/112/status", "Name:\tsteamwebhelper\nVmRSS:\t102400 kB\n");           /* 100 MB exactly and 146 MB are loads again */
    wr("proc/113/status", "Name:\tqemu-ga\nVmRSS:\t150000 kB\n");
    all = mtest_heavy_programs(lines, 9);
    CHECK_EQ(all, 8);
    int sw = 0, ga = 0;
    for (int i = 0; i < all; i++) { sw += strstr(lines[i], "steamwebhelper (100 MB)") != NULL; ga += strstr(lines[i], "qemu-ga (146 MB)") != NULL; }
    CHECK(sw == 1 && ga == 1);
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
    /* 4.3 (Task 23): a "RAM-NOT-VALID" row is no reference either (before " STOPPED" or alone), and a line longer than
       2047 bytes is read whole (its tail is never taken for a row of its own) */
    {
        static char big[6000];
        char longset[2022];   /* "time\tsrspi\t" (26) + 2021 = 2047: the old fgets(2048) cut the line right before "tail" */
        memset(longset, 'x', sizeof longset - 1);
        longset[sizeof longset - 1] = 0;
        snprintf(big, sizeof big,
                 "time\ttest\tsettings\tresult\tbuild\tother_cpu_pct\tbusiest\tbusiest_core_pct\tmem_mts\tmb_bytes\tconditions\n"
                 "2026-12-02 10:00:00\tcachemem\tx\tmem 71000 94000 68000 70.0ns | L1 1 2 3 4.0ns\tgcc\t-\t-\t-\t6000\t1000000\t-\n"
                 "2026-12-03 10:00:00\tcachemem\tx\tmem 99000 99000 99000 60.0ns RAM-NOT-VALID\tgcc\t-\t-\t-\t6000\t1000000\t-\n"
                 "2026-12-04 10:00:00\tcachemem\tx\tmem 99000 99000 98000 60.0ns RAM-NOT-VALID STOPPED\tgcc\t-\t-\t-\t6000\t1000000\t-\n"
                 "2026-12-05 10:00:00\tsrspi\t%stail\tcachemem\tq\tmem 1 2 77777 1.0ns\tgcc\n", longset);
        wr("xdg/.cache/srs/bench-history.tsv", big);
        CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 68000e6);                     /* not 99000 / 98000, not the long line's tail */
    }
    /* 4.3 lines carry the unit (mb_bytes, column 10), the CCD a run was pinned to (" ccd=N" in the settings) and the busy
       figures (columns 6 and 8): a --mib line's copy figure is MiB/s (read as MB/s the reference came out 4.6 % low), and
       a run on one CCD or on a busy PC is slower than this PC's memory - neither is the reference */
#define H11 "time\ttest\tsettings\tresult\tbuild\tother_cpu_pct\tbusiest\tbusiest_core_pct\tmem_mts\tmb_bytes\tconditions\n"
#define CM(day, set, copy, pct, core, unit) "2026-12-" day " 10:00:00\tcachemem\t" set "\tmem 71000 94000 " copy " 70.0ns | L1 1 2 3 4.0ns\tgcc\t" pct "\t" \
                                            "amiberry\t" core "\t6000\t" unit "\t-\n"
    wr("xdg/.cache/srs/bench-history.tsv", H11 CM("02", "threads=16", "68000", "0", "0", "1000000") CM("03", "threads=16", "64850", "0", "0", "1048576"));
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 64850.0 * 1048576);               /* a --mib line: MiB/s (old: 64850e6) */
    wr("xdg/.cache/srs/bench-history.tsv", H11 CM("02", "threads=16", "68000", "0", "0", "1000000") CM("03", "threads=8 seconds=1.0 code=avx2 ccd=1", "41000", "0", "0", "1000000"));
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 68000e6);                         /* not the run on CCD 1 (old: 41000e6) */
    wr("xdg/.cache/srs/bench-history.tsv", H11 CM("02", "ccd=0", "41000", "0", "0", "1000000"));
    CHECK_EQ(mtest_ref_bw(&bw), -1);                                              /* ... nor one whose settings start with it */
    wr("xdg/.cache/srs/bench-history.tsv", H11 CM("02", "threads=16", "68000", "9", "49", "1000000") CM("03", "threads=16", "50000", "10", "0", "1000000")
       CM("04", "threads=16", "51000", "0", "50", "1000000"));
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 68000e6);                         /* 9 % / 49 % is not busy; 10 % of the CPU and 50 % of a core are (old: 51000e6) */
    wr("xdg/.cache/srs/bench-history.tsv", H11 CM("02", "threads=16", "68000", "-", "-", "1000000") CM("03", "threads=16", "69000", "-", "-", "-"));
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 69000e6);                         /* busy not measured ("-") = not busy; unit "-" = MB/s */
    /* a line from before 4.3 (5 columns) has no unit: MB/s, as always */
    wr("xdg/.cache/srs/bench-history.tsv", "time\ttest\tsettings\tresult\tbuild\n2026-12-02 10:00:00\tcachemem\tx\tmem 71000 94000 68000 70.0ns\tgcc\n");
    CHECK_EQ(mtest_ref_bw(&bw), 0); CHECK(bw == 68000e6);
#undef CM
#undef H11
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
    /* F1: a SHRUNK lock larger than the area kept, a negative SIGBUS lock or one larger than an area: refused */
    mtk_init(&m, MTK_SHRUNK); m.u.shrunk.workers = 1; m.u.shrunk.mib_total = 16; m.u.shrunk.locked_mib = 16;
    CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), 0);
    m.u.shrunk.locked_mib = 17; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1); CHECK(strstr(why, "SHRUNK") != NULL);
    m.u.shrunk.locked_mib = -1; CHECK_EQ(mtk_check(&m, 2, 1000, why, sizeof why), -1);
    mtk_init(&m, MTK_SIGBUS); m.u.sigbus.worker = 1; m.u.sigbus.locked_mib = 16; CHECK_EQ(mtk_check(&m, 2, 2u << 20, why, sizeof why), 0);
    m.u.sigbus.locked_mib = 17; CHECK_EQ(mtk_check(&m, 2, 2u << 20, why, sizeof why), -1);
    m.u.sigbus.locked_mib = -1; CHECK_EQ(mtk_check(&m, 2, 0, why, sizeof why), -1);
    mtk_init(&m, MTK_PROGRESS);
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
    if (full) CHECK_EQ(m.u.shrunk.locked_mib, 32);                     /* F1: the lock of the areas kept */
    CHECK(m.u.shrunk.locked_mib <= m.u.shrunk.mib_total);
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
}

static double tnow(void);
static void nap_ms(int ms);
/* I-1: the free-memory floor STOPS the set-up (locked or not); it never just unlocks and goes on touching */
static int eng_alloc_raw(eng_t *e, int n, long per, int lock, mtk_msg *r, int ms)
{
    mtk_msg m; mtk_init(&m, MTK_ALLOC);
    m.u.alloc.nworkers = n; m.u.alloc.lock = lock; m.u.alloc.huge = 1; m.u.alloc.per_mib = per; m.u.alloc.gran_mib = 1;
    cpu_set_t set; CPU_ZERO(&set);
    int have = sched_getaffinity(0, sizeof set, &set) == 0, c = 0;
    for (int w = 0; w < n; w++) {
        while (have && c < CPU_SETSIZE - 1 && !CPU_ISSET(c, &set)) c++;
        m.u.alloc.cpu[w] = (uint16_t)c++;
    }
    eng_cmd(e, &m);
    e->n = n; e->words = (size_t)per * 131072;
    return eng_wait(e, MTK_READY, r, ms);
}
static void floor_case(int lock, const char *memavail_text, const char *want)
{
    eng_env();
    char p[600]; snprintf(p, sizeof p, "%s/memavail", eng_dir);
    if (memavail_text) { FILE *f = fopen(p, "w"); if (f) { fputs(memavail_text, f); fclose(f); } }
    else snprintf(p, sizeof p, "%s/no-such-file", eng_dir);
    setenv("SRS_TEST_MEMTEST_MEMAVAIL", p, 1);
    eng_t e; mtk_msg rd;
    if (eng_start(&e)) { eng_finish(&e, 0); return; }
    int r = eng_alloc_raw(&e, 1, 16, lock, &rd, 8000);
    CHECK_EQ(r, 1);
    if (r == 1) {
        CHECK_EQ(rd.type, MTK_FAIL);                                       /* never READY with the area still "tested" */
        CHECK(strstr(rd.u.fail.why, "stopped to protect the desktop") != NULL);
        CHECK(strstr(rd.u.fail.why, want) != NULL);
    }
    eng_finish(&e, 1);
}
/* a profile's lock step (Memory LockGranule, up to 4 TB) must not weaken the floor: it is checked per slice of at most 16 MiB */
static void t_eng_floor_big_granule(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "300", 1);
    eng_t e; mtk_msg rd;
    if (eng_start(&e)) { eng_finish(&e, 0); return; }
    mtk_msg m; mtk_init(&m, MTK_ALLOC);
    m.u.alloc.nworkers = 1; m.u.alloc.lock = 0; m.u.alloc.huge = 1; m.u.alloc.per_mib = 48; m.u.alloc.gran_mib = 48;   /* one step = the whole area */
    cpu_set_t set; CPU_ZERO(&set); sched_getaffinity(0, sizeof set, &set);
    int c = 0; while (c < CPU_SETSIZE - 1 && !CPU_ISSET(c, &set)) c++;
    m.u.alloc.cpu[0] = (uint16_t)c;
    eng_cmd(&e, &m);
    e.n = 1;
    nap_ms(450);
    char p[600]; snprintf(p, sizeof p, "%s/memavail", eng_dir);
    FILE *f = fopen(p, "w"); if (f) { fputs("307200\n", f); fclose(f); }
    int r = eng_wait(&e, MTK_READY, &rd, 8000);
    CHECK_EQ(r, 1);
    if (r == 1) { CHECK_EQ(rd.type, MTK_FAIL); CHECK(strstr(rd.u.fail.why, "only 300 MB left") != NULL); }
    unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    eng_finish(&e, 1);
}
static void t_eng_floor_stops(void)
{
    floor_case(1, "409600\n", "only 400 MB left");                         /* locked area, 400 MiB free */
    floor_case(0, "409600\n", "only 400 MB left");                         /* --no-lock / Lock=0: the same floor */
    floor_case(1, NULL, "free memory could not be read");
    floor_case(0, NULL, "free memory could not be read");
    /* mid-way: plenty at first, the floor trips while the area is set up: the set-up ends early, not after every granule */
    eng_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "300", 1);
    eng_t e; mtk_msg rd;
    if (eng_start(&e)) { eng_finish(&e, 0); return; }
    double t0 = tnow();
    mtk_msg m; mtk_init(&m, MTK_ALLOC);
    m.u.alloc.nworkers = 1; m.u.alloc.lock = 0; m.u.alloc.huge = 1; m.u.alloc.per_mib = 16; m.u.alloc.gran_mib = 1;
    cpu_set_t set; CPU_ZERO(&set); sched_getaffinity(0, sizeof set, &set);
    int c = 0; while (c < CPU_SETSIZE - 1 && !CPU_ISSET(c, &set)) c++;
    m.u.alloc.cpu[0] = (uint16_t)c;
    eng_cmd(&e, &m);
    e.n = 1;
    nap_ms(700);
    char p[600]; snprintf(p, sizeof p, "%s/memavail", eng_dir);
    FILE *f = fopen(p, "w"); if (f) { fputs("307200\n", f); fclose(f); }
    int r = eng_wait(&e, MTK_READY, &rd, 8000);
    CHECK_EQ(r, 1);
    if (r == 1) { CHECK_EQ(rd.type, MTK_FAIL); CHECK(strstr(rd.u.fail.why, "only 300 MB left") != NULL); }
    CHECK(tnow() - t0 < 3.5);                                              /* 16 granules x 300 ms would be 4.8 s */
    unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    eng_finish(&e, 1);
}

/* M3 / M4: the engine log is never written or cut through a planted link; a saved report is a new 0600 file, never through a link */
static void t_minor_files_safe(void)
{
    eng_env();
    char dir[700], lnk[800], vic[800];
    snprintf(dir, sizeof dir, "%s/cache/srs", eng_dir); mkdir(dir, 0700);
    snprintf(vic, sizeof vic, "%s/victim", eng_dir);
    FILE *f = fopen(vic, "w");
    if (f) { for (int i = 0; i < 20000; i++) fputs("0123456789012345678901234567890123456789012345678901234567\n", f); fclose(f); }   /* over 1 MiB */
    struct stat before, after;
    stat(vic, &before);
    snprintf(lnk, sizeof lnk, "%s/memtest-engine.log", dir);
    unlink(lnk);                                                           /* an earlier test left its log there */
    if (symlink(vic, lnk)) { printf("symlink failed\n"); fails++; return; }
    eng_t e;
    if (eng_start(&e)) { eng_finish(&e, 0); return; }
    eng_finish(&e, 1);
    stat(vic, &after);
    CHECK_EQ((long)after.st_size, (long)before.st_size);                   /* not truncated through the link */
    unlink(lnk);
    char path[1100], path2[1100];
    CHECK_EQ(mtest_save_text("one\n", path, sizeof path), 0);
    CHECK_EQ(mtest_save_text("two\n", path2, sizeof path2), 0);
    CHECK(strcmp(path, path2) != 0);                                       /* same second: a second file, nothing overwritten */
    struct stat sb;
    CHECK_EQ(stat(path, &sb), 0);
    CHECK_EQ((int)(sb.st_mode & 0777), 0600);
    unlink(path); unlink(path2);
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

/* ------------------------------------------------------------------ fix for Task 7: the last PROGRESS of a worker */

/* a worker whose job finished must say so (units_done == units_total), even when its last unit came less than 100 ms
   after its previous PROGRESS: the controller's watchdog stops watching a worker only then (a worker that finished
   early would otherwise look hung while a slower peer runs on) */
static void t_eng_last_progress(void)
{
    eng_env();
    eng_t e; mtk_msg rd, s, m;
    if (eng_start(&e) || eng_alloc(&e, 2, 16, NULL, &rd)) { eng_finish(&e, 0); return; }
    eng_stepmsg(&s, MT_OWN_ADDRESS, 0, 64, 16384, 0);                     /* 64 tiny units: many inside 100 ms */
    eng_cmd(&e, &s);
    unsigned long long last[2] = { 0, 0 }, total[2] = { 0, 0 }; int end = 0;
    for (int guard = 0; guard < 5000; guard++) {
        int g = eng_get(&e, &m, 4000);
        if (g != 1) break;
        if (m.type == MTK_PROGRESS && m.u.progress.worker >= 0 && m.u.progress.worker < 2) {
            last[m.u.progress.worker] = m.u.progress.units_done; total[m.u.progress.worker] = m.u.progress.units_total;
        }
        if (m.type == MTK_STEP_END) { end = 1; break; }
    }
    CHECK_EQ(end, 1);
    for (int w = 0; w < 2; w++) { CHECK_EQ(last[w], 64); CHECK_EQ(total[w], 64); }
    eng_quit(&e);
}

/* ------------------------------------------------------------------ the controller (Task 7) */

/* load_gate.c's in-process probes, each switchable (as tests/cycler_unit.c): no cc_running_anywhere stand-in, the lock
   files are real (held by child processes in the scratch state folder) */
static int fake_burn, fake_gpu, fake_search, fake_bench;
int burn_active(void) { return fake_burn; }
int gpu_busy(void) { return fake_gpu; }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (run && rn) run[0] = 0; return fake_search; }
int bench_lock_other(char *who, size_t wn, int *pid)
{
    if (who && wn) snprintf(who, wn, "%s", fake_bench ? "Cache & Memory" : "");
    if (pid) *pid = fake_bench ? 4242 : 0;
    return fake_bench;
}

static char ctl_kmsg[600], ctl_state[600];
static void nap_ms(int ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; while (nanosleep(&t, &t) && errno == EINTR) {} }
static void put_file(const char *path, const char *txt, const char *mode)
{
    FILE *f = fopen(path, mode);
    if (!f) { printf("cannot write %s\n", path); exit(2); }
    fputs(txt, f);
    fclose(f);
}
/* test mode on a made-up root with 2 cores x 2 threads (as core-cycler-gui-test.sh), check_interval 2, an empty kernel
   log, SRS_TEST_MEMTEST_MB=32, and every folder SRS writes (state, cache, home, runtime) in the scratch folder */
static void ctl_env(void)
{
    eng_env();
    setenv("SRS_TEST_MEMTEST_MB", "32", 1);
    unsetenv("SRS_TEST_MEMTEST_WATCHDOG"); unsetenv("SRS_TEST_CYCLER_KMSG_OVERRUN");
    fresh_root();
    for (int i = 0; i < 4; i++) {
        char p[200], v[40];
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/core_id", i); snprintf(v, sizeof v, "%d\n", i % 2); wr(p, v);
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", i); wr(p, "0\n");
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/die_id", i); wr(p, "0\n");
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", i);
        snprintf(v, sizeof v, "%d,%d\n", i % 2, i % 2 + 2); wr(p, v);
    }
    wr("sys/devices/system/machinecheck/machinecheck0/check_interval", "2\n");
    snprintf(ctl_kmsg, sizeof ctl_kmsg, "%s/kmsg", root);
    put_file(ctl_kmsg, "", "w");
    setenv("SRS_TEST_CYCLER_KMSG", ctl_kmsg, 1);
    char p[600];
    snprintf(ctl_state, sizeof ctl_state, "%s/state", eng_dir); mkdir(ctl_state, 0700); setenv("XDG_STATE_HOME", ctl_state, 1);
    snprintf(p, sizeof p, "%s/srs/memtest-run.json", ctl_state); unlink(p);
    snprintf(p, sizeof p, "%s/runtime", eng_dir); mkdir(p, 0700); setenv("XDG_RUNTIME_DIR", p, 1);
    fake_burn = fake_gpu = fake_search = fake_bench = 0;
}
static void memavail_mib(long mib)
{
    char p[600], v[40];
    snprintf(p, sizeof p, "%s/memavail", eng_dir); snprintf(v, sizeof v, "%ld\n", mib * 1024);
    put_file(p, v, "w");
}
static char *record_text(void)
{
    char p[600]; snprintf(p, sizeof p, "%s/srs/memtest-run.json", getenv("XDG_STATE_HOME") ? getenv("XDG_STATE_HOME") : "/nonexistent");
    FILE *f = fopen(p, "r");
    if (!f) return NULL;
    fclose(f);
    return slurp(p);
}
static int record_exists(void)
{
    char p[600];
    snprintf(p, sizeof p, "%s/srs/memtest-run.json", getenv("XDG_STATE_HOME") ? getenv("XDG_STATE_HOME") : "/nonexistent");
    return access(p, F_OK) == 0;
}

/* a profile from its steps and sequence (Cycles 1, Time 1 %, unless the text says otherwise) */
static int ctl_prof(mtest_profile *p, const char *head, const char *steps)
{
    char t[4096], why[200], st[3000], seq[200] = "";
    const char *q = strstr(steps, "Sequence=");                            /* a Sequence= line goes to [Profile] */
    snprintf(st, sizeof st, "%s", steps);
    if (q) {
        size_t a = (size_t)(q - steps), l = strcspn(q, "\n");
        snprintf(seq, sizeof seq, "%.*s\n", (int)l, q);
        memmove(st + a, st + a + l + (q[l] ? 1 : 0), strlen(st + a + l + (q[l] ? 1 : 0)) + 1);
    }
    snprintf(t, sizeof t, "[Profile]\nFormat=srs-memtest-1\nName=Test profile\n%s\n%s%s", head ? head : "Cycles=1\nTime=1\nWorkers=0",
             seq, st);
    if (mtp_parse_srs(t, strlen(t), "test", p, why, sizeof why)) { printf("  profile: %s\n", why); fails++; return -1; }
    for (int i = 0; i < p->nnote; i++)                                     /* only the notes a test means to cause */
        if (!strstr(p->note[i], "the step is skipped")) { printf("  profile note: %s\n", p->note[i]); fails++; }
    return 0;
}
static int engine_seen;
static void log_dump(void);
/* start and tick (every 10 ms) until the run ends or limit_s: 0 = it ran, -1 = refused. The engine's PID is checked
   to be gone afterwards (reaped by the controller) */
static int ctl_run(const mtest_profile *p, const mtest_opts *o, mtest_status *st, double limit_s)
{
    char why[200];
    if (mtest_start(p, o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; return -1; }
    double t0 = tnow(); int pid = 0;
    while (mtest_tick(st)) {
        int e = mtest_engine_pid(); if (e > 0) pid = e;
        if (tnow() - t0 > limit_s) { printf("  run did not end in %.0f s: stopped\n", limit_s); fails++; mtest_stop(); mtest_tick(st); break; }
        nap_ms(10);
    }
    engine_seen = pid;
    if (getenv("MEMTEST_UNIT_LOG")) log_dump();                            /* a debugging aid: the controller's log */
    CHECK_EQ(mtest_engine_pid(), 0);
    if (pid > 0) CHECK(kill(pid, 0) != 0);                                 /* no leftover engine */
    return 0;
}
typedef int (*st_pred)(const mtest_status *s, void *a);
static int ctl_until(st_pred f, void *a, double limit_s, mtest_status *st)
{
    double t0 = tnow();
    for (;;) {
        int run = mtest_tick(st);
        if (f(st, a)) return 1;
        if (!run || tnow() - t0 > limit_s) return 0;
        nap_ms(10);
    }
}
static char *saved_report(const mtest_status *st);
static int p_in_step0(const mtest_status *s, void *a) { return s->phase == 1 && s->cur_seq == *(int *)a; }
static int p_in_hold(const mtest_status *s, void *a) { (void)a; return s->phase == 1 && s->hold_left_s > 0; }
static int p_workers(const mtest_status *s, void *a) { return s->workers == *(int *)a; }
/* tick until the run ends (limit_s) */
static void ctl_finish(mtest_status *st, double limit_s)
{
    double t0 = tnow();
    while (mtest_tick(st)) {
        if (tnow() - t0 > limit_s) { printf("  run did not end in %.0f s: stopped\n", limit_s); fails++; mtest_stop(); mtest_tick(st); break; }
        nap_ms(10);
    }
    if (getenv("MEMTEST_UNIT_LOG")) log_dump();
    CHECK_EQ(mtest_engine_pid(), 0);
}
static int log_count(const char *s)
{
    static char lines[MTEST_LOG_MAX][240];
    int n = mtest_log(lines, 0, MTEST_LOG_MAX, NULL), k = 0;
    for (int i = 0; i < n; i++) if (strstr(lines[i], s)) k++;
    return k;
}
static void log_dump(void)
{
    static char lines[MTEST_LOG_MAX][240];
    int n = mtest_log(lines, 0, MTEST_LOG_MAX, NULL);
    printf("  --- controller log ---\n");
    for (int i = 0; i < n; i++) printf("  | %s\n", lines[i]);
}
static int verdict(const mtest_status *st, char *s, size_t n)
{
    int v = mtest_verdict(st, s, n);
    return v;
}
#define CHECK_VERDICT(st, want, sub) do { char vs_[400]; int v_ = verdict(st, vs_, sizeof vs_); CHECK_EQ(v_, want); \
    CHECK(strstr(vs_, sub) != NULL); if (v_ != (want) || !strstr(vs_, sub)) { printf("  verdict %d: %s\n", v_, vs_); log_dump(); } } while (0)

/* a child process holding the run lock NAME (rr_lock_take) until drop_lock: its PID, -1 = it could not */
static int hold_lock(const char *name)
{
    int pf[2];
    if (pipe(pf)) return -1;
    pid_t p = fork();
    if (p == 0) {
        close(pf[0]);
        int fd = rr_lock_take(name);
        char c = fd >= 0 ? 'y' : 'n';
        if (write(pf[1], &c, 1) != 1) _exit(1);
        for (;;) pause();
    }
    close(pf[1]);
    char c = 0;
    if (p < 0 || read(pf[0], &c, 1) != 1 || c != 'y') { close(pf[0]); if (p > 0) { kill(p, SIGKILL); waitpid(p, NULL, 0); } return -1; }
    close(pf[0]);
    return p;
}
static void drop_lock(int pid) { if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); } }

#define P_ONE_RANDOM "[Step0]\nTest=random\nTime=100\nSeed=0x1E5F00001234\n"
#define P_FADE(w) "[Step0]\nTest=fade\nTime=100\nWait=" #w "\nPattern=0x5555555555555555\n"

static mtest_opts ctl_opts(int workers, int skip_late)
{
    mtest_opts o; mtest_opts_default(&o);
    o.workers = workers; o.skip_late = skip_late;
    return o;
}

static void t_ctl_interlock(void)
{
    ctl_env();
    unsetenv("SRS_TEST_MEMTEST_MB");
    mtest_profile p; char why[200] = "";
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), -1);
    CHECK(strstr(why, "tests run only on a made-up size") != NULL);
    CHECK_EQ(mtest_active(), 0); CHECK_EQ(mtest_engine_pid(), 0); CHECK_EQ(record_exists(), 0);
    setenv("SRS_TEST_MEMTEST_MB", "4096", 1);                              /* out of 16..256: the same refusal */
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), -1);
    CHECK(strstr(why, "tests run only on a made-up size") != NULL);
    mtp_free(&p);
}

/* M11, outside test mode: re-exec this binary with SRS_TESTING unset (the child refuses, or stops at once and fails) */
static int interlock_child(int which)
{
    /* the child's own safety, should the interlock ever break: one worker, 16 MB, stopped at once */
    mtest_profile p; mtest_opts o; char why[200] = "";
    if (mtp_builtin("quick", &p)) return 5;
    mtest_opts_default(&o); o.workers = 1; o.total_mib = 16; o.skip_late = 1;
    int r = mtest_start(&p, &o, why, sizeof why);
    if (r == 0) { mtest_stop(); printf("  child %d: STARTED outside test mode\n", which); return 3; }
    if (!strstr(why, "test settings found outside test mode - not started")) { printf("  child %d: refused with \"%s\"\n", which, why); return 4; }
    if (mtest_engine_pid() != 0 || waitpid(-1, NULL, WNOHANG) != -1 || errno != ECHILD) return 6;   /* no engine process */
    if (record_exists()) return 7;                                         /* nothing written */
    mtp_free(&p);
    return 0;
}
static void t_ctl_interlock_outside(void)
{
    ctl_env();
    for (int which = 0; which < 2; which++) {
        pid_t c = fork();
        if (c == 0) {
            unsetenv("SRS_TESTING");
            static const char *const hooks[] = { "SRS_TEST_MEMTEST_MB", "SRS_TEST_SYSFS_ROOT", "SRS_TEST_MEMTEST_MEMAVAIL",
                "SRS_TEST_CYCLER_KMSG" };
            for (size_t i = 0; i < sizeof hooks / sizeof *hooks; i++) unsetenv(hooks[i]);
            if (which == 0) setenv("SRS_TEST_MEMTEST_MB", "32", 1);
            else setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            char *args[] = { (char *)"/proc/self/exe", (char *)"--ctl-interlock-outside", which ? (char *)"1" : (char *)"0", NULL };
            execv("/proc/self/exe", args);
            _exit(9);
        }
        int st = -1;
        waitpid(c, &st, 0);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) printf("  case %d: child status 0x%x\n", which, st);
    }
}

static void t_ctl_chunk_note(void)
{
    ctl_env();
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nChunkMB=512\nSequence=0,0\n")) return;
    mtest_opts o = ctl_opts(2, 1);                                         /* 32 MB: 2 workers x 16 MiB */
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.per_mib, 16);
    CHECK_EQ(log_count("chunk 512 MB is larger than the area per worker: whole area used"), 1);
    CHECK_EQ(st.row[0].state, MTR_DONE); CHECK_EQ(st.row[1].state, MTR_DONE);
    mtp_free(&p);
}

static void t_ctl_clean_standard_mini(void)
{
    ctl_env();
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, "Cycles=1\nTime=1\nWorkers=0\nSequence=1,2,3,4,5,1,0",
                 "[Step0]\nTest=fade\nTime=100\nWait=1\nPattern=0x5555555555555555\n"
                 "[Step1]\nTest=random\nTime=100\nChunkMB=16\nSeed=0x1E5F0000ABCD\n"
                 "[Step2]\nTest=random-inv\nTime=100\nChunkMB=32\nSeed=0x1E5F0000ABCE\n"
                 "[Step3]\nTest=block-move\nTime=100\nShift=0\n"
                 "[Step4]\nTest=wide-move\nTime=100\n"
                 "[Step5]\nTest=block-move\nTime=100\nShift=512\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    int locked = can_lock(32);
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    CHECK_EQ(st.nrows, 7); CHECK_EQ(st.phase, 3); CHECK_EQ(st.running, 0);
    for (int i = 0; i < st.nrows; i++) {
        CHECK_EQ(st.row[i].state, MTR_DONE);
        if (st.row[i].test != MT_FADE) CHECK_EQ(st.row[i].rounded_up, 1);
    }
    CHECK_EQ(st.errors, 0); CHECK_EQ(st.late_skipped, 0); CHECK_EQ(st.errors_checked, 1); CHECK_EQ(st.cycle, 1);
    CHECK_EQ(st.llc_fallback, 1);                                          /* the made-up root has no cache folder */
    char vs[400]; int v = verdict(&st, vs, sizeof vs);
    if (locked) { CHECK_EQ(v, MTV_GREEN); CHECK(!strncmp(vs, "PASS - 1 cycle, 0 errors", 24)); CHECK_EQ(st.lock_partial, 0); }
    else { CHECK_EQ(v, MTV_ORANGE); CHECK(strstr(vs, "not fully locked") != NULL); }
    if (v != (locked ? MTV_GREEN : MTV_ORANGE)) { printf("  verdict: %s\n", vs); log_dump(); }
    char *r = record_text();
    CHECK(r && strstr(r, "\"state\":\"done\"") && strstr(r, "\"format\":1") && strstr(r, "\"llc_fallback\":1"));
    free(r);
    mtp_free(&p);
}

static void t_ctl_fault_red(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:0", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    size_t words = (size_t)16 << 17; int cl = 0, ru = 0;
    size_t cw = mtest_chunk_words(words, 0, &cl);
    unsigned long long units = mtest_units(MT_RANDOM, 1, 100, words, cw, &ru);
    long long want = 0;
    for (unsigned long long u = 0; u < units; u++) {
        oracle_params op; memset(&op, 0, sizeof op);
        op.seed = p.step[0].seed; op.step = 0; op.seq = 0; op.cycle = 0; op.rep = (int)u; op.worker = 0; op.lo = 0; op.hi = words;
        op.stride_s = 3; op.rounds = 4;
        unsigned long long off[64];
        want += oracle_stuck_hits(MT_RANDOM, &op, 1000, 46, 0, off, 64);
    }
    CHECK(want > 0);
    CHECK_EQ(st.row[0].errors, want); CHECK_EQ(st.errors, want); CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK_EQ(st.same_bit, 1); CHECK_EQ((long long)st.bit[46], want); CHECK_EQ(st.distinct_offsets, 1);
    CHECK_VERDICT(&st, MTV_RED, "FAIL - ");
    char vs[400]; verdict(&st, vs, sizeof vs); CHECK(!strncmp(vs, "FAIL - ", 7));
    mtest_err e[4]; CHECK(mtest_errors(e, 0, 4) >= 1); CHECK_EQ(e[0].offset, 8000);
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
}

static void t_ctl_skip_unavailable(void)
{
    ctl_env();
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\n[Step1]\nTest=hammer\nTime=100\nSequence=0,1\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.skipped_steps, 1); CHECK_EQ(st.row[1].state, MTR_SKIP); CHECK_EQ(st.row[0].state, MTR_DONE);
    CHECK_EQ(st.late_skipped, 0);
    CHECK_VERDICT(&st, MTV_ORANGE, "skipped");
    CHECK_VERDICT(&st, MTV_ORANGE, "not available");
    mtp_free(&p);
}

static void t_ctl_watchdog(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "hang:random", 1);
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "2", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "[Step1]\nTest=own-address\nTime=100\nSequence=0,1\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    double t0 = tnow();
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK(tnow() - t0 < 15);
    CHECK_EQ(st.row[0].state, MTR_FAIL); CHECK(strstr(st.row[0].why, "test stopped responding") != NULL);
    CHECK_EQ(st.row[1].state, MTR_DONE);
    CHECK_EQ(st.hangs, 1); CHECK_EQ(st.oom_killed, 0); CHECK_EQ(st.child_sig, 0);
    CHECK_EQ(log_count("new test process"), 1);
    CHECK_VERDICT(&st, MTV_RED, "stopped responding");
    unsetenv("SRS_TEST_MEMTEST_FAULT"); unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    mtp_free(&p);
}

static void t_ctl_oom(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "oom", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.oom_killed, 1); CHECK_EQ(st.child_sig, 0); CHECK_EQ(st.hangs, 0);
    CHECK(strstr(st.end_why, "Linux's out-of-memory killer ended the test") != NULL);
    CHECK_VERDICT(&st, MTV_ORANGE, "Linux's out-of-memory killer ended the test");
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
}

static void t_ctl_child_signal(void)
{
    ctl_env();
    /* the child's own ASan would turn a SIGSEGV into an abort (signal 6): leave SIGSEGV to the kernel in the child */
    const char *ao = getenv("ASAN_OPTIONS");
    char *old = ao ? strdup(ao) : NULL, nv[600];
    snprintf(nv, sizeof nv, "%s%shandle_segv=0", old ? old : "", old && *old ? ":" : "");
    setenv("ASAN_OPTIONS", nv, 1);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, P_FADE(5) "Sequence=0\n")) goto out;
    mtest_opts o = ctl_opts(1, 1);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); goto out; }
    /* ASAN_OPTIONS stays as it is until the run ended: the engine is forked later, on the controller thread */
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    int pid = mtest_engine_pid();
    CHECK(pid > 0);
    if (pid > 0) kill(pid, SIGSEGV);
    ctl_finish(&st, 15);
    CHECK_EQ(st.child_sig, SIGSEGV); CHECK_EQ(st.oom_killed, 0);
    CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK(strstr(st.end_why, "the test process ended (signal 11)") != NULL);
    CHECK_VERDICT(&st, MTV_RED, "the test process ended (signal 11)");
    mtp_free(&p);
out:
    if (old) setenv("ASAN_OPTIONS", old, 1); else unsetenv("ASAN_OPTIONS");
    free(old);
}

static void child_proto(const char *how, const char *sub)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_PROTO", how, 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(1, 1);
    double t0 = tnow();
    if (ctl_run(&p, &o, &st, 20)) { mtp_free(&p); return; }
    CHECK(tnow() - t0 < 10);                                               /* no hang */
    CHECK_EQ(st.child_sig, -1); CHECK_EQ(st.oom_killed, 0);
    CHECK(strstr(st.end_why, sub) != NULL);
    if (!strstr(st.end_why, sub)) printf("  end_why: %s\n", st.end_why);
    CHECK_VERDICT(&st, MTV_RED, "FAIL - ");
    CHECK_VERDICT(&st, MTV_RED, sub);
    unsetenv("SRS_TEST_MEMTEST_PROTO");
    mtp_free(&p);
}
static void t_ctl_child_garbage(void) { child_proto("garbage", "bad record ("); }
static void t_ctl_child_short_record(void) { child_proto("short", "bad record (a record cut short"); }

static void t_ctl_safety_net(void)
{
    ctl_env();
    memavail_mib(4000);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, P_FADE(4) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(4, 1);                                         /* 4 x 8 MiB */
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "3", 1);                           /* 4 s holds and give-backs: no hang */
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    CHECK_EQ(st.workers, 4); CHECK_EQ(st.total_mib, 32);
    int w3 = 3, w2 = 2;
    memavail_mib(400);                                                     /* below 512: one area back */
    CHECK(ctl_until(p_workers, &w3, 4, &st));
    memavail_mib(900);                                                     /* still giving back: up to 1536 */
    CHECK(ctl_until(p_workers, &w2, 4, &st));
    memavail_mib(1600);                                                    /* above 1536: no more */
    ctl_finish(&st, 20);
    CHECK_EQ(st.workers, 2); CHECK_EQ(st.total_mib, 16); CHECK_EQ(st.start_mib, 32);
    /* F1 (owner's run 2026-12-07 06:47, "locked (6912 of 1728 MB)"): after a give-back the lock figure is the areas still
       tested, never more than the area; what was locked at the start is said apart */
    CHECK(st.locked_mib <= st.total_mib);
    if (can_lock(32)) { CHECK_EQ(st.locked_mib, 16); CHECK_EQ(st.lock_partial, 0); }
    {
        char *t = saved_report(&st);
        if (t) {
            if (can_lock(32)) {
                CHECK(strstr(t, "locked (16 of 16 MB, 32 of 32 MB before the area was reduced)") != NULL);
                CHECK(strstr(t, "16 MB of 16 MB (32 of 32 MB before the area was reduced)") != NULL);
            }
            CHECK(strstr(t, "(32 of 16 MB)") == NULL && strstr(t, "32 MB of 16 MB") == NULL);
            free(t);
        }
    }
    if (can_lock(32)) {   /* the record keeps both; a 3.99.2 record (start's lock over the reduced area, no start_locked_mib) loads sane */
        mtest_status rs; mtest_profile rp; char *j = record_text();
        if (mtest_record_get(&rs, &rp, NULL) == 1) {
            CHECK_EQ(rs.locked_mib, 16); CHECK_EQ(rs.start_locked_mib, 32); mtp_free(&rp);
        } else { printf("  no record\n"); fails++; }
        char *a = j ? strstr(j, "\"locked_mib\":16,") : NULL, *b = j ? strstr(j, ",\"start_locked_mib\":32") : NULL;
        CHECK(a != NULL && b != NULL);
        if (a && b) {
            a[13] = '3'; a[14] = '2';                                       /* "locked_mib":32 */
            memmove(b, b + 22, strlen(b + 22) + 1);                        /* no start_locked_mib */
            char pth[600]; snprintf(pth, sizeof pth, "%s/srs/memtest-run.json", getenv("XDG_STATE_HOME"));
            put_file(pth, j, "w");
            if (mtest_record_get(&rs, &rp, NULL) == 1) {
                CHECK_EQ(rs.locked_mib, 16); CHECK_EQ(rs.start_locked_mib, 32); CHECK(rs.locked_mib <= rs.total_mib); mtp_free(&rp);
                if (rs.locked_mib != 16) printf("  kind %d len %zu: %.300s\n", rs.rec_kind, strlen(j), j);
            } else { printf("  old record not read\n"); fails++; }
        }
        free(j);
    }
    CHECK(!strncmp(st.shrink_line, "Area reduced from", 17));
    if (strncmp(st.shrink_line, "Area reduced from", 17)) printf("  shrink_line: %s\n", st.shrink_line);
    CHECK_EQ(log_count("Area reduced from"), 2);
    CHECK_EQ(st.stopped, 0); CHECK_EQ(st.row[0].state, MTR_DONE); CHECK_EQ(st.hangs, 0);
    unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    CHECK_VERDICT(&st, MTV_ORANGE, "reduced");
    memavail_mib(8192);
    mtp_free(&p);
}

/* F2 (owner's run 2026-12-07 06:47): "Pages of the area were found moved out to swap" while the whole area was locked.
   The controller's 1 s check read VmSwap of the whole engine process: its stacks, heap and library data are not locked
   and go to swap under pressure. Locked pages cannot. The fake /proc/<engine>/status (made-up root) says what the
   kernel would: VmSwap > 0 counts for the area only while the kernel does not confirm the whole live area locked
   (VmLck). mode: 0 = full lock, VmLck full; 1 = full lock, VmLck short; 2 = SRS_TEST_MEMTEST_NOLOCK; 3 = a give-back
   first, then VmLck = the areas kept; 4 / 5 = full lock / NOLOCK with VmSwap only while the area is set up (gone at
   READY: the test swapped it back in) */
static int p_engine_up(const mtest_status *s, void *a) { (void)s; (void)a; return mtest_engine_pid() > 0; }
static void swap_status(int pid, long lck_kb, long swap_kb)
{
    char rel[80], txt[200];
    snprintf(rel, sizeof rel, "proc/%d/status", pid);
    snprintf(txt, sizeof txt, "Name:\tsrs-gui\nVmLck:\t%8ld kB\nVmSwap:\t%8ld kB\n", lck_kb, swap_kb);
    wr(rel, txt);
}
static void swap_ctl(int mode, int want)
{
    ctl_env();
    memavail_mib(4000);
    if ((mode == 0 || mode == 1 || mode == 3 || mode == 4) && !can_lock(32)) return;
    if (mode == 2 || mode == 5) setenv("SRS_TEST_MEMTEST_NOLOCK", "1", 1);
    if (mode >= 4) setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "150", 1);    /* 16 granules of 1 MiB: about 2.5 s of set-up, the 1 s samples see it */
    mtest_profile p; mtest_status st; char why[200], rel[80];
    if (ctl_prof(&p, NULL, P_FADE(4) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(mode == 3 ? 4 : 2, 1);                         /* 2 x 16 MiB, or 4 x 8 MiB */
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "3", 1);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    int pid = 0;
    if (mode >= 4) {
        CHECK(ctl_until(p_engine_up, NULL, 5, &st));
        pid = mtest_engine_pid();
        if (pid > 0) swap_status(pid, mode == 4 ? 32768 : 0, 64);         /* VmSwap during the set-up (VmLck full for the
                                                                              locked run: no race with the sample after READY) */
    }
    CHECK(ctl_until(p_in_hold, NULL, 20, &st));
    if (!pid) pid = mtest_engine_pid();
    if (mode == 3) {
        int w3 = 3;
        memavail_mib(400);                                                 /* one area back */
        CHECK(ctl_until(p_workers, &w3, 4, &st));
        memavail_mib(1600);
    }
    if (pid > 0) {
        if (mode >= 4) { snprintf(rel, sizeof rel, "%s/proc/%d/status", root, pid); unlink(rel); }
        else swap_status(pid, mode == 0 ? 32768 : mode == 1 ? 16384 : mode == 3 ? 24576 : 0, 64);
    }
    ctl_finish(&st, 20);
    unsetenv("SRS_TEST_MEMTEST_WATCHDOG"); unsetenv("SRS_TEST_MEMTEST_NOLOCK"); unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    CHECK_EQ(st.swapped_seen, want);
    if (st.swapped_seen != want) { printf("  mode %d\n", mode); log_dump(); }
    char *t = saved_report(&st);
    if (t) {
        CHECK((strstr(t, "moved out to swap") != NULL) == want);
        free(t);
    }
    memavail_mib(8192);
    mtp_free(&p);
}
static void t_ctl_swap_locked(void)
{
    swap_ctl(0, 0);                                                        /* RED before the fix: the false positive */
    swap_ctl(3, 0);                                                        /* after a give-back: the areas kept are locked */
    swap_ctl(4, 0);                                                        /* set-up swap, full lock: not the area */
}
static void t_ctl_swap_failclosed(void)
{
    swap_ctl(1, 1);                                                        /* the kernel says not all of it is locked */
    swap_ctl(2, 1);                                                        /* no lock at all */
    swap_ctl(5, 1);                                                        /* set-up swap without a lock, gone by READY */
}

static void t_ctl_safety_stop(void)
{
    ctl_env();
    memavail_mib(4000);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\n" "[Step1]\nTest=fade\nTime=100\nWait=6\n" "Sequence=0,1\n")) return;
    mtest_opts o = ctl_opts(4, 1);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    memavail_mib(300);
    ctl_finish(&st, 20);
    CHECK(strstr(st.end_why, "stopped to protect the desktop") != NULL);
    if (!strstr(st.end_why, "stopped to protect the desktop")) printf("  end_why: %s\n", st.end_why);
    CHECK_EQ(st.nrows, 2); CHECK_EQ(st.row[0].state, MTR_DONE);           /* partial rows kept */
    CHECK(st.row[1].state != MTR_DONE);
    CHECK_VERDICT(&st, MTV_ORANGE, "stopped to protect the desktop");
    memavail_mib(8192);
    mtp_free(&p);
}

/* a fade step; while it holds, text is appended to the kernel log (or a file is changed): the run's status */
static void hold_then(const char *kmsg_add, const char *file, const char *file_txt, mtest_status *st)
{
    mtest_profile p; char why[200];
    if (ctl_prof(&p, NULL, P_FADE(4) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "3", 1);                           /* each 4 s hold is longer: the heartbeat feeds it */
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, st));
    if (kmsg_add) put_file(ctl_kmsg, kmsg_add, "a");
    if (file) put_file(file, file_txt, "w");
    ctl_finish(st, 20);
    unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    CHECK_EQ(st->hangs, 0);
    mtp_free(&p);
}

/* the lead worker (0, the one that sends HOLD) leaves its fade step by SIGBUS before the holds: no HOLD record comes,
   but the other worker's heartbeat goes on, so a 3 s watchdog never fires during the two 4 s holds */
static void t_ctl_sigbus_hold(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "sigbus:100", 1);
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "3", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_FADE(4) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    double t0 = tnow();
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK(tnow() - t0 > 7.0);                                              /* worker 1 really held twice */
    CHECK_EQ(st.hangs, 0); CHECK_EQ(st.sigbus, 1); CHECK_EQ(st.workers, 1);
    CHECK(st.locked_mib <= st.total_mib);                                  /* F1: the lock goes with the dropped area */
    if (can_lock(32)) { CHECK_EQ(st.total_mib, 16); CHECK_EQ(st.locked_mib, 16); }
    CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK(strstr(st.row[0].why, "took a page") != NULL);
    CHECK_VERDICT(&st, MTV_RED, "took a page");
    unsetenv("SRS_TEST_MEMTEST_FAULT"); unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    mtp_free(&p);
}

static void t_ctl_mce_classes(void)
{
    ctl_env();
    mtest_status st;
    char *umc = fixture("memtest-umc.txt");
    hold_then(umc, NULL, NULL, &st);
    free(umc);
    CHECK(st.mce[MCE_C_MEM] > 0);
    CHECK_VERDICT(&st, MTV_RED, "memory controller");
    ctl_env();
    char *core = fixture("memtest-core.txt"), *c = strstr(core, "CPU:2 ");
    if (c) c[4] = '1';                                                     /* the Load Store Unit block on CPU 1 */
    hold_then(core, NULL, NULL, &st);
    free(core);
    CHECK(st.mce[MCE_C_CORE] > 0); CHECK_EQ(st.mce[MCE_C_MEM], 0);
    CHECK_VERDICT(&st, MTV_RED, "the error came from CPU core 1 (Load Store Unit), not the memory - test that core with Core Cycler");
}

static void t_ctl_memfail(void)
{
    ctl_env();
    mtest_status st;
    char *mf = fixture("memtest-memfail.txt");
    hold_then(mf, NULL, NULL, &st);
    free(mf);
    CHECK(st.memfail > 0);
    CHECK_VERDICT(&st, MTV_RED, "memory-failure");
}

static void t_ctl_edac_rise(void)
{
    ctl_env();
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
    char f[600]; snprintf(f, sizeof f, "%s/sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", root);
    mtest_status st;
    hold_then(NULL, f, "1\n", &st);
    CHECK_EQ(st.edac_present, 1); CHECK_EQ(st.edac_rise, 1);
    CHECK(strstr(st.edac_line, "DIMM_A1") != NULL);
    if (!strstr(st.edac_line, "DIMM_A1")) printf("  edac_line: %s\n", st.edac_line);
    CHECK_VERDICT(&st, MTV_RED, "EDAC");
}

static void t_ctl_lost_log(void)
{
    ctl_env();
    setenv("SRS_TEST_CYCLER_KMSG_OVERRUN", "1", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.log_lost, 1); CHECK_EQ(st.errors, 0);
    CHECK_VERDICT(&st, MTV_ORANGE, "kernel log");
    unsetenv("SRS_TEST_CYCLER_KMSG_OVERRUN");
    mtp_free(&p);
}

static void t_ctl_stop_in_alloc(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "200", 1);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);                                         /* 32 granules of 1 MiB, 200 ms each */
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    nap_ms(500);
    mtest_tick(&st);
    CHECK_EQ(st.phase, 0);
    int pid = mtest_engine_pid();
    CHECK(pid > 0);
    double t0 = tnow();
    mtest_stop();
    CHECK(tnow() - t0 < 3.0);
    CHECK_EQ(mtest_tick(&st), 0); CHECK_EQ(mtest_engine_pid(), 0);
    if (pid > 0) CHECK(kill(pid, 0) != 0);
    CHECK_EQ(st.stopped, 1);
    char *r = record_text(); CHECK(r && strstr(r, "\"state\":\"stopped\"")); free(r);
    unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    mtp_free(&p);
}

/* I-1: free memory falls below the floor while the area is set up: the run ends orange, locked or --no-lock */
static void floor_ctl(int no_lock)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "200", 1);
    memavail_mib(8192);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    o.no_lock = no_lock;
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    nap_ms(500);
    memavail_mib(300);
    ctl_finish(&st, 20);
    CHECK_EQ(st.stopped, 1);
    CHECK(strstr(st.end_why, "stopped to protect the desktop (only 300 MB left)") != NULL);
    CHECK(strstr(st.end_why, "could not start") == NULL);
    CHECK_VERDICT(&st, MTV_ORANGE, "stopped to protect the desktop");
    unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    memavail_mib(8192);
    mtp_free(&p);
}
static void t_ctl_floor_locked(void) { floor_ctl(0); }
static void t_ctl_floor_nolock(void) { floor_ctl(1); }

static void t_ctl_stop_in_hold(void)
{
    ctl_env();
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, P_FADE(30) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    char *r = record_text(); CHECK(r && strstr(r, "\"state\":\"running\"")); free(r);
    nap_ms(1000);
    int pid = mtest_engine_pid();
    double t0 = tnow();
    mtest_stop();
    CHECK(tnow() - t0 < 3.0);
    mtest_tick(&st);
    if (pid > 0) CHECK(kill(pid, 0) != 0);
    r = record_text(); CHECK(r && strstr(r, "\"state\":\"stopped\"")); free(r);
    CHECK_EQ(st.stopped, 1); CHECK(st.row[0].state != MTR_DONE);
    CHECK_VERDICT(&st, MTV_ORANGE, "stopped");
    mtp_free(&p);
}

static void t_ctl_stop_first_error(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:0", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "[Step1]\nTest=own-address\nTime=100\nSequence=0,1\n")) return;
    mtest_opts o = ctl_opts(2, 1); o.stop_on_error = 1;
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.stop_first_error, 1);
    CHECK_EQ(st.row[0].state, MTR_FAIL); CHECK(st.row[0].errors > 0);
    CHECK_EQ(st.row[1].state, MTR_WAIT); CHECK_EQ(st.row[1].errors, 0);   /* the run ended after the first step with errors */
    CHECK(strstr(st.end_why, "stopped at the first error") != NULL);
    CHECK_VERDICT(&st, MTV_RED, "FAIL - ");
    CHECK_VERDICT(&st, MTV_RED, "stopped at the first error");
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
}

/* refused: why = lg_blocked's own words for that load, nothing started, nothing written, memtest.lock let go */
static void gate_refused(const char *what)
{
    mtest_profile p; char why[300] = "", want[300] = "";
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK_EQ(lg_blocked(LG_MEMTEST, want, sizeof want), 1);
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), -1);
    CHECK(want[0] && strstr(why, want) != NULL);
    if (!want[0] || !strstr(why, want)) printf("  %s: why \"%s\", lg_blocked \"%s\"\n", what, why, want);
    CHECK_EQ(mtest_active(), 0); CHECK_EQ(mtest_engine_pid(), 0); CHECK_EQ(record_exists(), 0);
    CHECK_EQ(rr_lock_busy("memtest.lock"), 0);
    mtp_free(&p);
}
static void t_ctl_gate_refuse(void)
{
    ctl_env();
    fake_burn = 1; gate_refused("burn_active"); fake_burn = 0;
    fake_gpu = 1; gate_refused("gpu_busy"); fake_gpu = 0;
    fake_search = 1; gate_refused("gtr_running"); fake_search = 0;
    static const char *const locks[] = { "core-cycler.lock", "co-search.lock", "cpu-check.lock" };
    for (int i = 0; i < 3; i++) {
        int h = hold_lock(locks[i]);
        CHECK(h > 0);
        if (h > 0) { gate_refused(locks[i]); drop_lock(h); }
    }
}

static void start_then_stop(void)
{
    mtest_profile p; char why[300] = ""; mtest_status st;
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), 0);
    if (why[0]) printf("  why: %s\n", why);
    mtest_stop();
    CHECK_EQ(mtest_tick(&st), 0); CHECK_EQ(mtest_engine_pid(), 0);
    mtp_free(&p);
}
static void t_ctl_gate_ask(void)
{
    ctl_env();
    fake_bench = 1;
    char why[300];
    CHECK_EQ(lg_ask(LG_MEMTEST, why, sizeof why), 1);
    CHECK(strstr(why, "benchmark") != NULL);
    CHECK_EQ(lg_blocked(LG_MEMTEST, why, sizeof why), 0);
    start_then_stop();                                                     /* the ask belongs to the front end */
    fake_bench = 0;
}
static void t_ctl_gate_live_cpu(void)
{
    ctl_env();
    int h = hold_lock("cpu-write.lock");
    CHECK(h > 0);
    char why[300];
    CHECK_EQ(lg_blocked(LG_MEMTEST, why, sizeof why), 0);
    CHECK_EQ(lg_ask(LG_MEMTEST, why, sizeof why), 0);
    start_then_stop();
    drop_lock(h);
}
static void t_ctl_own_lock(void)
{
    ctl_env();
    int h = hold_lock("memtest.lock");
    CHECK(h > 0);
    mtest_profile p; char why[300] = "";
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) { drop_lock(h); return; }
    mtest_opts o = ctl_opts(2, 1);
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), -1);
    CHECK(!strcmp(why, "A memory test is running in another SRS window."));
    if (strcmp(why, "A memory test is running in another SRS window.")) printf("  why: %s\n", why);
    CHECK_EQ(mtest_engine_pid(), 0); CHECK_EQ(record_exists(), 0);
    drop_lock(h);
    mtp_free(&p);
}

static void t_ctl_start_nonblocking(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS", "200", 1);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    double t0 = tnow();
    int r = mtest_start(&p, &o, why, sizeof why);
    double took = tnow() - t0;
    CHECK_EQ(r, 0);
    CHECK(took < 0.5);
    mtest_tick(&st);
    CHECK_EQ(st.running, 1); CHECK_EQ(st.phase, 0);
    CHECK(strstr(st.status, "locking") != NULL);
    if (!strstr(st.status, "locking")) printf("  status: %s\n", st.status);
    mtest_stop();
    unsetenv("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    mtp_free(&p);
}

static void t_precheck_warnings(void)
{
    ctl_env();
    wr("proc/meminfo", "MemTotal:       33554432 kB\nMemFree:         1000000 kB\nMemAvailable:   20971520 kB\n");
    wr("sys/class/power_supply/BAT0/type", "Battery\n");
    wr("sys/class/power_supply/BAT0/status", "Discharging\n");
    wr("sys/class/hwmon/hwmon3/name", "spd5118\n");
    wr("sys/class/hwmon/hwmon3/temp1_input", "72000\n");
    wr("proc/4321/comm", "qemu-system-x86\n");
    wr("proc/4321/status", "Name:\tqemu-system-x86\nVmRSS:\t 6291456 kB\n");
    mtest_profile p; mtest_size_out sz; char warn[12][200], why[200] = "";
    if (ctl_prof(&p, NULL, "[Step0]\nTest=own-address\nTime=100\n[Step1]\nTest=hammer\nTime=100\nSequence=0,1\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    int lock_ok = can_lock(32);
    int n = mtest_precheck(&p, &o, &sz, warn, 12, why, sizeof why);
    int k = lock_ok ? 0 : 1;                                               /* a low lock limit: its warning comes first */
    CHECK_EQ(n, 4 + k);
    if (n == 4 + k) {
        CHECK(strstr(warn[k], "battery") != NULL);
        CHECK(strstr(warn[k + 1], "72 C") != NULL);
        CHECK(strstr(warn[k + 2], "qemu-system-x86") != NULL);
        CHECK(strstr(warn[k + 3], "not available") != NULL);
    }
    if (n != 4 + k) for (int i = 0; i < n && i < 12; i++) printf("  warn %d: %s\n", i, warn[i]);
    CHECK_EQ(sz.total_mib, 32); CHECK_EQ(sz.workers, 2);
    o.workers = 8;                                                         /* the sizing warnings come through, first */
    n = mtest_precheck(&p, &o, &sz, warn, 12, why, sizeof why);
    CHECK_EQ(n, 5 + k);
    if (n >= 1) CHECK(strstr(warn[0], "using 4 workers") != NULL);
    o.workers = 2; o.cycles = 10000;                                       /* bad input: refused */
    CHECK_EQ(mtest_precheck(&p, &o, &sz, warn, 12, why, sizeof why), -1);
    CHECK(strstr(why, "ycles") != NULL);
    mtp_free(&p);
    if (ctl_prof(&p, NULL, "[Step0]\nTest=hammer\nTime=100\nSequence=0\n")) return;   /* 0 runnable steps */
    o.cycles = -1;
    CHECK_EQ(mtest_precheck(&p, &o, &sz, warn, 12, why, sizeof why), -1);
    mtp_free(&p);
}

/* the watchdog rule on made-up timelines (no test step under 10 s could show a worker that finishes early) */
static void t_ctl_watchdog_rule(void)
{
    mtest_wd w; unsigned char live[4] = { 1, 1, 1, 0 };
    mtest_wd_start(&w, live, 4, 100.0);
    CHECK_EQ(mtest_wd_hung(&w, 109.9, 10), -1);
    mtest_wd_progress(&w, 0, 3, 3, 101.0);                                 /* worker 0 finished early */
    for (int t = 101; t <= 130; t++) { mtest_wd_progress(&w, 1, (unsigned long long)t - 100, 100, t); mtest_wd_progress(&w, 2, 1, 100, t); }
    CHECK_EQ(mtest_wd_hung(&w, 135.0, 10), -1);                           /* 0 done, 3 not live: not watched */
    mtest_wd_gone(&w, 2);                                                  /* SIGBUS or given back */
    CHECK_EQ(mtest_wd_hung(&w, 139.9, 10), -1);
    CHECK_EQ(mtest_wd_hung(&w, 140.1, 10), 1);                            /* worker 1 silent for 10 s */
    mtest_wd_start(&w, live, 3, 200.0);                                    /* a new step: everyone watched again */
    CHECK_EQ(mtest_wd_hung(&w, 210.1, 10), 0);
}

static mtest_status vt_green(void)
{
    mtest_status s; memset(&s, 0, sizeof s);
    s.phase = 3; s.cycle = 3; s.cycles = 3; s.nrows = 2; s.errors_checked = 1; s.workers = 2; s.per_mib = 16;
    s.total_mib = s.start_mib = s.locked_mib = 32; s.cur_seq = -1;
    for (int i = 0; i < 2; i++) { s.row[i].seq = i; s.row[i].test = i ? MT_FADE : MT_RANDOM; s.row[i].state = MTR_DONE; }
    return s;
}
static void t_verdict_table(void)
{
    static const struct { const char *what; int field; int want; const char *word; } rows[] = {
        { "clean", 0, MTV_GREEN, "PASS - 3 cycles, 0 errors" },
        { "compare errors", 1, MTV_RED, "FAIL - " },
        { "MCE memory controller", 2, MTV_RED, "memory controller" },
        { "MCE fabric", 3, MTV_RED, "fabric" },
        { "MCE core", 4, MTV_RED, "Core Cycler" },
        { "MCE untied", 5, MTV_RED, "could not be tied" },
        { "EDAC rise", 6, MTV_RED, "EDAC" },
        { "memory-failure line", 7, MTV_RED, "memory-failure" },
        { "SIGBUS", 8, MTV_RED, "took a page" },
        { "crash during a step", 9, MTV_RED, "PC restarted" },
        { "hang", 10, MTV_RED, "stopped responding" },
        { "child signal", 11, MTV_RED, "signal 11" },
        { "OOM", 12, MTV_ORANGE, "out-of-memory" },
        { "not locked", 13, MTV_ORANGE, "not fully locked" },
        { "swapped", 14, MTV_ORANGE, "swap" },
        { "skipped step", 15, MTV_ORANGE, "skipped" },
        { "late wait skipped", 16, MTV_ORANGE, "late" },
        { "log not readable", 17, MTV_ORANGE, "kernel log" },
        { "log lost", 18, MTV_ORANGE, "kernel log" },
        { "shrunk", 19, MTV_ORANGE, "reduced" },
        { "stopped", 20, MTV_ORANGE, "stopped" },
        { "cycle not finished", 21, MTV_ORANGE, "not every" },
        { "crash outside a step", 22, MTV_ORANGE, "outside" },
        { "pin failed", 23, MTV_ORANGE, "pinned" },
        { "second abort", 24, MTV_RED, "twice" },
        { "stop at first error", 25, MTV_RED, "stopped at the first error" },
        { "EDAC unreadable", 26, MTV_ORANGE, "EDAC" },
        { "EDAC modules not watched", 27, MTV_ORANGE, "watched only" },
        { "engine ended without a signal", 28, MTV_RED, "exit 1" },
        { "SRS ended outside a step", 29, MTV_ORANGE, "outside" },
        { "a step not run, no stop", 30, MTV_ORANGE, "not every step" },
    };
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        mtest_status s = vt_green();
        switch (rows[i].field) {
        case 1: s.errors = s.row[0].errors = 2; s.row[0].state = MTR_FAIL; s.stored_errs = 2; break;
        case 2: s.mce[MCE_C_MEM] = 1; break;
        case 3: s.mce[MCE_C_FABRIC] = 1; break;
        case 4: s.mce[MCE_C_CORE] = 1; snprintf(s.mce_line, sizeof s.mce_line, "the error came from CPU core 2 (Load Store Unit), not the memory - test that core with Core Cycler"); break;
        case 5: s.mce[MCE_C_UNTIED] = 1; break;
        case 6: s.edac_present = 1; s.edac_rise = 1; snprintf(s.edac_line, sizeof s.edac_line, "EDAC: DIMM_A1 corrected errors 0 -> 1"); break;
        case 7: s.memfail = 1; break;
        case 8: s.sigbus = 1; s.row[0].state = MTR_FAIL; break;
        case 9: s.row[0].state = MTR_CRASH; snprintf(s.row[0].why, sizeof s.row[0].why, "PC restarted during this test"); break;
        case 10: s.hangs = 1; s.row[0].state = MTR_FAIL; snprintf(s.row[0].why, sizeof s.row[0].why, "test stopped responding"); break;
        case 11: s.child_sig = 11; s.row[0].state = MTR_FAIL; snprintf(s.end_why, sizeof s.end_why, "the test process ended (signal 11)"); break;
        case 12: s.oom_killed = 1; s.row[1].state = MTR_WAIT; snprintf(s.end_why, sizeof s.end_why, "Linux's out-of-memory killer ended the test"); break;
        case 13: s.lock_partial = 1; s.locked_mib = 20; break;
        case 14: s.swapped_seen = 1; break;
        case 15: s.skipped_steps = 1; s.row[1].state = MTR_SKIP; break;
        case 16: s.late_skipped = 1; break;
        case 17: s.errors_checked = 0; break;
        case 18: s.log_lost = 1; break;
        case 19: s.total_mib = 16; snprintf(s.shrink_line, sizeof s.shrink_line, "Area reduced from 32 MB to 16 MB at 20:51 (the desktop was short of memory)"); break;
        case 20: s.stopped = 1; s.row[1].state = MTR_WAIT; s.late_skipped = 1; break;
        case 21: s.cycle = 2; break;
        case 22: s.crashes_untied = 1; break;
        case 23: s.pin_failed = 1; break;
        case 24: s.row[0].state = MTR_FAIL; s.row[0].aborts = 2; snprintf(s.row[0].why, sizeof s.row[0].why, "SRS itself stopped twice during this test"); break;
        case 25: s.errors = s.row[0].errors = 1; s.row[0].state = MTR_FAIL; s.stop_first_error = 1; s.stopped = 1; s.row[1].state = MTR_WAIT;
                 snprintf(s.end_why, sizeof s.end_why, "stopped at the first error"); break;
        case 26: s.edac_present = 1; s.edac_lost = 1; break;
        case 27: s.edac_present = 1; s.edac_unwatched = 6; break;
        case 28: s.child_sig = -1; s.row[0].state = MTR_FAIL; snprintf(s.end_why, sizeof s.end_why, "the test process ended (exit 1)"); break;
        case 29: s.stops_untied = 1; break;
        case 30: s.row[1].state = MTR_WAIT; break;
        default: break;
        }
        char vs[400]; int v = mtest_verdict(&s, vs, sizeof vs);
        checks++;
        if (v != rows[i].want || !strstr(vs, rows[i].word)) {
            fails++; printf("FAIL verdict row \"%s\": %d \"%s\" (want %d with \"%s\")\n", rows[i].what, v, vs, rows[i].want, rows[i].word);
        }
        if (rows[i].want == MTV_RED) { checks++; if (strncmp(vs, "FAIL - ", 7)) { fails++; printf("FAIL red row \"%s\" does not start \"FAIL - \"\n", rows[i].what); } }
        if (rows[i].want == MTV_ORANGE) { checks++; if (strncmp(vs, "No errors found, but ", 21)) { fails++; printf("FAIL orange row \"%s\": %s\n", rows[i].what, vs); } }
    }
    mtest_status s = vt_green(); char vs[400];
    s.running = 1; s.phase = 1;
    CHECK_EQ(mtest_verdict(&s, vs, sizeof vs), MTV_NONE);                  /* never green while it runs */
}

static void t_hints(void)
{
    char h[8][240]; int n;
    mtest_status s = vt_green();
    s.errors = s.row[1].errors = 3; s.stored_errs = 3; s.row[1].state = MTR_FAIL; s.dimm_temp_max_c = 58;   /* only in fade */
    s.bit[3] = 1; s.bit[9] = 1; s.bit[40] = 1; s.distinct_offsets = 3;
    n = mtest_hints(&s, h, 8);
    int found = 0; for (int i = 0; i < n; i++) if (strstr(h[i], "Refresh") && strstr(h[i], "58 C")) found = 1;
    CHECK(found);
    s = vt_green();
    s.errors = s.row[0].errors = s.read_errs = s.row[0].read_errs = 4; s.row[0].state = MTR_FAIL;   /* read errors only */
    s.bit[1] = 2; s.bit[7] = 2; s.distinct_offsets = 4;
    n = mtest_hints(&s, h, 8);
    found = 0; for (int i = 0; i < n; i++) if (strstr(h[i], "Read path")) found = 1;
    CHECK(found);
    s = vt_green();
    s.errors = s.row[0].errors = s.stored_errs = 5; s.row[0].state = MTR_FAIL; s.bit[17] = 5; s.same_bit = 1; s.distinct_offsets = 1;
    n = mtest_hints(&s, h, 8);
    found = 0; int dimm = 0;
    for (int i = 0; i < n; i++) { if (strstr(h[i], "one place")) found = 1; if (strstr(h[i], "DIMM_") || strstr(h[i], "A1") || strstr(h[i], "B2")) dimm = 1; }
    CHECK(found); CHECK(!dimm);
    s = vt_green();
    CHECK_EQ(mtest_hints(&s, h, 8), 0);                                    /* a PASS: no hints */
}

/* two cycles: the cycle loop, a done row running again, the cycle number in STEP (the data key) and the errors per cycle */
static void t_ctl_two_cycles(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:0", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, "Cycles=2\nTime=1\nWorkers=0", P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    size_t words = (size_t)16 << 17; int cl = 0, ru = 0;
    size_t cw = mtest_chunk_words(words, 0, &cl);
    unsigned long long units = mtest_units(MT_RANDOM, 1, 100, words, cw, &ru);
    long long want[2] = { 0, 0 }, got[4] = { -1, -1, -1, -1 };
    for (int cy = 0; cy < 2; cy++)
        for (unsigned long long u = 0; u < units; u++) {
            oracle_params op; memset(&op, 0, sizeof op);
            op.seed = p.step[0].seed; op.step = 0; op.seq = 0; op.cycle = cy; op.rep = (int)u; op.worker = 0; op.lo = 0; op.hi = words;
            op.stride_s = 3; op.rounds = 4;
            unsigned long long off[64];
            want[cy] += oracle_stuck_hits(MT_RANDOM, &op, 1000, 46, 0, off, 64);
        }
    CHECK(want[0] > 0 && want[1] > 0);
    CHECK_EQ(mtest_cycle_errors(0, got, 4), 2);
    CHECK_EQ(got[0], want[0]); CHECK_EQ(got[1], want[1]);
    CHECK_EQ(st.row[0].errors, want[0] + want[1]); CHECK_EQ(st.cycle, 2); CHECK_EQ(st.cycles, 2);
    mtest_err e[64]; int ne = mtest_errors(e, 0, 64), c1 = 0;                /* each record carries its cycle (the data key) */
    for (int i = 0; i < ne; i++) c1 += e[i].cycle == 1;
    CHECK_EQ(ne, want[0] + want[1]); CHECK_EQ(c1, want[1]);
    CHECK_VERDICT(&st, MTV_RED, "FAIL - ");
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
    ctl_env();                                                             /* clean, two cycles, the full late wait: green */
    if (ctl_prof(&p, "Cycles=2\nTime=1\nWorkers=0", "[Step0]\nTest=own-address\nTime=100\n[Step1]\nTest=march\nTime=100\nSequence=0,1\n")) return;
    o = ctl_opts(2, 0);
    int locked = can_lock(32);
    if (ctl_run(&p, &o, &st, 30)) { mtp_free(&p); return; }
    CHECK_EQ(st.cycle, 2); CHECK_EQ(st.row[0].state, MTR_DONE); CHECK_EQ(st.row[1].state, MTR_DONE);
    CHECK_EQ(log_count("Cycle 2"), 1);
    if (locked) CHECK_VERDICT(&st, MTV_GREEN, "PASS - 2 cycles, 0 errors");
    mtp_free(&p);
}

/* the safety net blind: MemAvailable unreadable for 5 samples in a row stops the run (orange, with the reason) */
static void t_ctl_memavail_unreadable(void)
{
    ctl_env();
    mtest_profile p; mtest_status st; char why[200], f[600];
    if (ctl_prof(&p, NULL, P_FADE(8) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    snprintf(f, sizeof f, "%s/memavail", eng_dir);
    unlink(f);
    ctl_finish(&st, 20);
    CHECK(strstr(st.end_why, "could not be read") != NULL);
    if (!strstr(st.end_why, "could not be read")) printf("  end_why: %s\n", st.end_why);
    CHECK(st.mem_unreadable >= 5); CHECK_EQ(st.stopped, 1);
    CHECK_VERDICT(&st, MTV_ORANGE, "could not be read");
    memavail_mib(8192);
    mtp_free(&p);
}

/* ------------------------------------------------------------------ fix round 1 */

/* I2: EDAC fail-closed. A counter that cannot be read, a folder that vanished or a count below its baseline is "lost",
   never "no change"; more DIMMs than SRS watches are counted (total) */
static void t_edac_lost(void)
{
    fresh_root();
    mtest_edac e; memset(&e, 0, sizeof e);
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_label", "DIMM_B1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ce_count", "2\n");
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ue_count", "0\n");
    CHECK_EQ(mtest_edac_read(&e, 1), 0); CHECK_EQ(e.lost, 0); CHECK_EQ(e.total, 2); CHECK_EQ(e.n, 2);
    char p[600]; snprintf(p, sizeof p, "%s/sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", root);
    unlink(p);                                                             /* a counter that cannot be read */
    mtest_edac_read(&e, 0);
    CHECK_EQ(e.lost, 1); CHECK(strstr(e.why, "DIMM_A1") != NULL);
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    CHECK_EQ(mtest_edac_read(&e, 1), 0); CHECK_EQ(e.lost, 0);              /* a new baseline */
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ce_count", "1\n");      /* below its baseline (2): a reset counter */
    mtest_edac_read(&e, 0);
    CHECK_EQ(e.lost, 1); CHECK(strstr(e.why, "DIMM_B1") != NULL);
    wr("sys/devices/system/edac/mc/mc0/dimm1/dimm_ce_count", "2\n");
    CHECK_EQ(mtest_edac_read(&e, 1), 0); CHECK_EQ(e.lost, 0);
    snprintf(p, sizeof p, "%s/sys/devices/system/edac", root);
    rmtree(p);                                                             /* the whole folder vanished */
    CHECK_EQ(mtest_edac_read(&e, 0), 0);
    CHECK_EQ(e.lost, 1); CHECK_EQ(e.present, 1);
    fresh_root();                                                          /* 70 modules: MTEST_EDAC_MAX watched, the rest counted */
    for (int m = 0; m < 2; m++)
        for (int d = 0; d < 35; d++) {
            char q[200];
            snprintf(q, sizeof q, "sys/devices/system/edac/mc/mc%d/dimm%d/dimm_ce_count", m, d); wr(q, "0\n");
            snprintf(q, sizeof q, "sys/devices/system/edac/mc/mc%d/dimm%d/dimm_ue_count", m, d); wr(q, "0\n");
        }
    memset(&e, 0, sizeof e);
    mtest_edac_read(&e, 1);
    CHECK_EQ(e.n, MTEST_EDAC_MAX); CHECK_EQ(e.total, 70); CHECK_EQ(e.lost, 0);
    CHECK_EQ(mtest_edac_read(&e, 0), 0); CHECK_EQ(e.lost, 0);
}

/* I2 through the controller: a counter that becomes unreadable mid-run is orange with the reason, never green */
static void t_ctl_edac_unreadable(void)
{
    ctl_env();
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
    mtest_profile p; mtest_status st; char why[200], f[600];
    if (ctl_prof(&p, NULL, P_FADE(3) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 0);
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_hold, NULL, 15, &st));
    snprintf(f, sizeof f, "%s/sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", root);
    unlink(f);
    ctl_finish(&st, 20);
    CHECK_EQ(st.edac_lost, 1); CHECK_EQ(st.edac_rise, 0);
    CHECK_VERDICT(&st, MTV_ORANGE, "EDAC");
    CHECK_VERDICT(&st, MTV_ORANGE, "could not be read");
    mtp_free(&p);
}

/* I1: a cross-check verifier (worker 1) takes a SIGBUS on its peer's (worker 0's) area and leaves its job. It must not
   look hung: no "test stopped responding" follows the real reason, and the healthy worker 2 finishes its step */
static void t_ctl_peer_bus(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_MB", "30", 1);                                /* 3 workers x 10 MiB */
    setenv("SRS_TEST_MEMTEST_PEER_BUS", "1", 1);
    setenv("SRS_TEST_MEMTEST_BLOCK_DELAY_MS", "400", 1);                   /* the step outlasts the watchdog */
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "3", 1);
    mtest_profile p; mtest_status st;
    if (ctl_prof(&p, NULL, "[Step0]\nTest=random\nTime=100\nSeed=0x1E5F00001234\nCrossCheck=1\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(3, 1);
    double t0 = tnow();
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    CHECK(tnow() - t0 > 4.0);                                              /* longer than the watchdog */
    CHECK_EQ(st.hangs, 0); CHECK_EQ(st.sigbus, 1);
    CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK(strstr(st.row[0].why, "took a page") != NULL);
    if (!strstr(st.row[0].why, "took a page")) printf("  row why: %s\n", st.row[0].why);
    CHECK_EQ(log_count("stopped responding"), 0);
    CHECK_VERDICT(&st, MTV_RED, "took a page");
    unsetenv("SRS_TEST_MEMTEST_PEER_BUS"); unsetenv("SRS_TEST_MEMTEST_BLOCK_DELAY_MS"); unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    mtp_free(&p);
}

/* I1 (b): a hang in a step that already failed adds to the row's reason, never replaces it */
static void t_ctl_hang_keeps_reason(void)
{
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "hang:random", 1);
    setenv("SRS_TEST_MEMTEST_WATCHDOG", "4", 1);
    mtest_profile p; mtest_status st; char why[200];
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    int zero = 0;
    if (mtest_start(&p, &o, why, sizeof why)) { printf("  refused: %s\n", why); fails++; mtp_free(&p); return; }
    CHECK(ctl_until(p_in_step0, &zero, 15, &st));
    char *umc = fixture("memtest-umc.txt");
    put_file(ctl_kmsg, umc, "a");                                          /* the step fails first, then hangs */
    free(umc);
    ctl_finish(&st, 20);
    CHECK_EQ(st.hangs, 1); CHECK(st.mce[MCE_C_MEM] > 0);
    CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK(strstr(st.row[0].why, "memory controller") != NULL);
    CHECK(strstr(st.row[0].why, "stopped responding") != NULL);
    if (!strstr(st.row[0].why, "memory controller")) printf("  row why: %s\n", st.row[0].why);
    CHECK_VERDICT(&st, MTV_RED, "memory controller");
    unsetenv("SRS_TEST_MEMTEST_FAULT"); unsetenv("SRS_TEST_MEMTEST_WATCHDOG");
    mtp_free(&p);
}


/* ======================================================================
 * Task 8: the run record, Resume, the report
 * ====================================================================== */
/* chain D's note (IR-13): a strong definition for the weak reference in memtest.c. Mode 0 = no note, ever; mode 1 = the note
   for the first 2 s after stub_t0, then "" (the live session ended during the run) */
static volatile int stub_note_mode;
static double stub_t0;
#define STUB_NOTE "live CPU settings in effect: core 3 CO -28, PPT 120 W"
const char *ctune_live_note(void)
{
    if (stub_note_mode == 1 && tnow() - stub_t0 < 2.0) return STUB_NOTE;
    return "";
}

static char rec_file[700];
static const char *rec_path(void)
{
    snprintf(rec_file, sizeof rec_file, "%s/srs/memtest-run.json", getenv("XDG_STATE_HOME"));
    return rec_file;
}
/* set one string field of the record on disk ("key":"...") */
static void rec_set_str(const char *key, const char *val)
{
    char pat[64], *t = slurp(rec_path()), *p, *q, *out;
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    p = t ? strstr(t, pat) : NULL;
    q = p ? strchr(p + strlen(pat), '"') : NULL;
    if (q && (out = malloc(strlen(t) + strlen(val) + 1))) {
        size_t a = (size_t)(p - t) + strlen(pat);
        memcpy(out, t, a); strcpy(out + a, val); strcat(out, q);
        put_file(rec_path(), out, "w");
        free(out);
    } else { printf("  rec_set_str: no \"%s\" in the record\n", key); fails++; }
    free(t);
}
static void rec_set_num(const char *key, const char *val)
{
    char pat[64], *t = slurp(rec_path()), *p, *out;
    snprintf(pat, sizeof pat, "\"%s\":", key);
    p = t ? strstr(t, pat) : NULL;
    if (p && (out = malloc(strlen(t) + strlen(val) + 1))) {
        size_t a = (size_t)(p - t) + strlen(pat), l = strspn(p + strlen(pat), "-0123456789");
        memcpy(out, t, a); strcpy(out + a, val); strcat(out, p + strlen(pat) + l);
        put_file(rec_path(), out, "w");
        free(out);
    } else { printf("  rec_set_num: no \"%s\" in the record\n", key); fails++; }
    free(t);
}
/* the record's boot_id made another one: as after a restart of the PC (A's rr_boot_ident hook only knows none / btime, L4) */
static void other_boot(void) { rec_set_str("boot_id", "00000000-0000-0000-0000-000000000000"); }

static int pid_gone(int pid)
{
    for (int i = 0; i < 400; i++) {
        char p[64], l[512]; FILE *f;
        if (kill(pid, 0)) return 1;
        snprintf(p, sizeof p, "/proc/%d/stat", pid);
        if (!(f = fopen(p, "r"))) return 1;
        const char *r = fgets(l, sizeof l, f) ? strrchr(l, ')') : NULL;
        fclose(f);
        if (r && r[1] == ' ' && r[2] == 'Z') return 1;
        nap_ms(10);
    }
    return 0;
}

/* A child that starts the run (or Resumes it) and ends like a SRS that was closed without Stop: _exit(0) at the moment the
   run is in a refresh hold of row at_seq (at_phase 1) or in the late wait (at_phase 2). Its engine ends by itself
   (PR_SET_PDEATHSIG). 1 = it got there; the engine is checked to be gone */
static int crash_child(const mtest_profile *p, const mtest_opts *o, int resume, int at_seq, int at_phase)
{
    int pf[2], status = 0, epid = 0;
    if (pipe(pf)) return 0;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        char why[300]; mtest_status st;
        close(pf[0]);
        if (resume ? mtest_resume(why, sizeof why) : mtest_start(p, o, why, sizeof why)) { printf("  child: %s\n", why); fflush(stdout); _exit(3); }
        double t0 = tnow(); int ep = 0;
        for (;;) {
            mtest_tick(&st);
            int e = mtest_engine_pid(); if (e > 0) ep = e;
            if (at_phase == 3 && st.phase == 1 && st.cur_seq == at_seq && st.errors > 0) nap_ms(150);   // the record of the first error is on the disk
            if ((at_phase == 1 && st.phase == 1 && st.cur_seq == at_seq && st.hold_left_s > 0) || (at_phase == 2 && st.phase == 2) ||
                (at_phase == 3 && st.phase == 1 && st.cur_seq == at_seq && st.errors > 0)) {
                if (write(pf[1], &ep, sizeof ep) != (ssize_t)sizeof ep) _exit(5);
                _exit(0);
            }
            if (tnow() - t0 > 60 || !st.running) _exit(4);
            nap_ms(10);
        }
    }
    close(pf[1]);
    if (read(pf[0], &epid, sizeof epid) != (ssize_t)sizeof epid) epid = 0;
    close(pf[0]);
    waitpid(pid, &status, 0);
    int ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (epid > 0) CHECK(pid_gone(epid));
    return ok;
}

#define P_REC4(w) "[Step0]\nTest=own-address\nTime=100\n[Step1]\nTest=march\nTime=100\n[Step2]\nTest=fade\nTime=100\nWait=" #w \
                  "\nPattern=0x5555555555555555\n[Step3]\nTest=own-address\nTime=100\nSequence=0,1,2,3\n"

/* the record of a run cut short in the hold of row 2 (own-address, march, FADE, own-address) */
static void (*cut_hook)(void);                                              // runs after ctl_env, before the run starts
static int cut_run(mtest_profile *p, int cycles, int skip_late)
{
    char head[80];
    ctl_env();
    if (cut_hook) cut_hook();
    snprintf(head, sizeof head, "Cycles=%d\nTime=1\nWorkers=0", cycles);
    if (ctl_prof(p, head, P_REC4(4))) return 0;
    mtest_opts o = ctl_opts(2, skip_late);
    int ok = crash_child(p, &o, 0, 2, 1);
    CHECK(ok);
    return ok;
}

/* I-2: a Resume gives the warnings a Start gives for the same profile, options and PC (the same mtest_precheck). The
   "leaves only N MB" sizing warning cannot be reached here: test mode (needed for the made-up root) forces a made-up size,
   which skips it; t_size_more_than_auto pins that text, and both paths pass mtest_size's warnings through unchanged. */
static void t_rec_resume_precheck(void)
{
    mtest_profile p; char why[300], wa[16][200], wb[16][200];
    mtest_size_out sz;
    if (!cut_run(&p, 2, 1)) { mtp_free(&p); return; }
    other_boot();
    wr("sys/class/power_supply/BAT0/type", "Battery\n"); wr("sys/class/power_supply/BAT0/status", "Discharging\n");
    mtest_opts o = ctl_opts(2, 1);
    int a = mtest_precheck(&p, &o, &sz, wa, 16, why, sizeof why);
    int b = mtest_resume_precheck(wb, 16, why, sizeof why);
    CHECK(a >= 1); CHECK_EQ(a, b);
    for (int i = 0; i < a && i < b; i++) CHECK(!strcmp(wa[i], wb[i]));
    int bat = 0;
    for (int i = 0; i < b; i++) if (strstr(wb[i], "battery")) bat = 1;
    CHECK(bat);
    mtp_free(&p);
}

static void t_rec_crash(void)
{
    mtest_profile p, rp; mtest_status st; char why[300]; int crashed = -1;
    if (!cut_run(&p, 2, 1)) { mtp_free(&p); return; }
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED); CHECK_EQ(crashed, 1);   /* same boot, lock free */
    other_boot();
    CHECK_EQ(mtest_record_get(&st, &rp, &crashed), 1);
    CHECK_EQ(st.rec_kind, MT_REC_CRASH); CHECK_EQ(crashed, 1);
    CHECK(strstr(st.status, "probably a crash") && strstr(st.status, "step 3") != NULL);
    CHECK_EQ(st.row[2].state, MTR_CRASH); CHECK(!strcmp(st.row[2].why, "PC restarted during this test"));
    CHECK_VERDICT(&st, MTV_RED, "PC restarted during this test");           /* a record read as a finished run: red, never a pass */
    CHECK_EQ(rp.hash, p.hash); CHECK_EQ(rp.nseq, 4); mtp_free(&rp);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    if (!why[0]) { }
    ctl_finish(&st, 90);
    CHECK_EQ(st.errors, 0); CHECK_EQ(st.resumed, 1);
    CHECK_EQ(st.row[0].state, MTR_DONE); CHECK_EQ(st.row[1].state, MTR_DONE);   /* earlier results kept, not run again in cycle 1 */
    CHECK_EQ(st.row[2].state, MTR_CRASH); CHECK(!strcmp(st.row[2].why, "PC restarted during this test"));   /* red for good: cycle 2 ran it again */
    CHECK_EQ(st.row[3].state, MTR_DONE);                                    /* the run went on with the next entry */
    CHECK_EQ(st.cycle, 2);
    CHECK_VERDICT(&st, MTV_RED, "PC restarted during this test");           /* RED even with 0 errors */
    CHECK_EQ(log_count("Step 0 Own address, cycle 1"), 0);                  /* rows 0 and 1 of cycle 1 did not run again */
    CHECK_EQ(log_count("Step 0 Own address, cycle 2"), 1);
    CHECK_EQ(log_count("Step 3 Own address, cycle 1"), 1);
    char *r = record_text();
    CHECK(r && strstr(r, "\"state\":\"done\"") && strstr(r, "\"resumed\":1")); free(r);
    mtp_free(&p);
}

static void t_rec_aborted_twice(void)
{
    mtest_profile p; mtest_status st; char why[300]; int crashed = -1;
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);
    CHECK(strstr(st.status, "SRS ended while") && strstr(st.status, "without Stop being pressed") && strstr(st.status, "step 3") && !strstr(st.status, "probably a crash"));
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 1, 2, 1));                                    /* Resume; the same row aborts again */
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);                             /* the second abort on that row */
    ctl_finish(&st, 60);
    CHECK_EQ(st.row[2].state, MTR_FAIL); CHECK_EQ(st.row[2].aborts, 2);
    CHECK(!strcmp(st.row[2].why, "SRS itself stopped twice during this test"));
    CHECK_EQ(st.row[3].state, MTR_DONE); CHECK_EQ(st.errors, 0);
    CHECK_VERDICT(&st, MTV_RED, "SRS itself stopped twice during this test");
    mtp_free(&p);
}

static void t_rec_aborted_once_orange(void)
{
    mtest_profile p; mtest_status st; char why[300];
    if (!cut_run(&p, 1, 0)) { mtp_free(&p); return; }                       /* the full late wait: nothing else makes this orange */
    CHECK_EQ(mtest_resume(why, sizeof why), 0);                             /* the row runs again, as a whole */
    ctl_finish(&st, 60);
    CHECK_EQ(st.row[2].state, MTR_DONE); CHECK_EQ(st.row[2].aborts, 1);
    CHECK_EQ(log_count("Step 2 Refresh hold, cycle 1: done"), 1);
    char vs[400]; int v = verdict(&st, vs, sizeof vs);
    CHECK_EQ(v, MTV_ORANGE);                                                /* never green: SRS ended during a step */
    CHECK(strstr(vs, "ran again after SRS ended during it") != NULL);
    mtp_free(&p);
}

static void t_rec_unsure(void)
{
    mtest_profile p; mtest_status st; char why[300]; int crashed = -1;
    setenv("SRS_TEST_CYCLER_BOOT", "btime", 1);                             /* no boot_id: only the boot time identifies the boot */
    if (!cut_run(&p, 1, 1)) { unsetenv("SRS_TEST_CYCLER_BOOT"); mtp_free(&p); return; }
    rec_set_str("btime", "1");                                              /* another boot time: the clock may have been stepped */
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1);
    CHECK_EQ(st.rec_kind, MT_REC_UNSURE); CHECK_EQ(crashed, 1);
    CHECK(strstr(st.status, "can't tell whether the PC restarted") != NULL);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);                             /* handled as ABORTED: that row runs again */
    ctl_finish(&st, 60);
    CHECK_EQ(st.row[2].state, MTR_DONE); CHECK_EQ(st.row[2].aborts, 1); CHECK_EQ(st.row[2].unsure, 1);
    CHECK_VERDICT(&st, MTV_ORANGE, "can't tell whether the PC restarted");
    unsetenv("SRS_TEST_CYCLER_BOOT");
    mtp_free(&p);
}

static void t_rec_live(void)
{
    mtest_profile p; mtest_status st; char why[300]; int crashed = -1;
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
    int holder = hold_lock("memtest.lock");                                 /* another SRS window holds the run lock */
    CHECK(holder > 0);
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1);
    CHECK_EQ(st.rec_kind, MT_REC_LIVE); CHECK_EQ(crashed, 0);
    CHECK(strstr(st.status, "running in another SRS window") != NULL);
    CHECK_EQ(mtest_verdict(&st, why, sizeof why), MTV_NONE);                // never a pass for a run that is going
    CHECK_EQ(mtest_resume(why, sizeof why), -1);
    CHECK(strstr(why, "running in another SRS window") != NULL);
    drop_lock(holder);
    CHECK_EQ(mtest_record_get(&st, NULL, &crashed), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);   /* the owner is gone: Resume works again */
    mtest_record_clear();
    CHECK(!record_exists());
    mtp_free(&p);
}

static void t_rec_untied(void)
{
    mtest_profile p; mtest_status st; char why[300];
    ctl_env();
    if (ctl_prof(&p, NULL, P_REC4(4))) return;
    mtest_opts o = ctl_opts(2, 0);                                          /* the full late wait (2 s): the child ends in it */
    CHECK(crash_child(&p, &o, 0, 0, 2));
    other_boot();
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK_EQ(st.crashes_untied, 1); CHECK_EQ(st.errors, 0);
    for (int i = 0; i < 4; i++) CHECK_EQ(st.row[i].state, MTR_DONE);        /* every step had run: nothing to blame */
    CHECK_VERDICT(&st, MTV_ORANGE, "went down outside a test step");        /* orange at best, never green */
    CHECK_EQ(log_count("done,"), 0);                                        /* no step ran again: only the late wait was left */
    mtp_free(&p);
}

static void t_rec_profile_changed(void)
{
    mtest_profile p, q, rp; mtest_status st; char why[300], f[700], *orig;
    ctl_env();
    snprintf(f, sizeof f, "%s/prof.srsmt", root);
    put_file(f, "[Profile]\nFormat=srs-memtest-1\nName=File profile\nCycles=1\nTime=1\nWorkers=0\nSequence=0,1,2,3\n\n"
                "[Step0]\nTest=own-address\nTime=100\n[Step1]\nTest=march\nTime=100\n[Step2]\nTest=fade\nTime=100\nWait=4\n"
                "Pattern=0x5555555555555555\n[Step3]\nTest=own-address\nTime=100\n", "w");
    orig = slurp(f);
    if (mtp_load(f, &p, why, sizeof why)) { printf("  %s\n", why); fails++; free(orig); return; }
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 2, 1));
    put_file(f, "; the owner edited this file after the run began\n", "a");   /* changed */
    CHECK_EQ(mtest_record_get(&st, &rp, NULL), 1);
    CHECK_EQ(rp.hash, p.hash); CHECK_EQ(rp.textlen, p.textlen); CHECK(!memcmp(rp.text, orig, rp.textlen));   /* the embedded copy is the original */
    mtp_free(&rp);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    CHECK_EQ(mtest_tick(&st), 1);
    CHECK(strstr(st.profile_note, "changed") != NULL && strstr(st.profile_note, "copy saved with the run is used") != NULL);
    CHECK(!strcmp(st.profile_name, "File profile"));
    mtest_stop(); mtest_tick(&st);
    mtp_free(&p);
    put_file(f, orig, "w");                                                 /* again, now the file goes away */
    if (mtp_load(f, &q, why, sizeof why)) { fails++; free(orig); return; }
    ctl_env();
    CHECK(crash_child(&q, &o, 0, 2, 1));
    unlink(f);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    CHECK_EQ(mtest_tick(&st), 1);
    CHECK(strstr(st.profile_note, "missing") != NULL);
    mtest_stop(); mtest_tick(&st);
    mtp_free(&q); free(orig);
}

static int p_resume_line(const mtest_status *s, void *a) { (void)a; return s->resume_line[0] != 0; }
static void t_rec_smaller_size(void)
{
    mtest_profile p; mtest_status st; char why[300];
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }                       /* 32 MB at the start */
    setenv("SRS_TEST_MEMTEST_MB", "16", 1);                                 /* 16 MB now */
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    CHECK(ctl_until(p_resume_line, NULL, 30, &st));
    CHECK(!strncmp(st.resume_line, "continued with", 14));
    CHECK(strstr(st.resume_line, "(the run started with 32 MB)") != NULL);
    CHECK_EQ(st.start_mib, 32);
    mtest_stop(); mtest_tick(&st);
    CHECK_EQ(mtest_start(&p, &(mtest_opts){ .cycles = -1, .time_pct = -1, .workers = 2 }, why, sizeof why), 0);   /* a fresh start has no such line */
    mtest_tick(&st); CHECK_EQ(st.resume_line[0], 0);
    mtest_stop(); mtest_tick(&st);
    mtp_free(&p);
    setenv("SRS_TEST_MEMTEST_MB", "32", 1);
}

static void t_rec_refuse_changed(void)
{
    mtest_profile p; mtest_status st; char why[300], *orig;
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
    orig = slurp(rec_path());
    rec_set_str("engine", "9.9.9/1");
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "SRS was updated") != NULL);
    put_file(rec_path(), orig, "w");
    rec_set_num("ram_mib", "99999");
    wr("proc/meminfo", "MemTotal:       16384000 kB\nMemAvailable:    8388608 kB\n");   /* 16000 MB installed now */
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "installed memory changed") != NULL && strstr(why, "99999") != NULL);
    rec_set_num("ram_mib", "16000");                                        /* the same RAM, within a little */
    char *t1 = slurp(rec_path());
    CHECK(t1 != NULL);
    put_file(rec_path(), orig, "w");
    rec_set_str("cpu", "Some Other Processor (family 1, model 2, stepping 3)");
    wr("proc/cpuinfo", "processor\t: 0\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: AMD Made-Up 16-Core Processor\nstepping\t: 2\n");
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "processor changed") != NULL);
    put_file(rec_path(), orig, "w");
    rec_set_num("hash", "12345");                                           /* the embedded copy no longer matches its checksum */
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "damaged") != NULL);
    put_file(rec_path(), orig, "w");
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);   /* every refusal left the record and the lock alone */
    int fd = rr_lock_take("memtest.lock"); CHECK(fd >= 0); if (fd >= 0) close(fd);
    CHECK_EQ(mtest_start(&p, &(mtest_opts){ .cycles = -1, .time_pct = -1, .workers = 2 }, why, sizeof why), 0);   /* and a start still works */
    mtest_stop(); mtest_tick(&st);
    free(t1); free(orig);
    mtp_free(&p);
    unlink("/dev/null/never");
}

static void t_rec_edac_baseline(void)
{
    mtest_profile p; mtest_status st; char why[300];
    ctl_env();
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
    if (ctl_prof(&p, NULL, P_REC4(4))) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 2, 1));
    char *r = record_text();
    CHECK(r && strstr(r, "DIMM_A1") && strstr(r, "\"ce0\":0")); free(r);   /* the baseline is in the record */
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "4\n");        /* a corrected error while SRS was down (same boot) */
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK_EQ(st.edac_rise, 1);
    CHECK_EQ(st.gap_edac, 0);                                               // the same boot: the baseline carried over, nothing unwatched
    CHECK_VERDICT(&st, MTV_RED, "DIMM_A1 corrected 0 -> 4");                // counted from the run's own baseline
    mtp_free(&p);
}

static void t_rec_timings_changed(void)
{
    mtest_profile p; mtest_status st; char why[300], f[700];
    if (geteuid() == 0) { printf("skip (root: so_root_file may collect root data)\n"); return; }
    ctl_env();
    snprintf(f, sizeof f, "%s/home/.cache/srs/root", eng_dir); { char c[800]; snprintf(c, sizeof c, "mkdir -p %s", f); if (system(c)) return; }
    snprintf(f, sizeof f, "%s/home/.cache/srs/root/umc.txt", eng_dir);
    put_file(f, "ch0 0x50000 00000000\nch0 0x50008 00000001\nch0 0x50200 00050bb8\nch0 0x50204 2626601e\nch0 0x50208 00260092\n"
                "ch0 0x50260 01e00230\nch0 0x50DF0 0001fd08\n", "w");
    if (ctl_prof(&p, NULL, P_REC4(4))) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 2, 1));
    put_file(f, "ch0 0x50000 00000000\nch0 0x50008 00000001\nch0 0x50200 00050bb8\nch0 0x50204 2626601e\nch0 0x50208 00260092\n"
                "ch0 0x50260 01e001f4\nch0 0x50DF0 0001fd08\n", "w");   /* tRFC 560 -> 500 */
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK(strstr(st.timings_changed, "timings changed since the run began: tRFC 560 -> 500") != NULL);
    CHECK(strstr(st.timings, "tRFC 560") != NULL);                          /* the timings as read at the start stay */
    mtp_free(&p);
}

/* the profile text is escaped and decoded byte for byte: CRLF, quotes, a tab, a control byte, a backslash */
static void t_rec_json_roundtrip(void)
{
    mtest_profile p, rp; mtest_status st; char why[300];
    ctl_env();
    const char *t = "[Profile]\r\nFormat=srs-memtest-1\r\nName=Quote \"x\" and back\\slash\r\nCycles=1\r\nTime=1\r\nWorkers=0\r\n"
                    "; a comment with a tab\there, a bell \x07 and a \"quoted\" word \\n not a newline\r\n"
                    "Sequence=0\r\n[Step0]\r\nTest=own-address\r\nTime=100\r\n";
    if (mtp_parse_srs(t, strlen(t), "test", &p, why, sizeof why)) { printf("  parse: %s\n", why); fails++; return; }
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    CHECK_EQ(mtest_record_get(&st, &rp, NULL), 1);
    CHECK_EQ(rp.textlen, strlen(t)); CHECK(rp.text && !memcmp(rp.text, t, strlen(t))); CHECK_EQ(rp.hash, p.hash);   // byte for byte
    CHECK(!strcmp(rp.name, p.name) && !strcmp(st.profile_name, p.name));    // quotes and backslash in a name survive too
    mtp_free(&rp);
    mtp_free(&p);
}

/* the pure plan, over 200 random crash / abort / resume sequences: the run that follows never reads cleaner than it was */
static unsigned long long prng(unsigned long long *x) { *x ^= *x << 13; *x ^= *x >> 7; *x ^= *x << 17; return *x; }
static void t_rec_never_green_after_crash(void)
{
    unsigned long long rs = 0x9E3779B97F4A7C15ULL;
    static mtest_status st;
    int greens_seen = 0;
    for (int it = 0; it < 200; it++) {
        memset(&st, 0, sizeof st);
        int nr = 1 + (int)(prng(&rs) % 6), cycles = 1 + (int)(prng(&rs) % 3), crashed = 0, untied = 0, aborted = 0, twice = 0;
        st.nrows = nr; st.cycles = cycles; st.errors_checked = 1; st.locked_mib = st.total_mib = 32; st.last_seq = -1; st.cur_seq = -1;
        for (int i = 0; i < nr; i++) { st.row[i].seq = i; st.row[i].step = i; st.row[i].test = MT_RANDOM; st.row[i].state = MTR_WAIT; }
        st.cycle = 1; st.phase = 1;
        int steps = 1 + (int)(prng(&rs) % 5);
        for (int k = 0; k < steps; k++) {
            int kind = MT_REC_CRASH + (int)(prng(&rs) % 3);                 /* CRASH, ABORTED, UNSURE */
            int where = (int)(prng(&rs) % 4);                               /* 0 setup, 1 a step, 2 between steps, 3 late wait */
            int row = (int)(prng(&rs) % (unsigned)nr);
            st.phase = where == 0 ? 0 : where == 3 ? 2 : 1;
            st.cur_seq = where == 1 ? row : -1;
            if (where == 3) { st.cycle = cycles; st.last_seq = nr - 1; }
            if (where == 1) { if (st.row[row].state != MTR_FAIL && st.row[row].state != MTR_CRASH) st.row[row].state = MTR_RUN; }
            if (where == 2) st.last_seq = row;
            int ab0 = where == 1 ? st.row[row].aborts : 0;
            int sc, sr, lo;
            CHECK_EQ(mtest_resume_plan(&st, kind, &sc, &sr, &lo), 0);
            if (where == 1 && kind == MT_REC_CRASH) crashed = 1;
            else if (where != 1 && kind == MT_REC_CRASH) untied = 1;
            else aborted = 1;
            if (where == 1 && kind != MT_REC_CRASH && ab0 + 1 >= 2) twice = 1;
            CHECK(sr >= 0 && sr <= nr && sc >= 0 && sc < cycles);
            if (where == 1 && kind == MT_REC_CRASH) CHECK_EQ(st.row[row].state, MTR_CRASH);
            /* the rest of the run, as the controller does it: every row it reaches is DONE unless FAIL or CRASH (sticky) */
            mtest_status end = st;
            for (int cy = sc; cy < cycles; cy++)
                for (int i = (cy == sc ? (lo ? nr : sr) : 0); i < nr; i++)
                    if (end.row[i].state != MTR_FAIL && end.row[i].state != MTR_CRASH) end.row[i].state = MTR_DONE;
            for (int i = 0; i < nr; i++) if (end.row[i].state == MTR_WAIT) end.row[i].state = MTR_DONE;   // (rows of an earlier part ran before)
            end.phase = 3; end.running = 0; end.cycle = cycles; end.cur_seq = -1;
            char vs[600]; int v = mtest_verdict(&end, vs, sizeof vs);
            if (crashed) { if (v != MTV_RED) { printf("  crashed but %d: %s\n", v, vs); } CHECK_EQ(v, MTV_RED); }
            if (twice) CHECK_EQ(v, MTV_RED);
            if (untied || aborted) CHECK(v != MTV_GREEN);
            if (v == MTV_GREEN) greens_seen++;
            st.row[row].state = st.row[row].state;                          // (the next interruption happens in the run that goes on)
            st.cycle = sc + 1; st.phase = 1; st.last_seq = sr - 1;
        }
    }
    CHECK_EQ(greens_seen, 0);                                               /* every sequence had at least one cut: none read as a pass */
    /* a CRASH row stays CRASH when the same plan is applied to a later interruption elsewhere */
    memset(&st, 0, sizeof st);
    st.nrows = 3; st.cycles = 1; st.cycle = 1; st.phase = 1; st.cur_seq = 1; st.last_seq = 0; st.errors_checked = 1;
    for (int i = 0; i < 3; i++) { st.row[i].seq = i; st.row[i].step = i; st.row[i].test = MT_RANDOM; st.row[i].state = i == 1 ? MTR_RUN : MTR_DONE; }
    int sc, sr, lo;
    mtest_resume_plan(&st, MT_REC_CRASH, &sc, &sr, &lo);
    CHECK_EQ(st.row[1].state, MTR_CRASH); CHECK_EQ(sr, 2); CHECK_EQ(sc, 0); CHECK_EQ(lo, 0);
    st.phase = 1; st.cur_seq = 2; st.row[2].state = MTR_RUN;
    mtest_resume_plan(&st, MT_REC_ABORTED, &sc, &sr, &lo);
    CHECK_EQ(st.row[1].state, MTR_CRASH); CHECK_EQ(st.row[2].state, MTR_WAIT); CHECK_EQ(st.row[2].aborts, 1); CHECK_EQ(sr, 2);
    CHECK_EQ(mtest_resume_plan(&st, MT_REC_DONE, &sc, &sr, &lo), -1);
}

static void t_rec_write_fail(void)
{
    mtest_profile p; mtest_status st; char why[300], d[700];
    if (geteuid() == 0) { printf("skip (root: a read-only folder does not stop root)\n"); return; }
    ctl_env();
    if (ctl_prof(&p, NULL, "[Step0]\nTest=fade\nTime=100\nWait=5\nPattern=0x5555555555555555\n[Step1]\nTest=own-address\nTime=100\nSequence=0,1\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK_EQ(mtest_start(&p, &o, why, sizeof why), 0);
    CHECK(ctl_until(p_in_hold, NULL, 30, &st));
    snprintf(d, sizeof d, "%s/srs", getenv("XDG_STATE_HOME"));
    CHECK_EQ(chmod(d, 0500), 0);                                            /* the state folder is read-only from here on */
    ctl_finish(&st, 60);
    chmod(d, 0700);
    CHECK_EQ(st.stopped, 1); CHECK(strstr(st.end_why, "run record could not be written") != NULL);
    CHECK_EQ(st.running, 0);
    CHECK_EQ(st.row[1].state, MTR_WAIT);                                    /* the run ended before the next step, not in it */
    CHECK_VERDICT(&st, MTV_ORANGE, "run record could not be written");
    char *r = record_text();
    CHECK(r && strstr(r, "\"state\":\"stopped\"") && strstr(r, "run record could not be written")); free(r);   // the final record: in place
    mtp_free(&p);
}

static void t_rec_bounded(void)
{
    mtest_profile p; mtest_status st;
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:0", 1);                 /* the same errors every cycle */
    setenv("SRS_TEST_MEMTEST_MB", "16", 1);
    if (ctl_prof(&p, "Cycles=150\nTime=1\nWorkers=0", "[Step0]\nTest=pattern\nTime=100\nPattern=0x5555555555555555\nSequence=0\n")) return;
    mtest_opts o = ctl_opts(1, 1);
    double t0 = tnow();
    if (ctl_run(&p, &o, &st, 280)) { mtp_free(&p); return; }
    printf("  150 cycles in %.1f s\n", tnow() - t0);
    CHECK_EQ(st.cycle, 150);
    long long k100[MTEST_CYCLES_KEPT + 5]; int n = mtest_cycle_errors(0, k100, MTEST_CYCLES_KEPT + 5);
    CHECK_EQ(n, MTEST_CYCLES_KEPT);
    long long per = n > 0 ? k100[0] : 0;
    CHECK(per > 0);
    for (int i = 0; i < n; i++) CHECK_EQ(k100[i], per);
    CHECK_EQ(st.errors, 150 * per); CHECK_EQ(st.row[0].errors, 150 * per);   // the totals count all 150 cycles
    long long r100[MTEST_CYCLES_KEPT + 5];
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1);                         // the record: cycles 51-150 only, totals for all
    CHECK_EQ(mtest_record_cycle_errors(0, r100, MTEST_CYCLES_KEPT + 5), MTEST_CYCLES_KEPT);
    for (int i = 0; i < MTEST_CYCLES_KEPT; i++) CHECK_EQ(r100[i], per);
    CHECK_EQ(st.errors, 150 * per); CHECK_EQ(st.cycle, 150);
    struct stat sb; CHECK_EQ(stat(rec_path(), &sb), 0); CHECK(sb.st_size < (1 << 20));
    char *r = record_text();
    int commas = 0; const char *c = r ? strstr(r, "\"cyc\":[") : NULL;
    for (; c && *c && *c != ']'; c++) commas += *c == ',';
    CHECK_EQ(commas, MTEST_CYCLES_KEPT - 1);                                // exactly 100 per-cycle numbers, not 150
    free(r);
    unsetenv("SRS_TEST_MEMTEST_FAULT"); setenv("SRS_TEST_MEMTEST_MB", "32", 1);
    mtp_free(&p);
}


/* One step = one job: a Resume restarts a cut step as a whole and never runs a finished step (or a part of one) again, so a
   fault that fires once per step (the burst: mf_begin_step) fires exactly once per step over the whole run */
static void t_rec_burst_once(void)
{
    mtest_profile p; mtest_status st; char why[300];
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:20", 1);
    if (ctl_prof(&p, NULL, "[Step0]\nTest=random\nTime=100\nSeed=0x1E5F0000AAAA\n[Step1]\nTest=fade\nTime=100\nWait=4\nPattern=0x5555555555555555\n"
                           "[Step2]\nTest=random\nTime=100\nSeed=0x1E5F0000BBBB\nSequence=0,1,2\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 1, 1));                                    /* cut in the hold of row 1, after row 0's burst */
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1);
    CHECK_EQ(st.rec_kind, MT_REC_ABORTED); CHECK_EQ(st.errors, 20); CHECK_EQ(st.row[0].errors, 20); CHECK_EQ(st.row[0].state, MTR_FAIL);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 90);
    CHECK_EQ(st.row[0].errors, 20);                                         // row 0 was not run again (a second burst would make 40)
    CHECK_EQ(st.row[1].errors, 0); CHECK_EQ(st.row[1].aborts, 1); CHECK_EQ(st.row[1].state, MTR_DONE);   // the cut step ran again, whole
    CHECK_EQ(st.row[2].errors, 20);                                         // and its own burst fired once
    CHECK_EQ(st.errors, 40);
    CHECK_EQ(log_count("Step 0 Random data, cycle 1"), 0);
    CHECK_EQ(log_count("Step 2 Random data, cycle 1: done, 20 errors"), 1);
    mtest_err e[64]; int ne = mtest_errors(e, 0, 64), s2 = 0;               // the 20 kept records of row 0 and the 20 new ones
    for (int i = 0; i < ne; i++) s2 += e[i].seq == 2;
    CHECK_EQ(ne, 40); CHECK_EQ(s2, 20);
    CHECK_VERDICT(&st, MTV_RED, "40 errors");
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
}

static char *saved_report(const mtest_status *st)
{
    char path[900];
    if (mtest_save_report(st, path, sizeof path)) { printf("  save_report failed\n"); fails++; return NULL; }
    char *t = NULL;
    FILE *f = fopen(path, "r");                                             // the report of 256 errors is well over slurp's 64 KB
    if (f) { t = calloc(1, 1 << 21); size_t n = t ? fread(t, 1, (1 << 21) - 1, f) : 0; if (t) t[n] = 0; fclose(f); }
    CHECK(strstr(path, "/.cache/srs/memtest-") != NULL && strstr(path, ".txt") != NULL);
    if (t && getenv("MEMTEST_UNIT_REPORT")) printf("%s\n", t);               // a debugging aid: the saved report
    return t;
}

static void t_report_contents(void)
{
    mtest_profile p; mtest_status st;
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:600", 1);
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    CHECK_EQ(st.errors, 600);
    char *t = saved_report(&st);
    if (t) {
        CHECK(strstr(t, "first 256 errors listed, 600 in total") != NULL);
        CHECK(strstr(t, "not shown (needs root)") != NULL);
        CHECK(strstr(t, "time at this offset") != NULL && strstr(t, "stored wrong (re-read wrong twice)") != NULL && strstr(t, "XOR 0x") != NULL);   // a burst flips memory itself
        CHECK(strstr(t, "0 -> 1") != NULL || strstr(t, "1 -> 0") != NULL);
        CHECK(strstr(t, "Which DIMM") && strstr(t, "Which bit position matches which chip") && strstr(t, "on-die ECC") &&
              strstr(t, "EDAC (ECC systems)"));                              // the 8.4 lines
        CHECK(strstr(t, "EDAC: not present (memory without ECC)") != NULL);
        CHECK(strstr(t, "Bit lanes") && strstr(t, "Errors per test") && strstr(t, "Errors per cycle") && strstr(t, "Errors per worker"));
        CHECK(strstr(t, "Verdict  FAIL - ") != NULL);
        CHECK(strstr(t, "Test profile") != NULL && strstr(t, SRS_VERSION) != NULL);
        char host[256] = "";
        if (!gethostname(host, sizeof host) && strlen(host) > 2) CHECK(strstr(t, host) == NULL);   // no hostname in a report
        free(t);
    }
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    /* the report of a record (a crash), not of a live run: its own errors, its verdict, its status */
    mtp_free(&p);
}

static void t_report_record(void)
{
    mtest_profile p; mtest_status st;
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
    other_boot();
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1);
    char *t = saved_report(&st);
    if (t) {
        CHECK(strstr(t, "Verdict  FAIL - ") != NULL && strstr(t, "PC restarted during this test") != NULL);
        CHECK(strstr(t, "probably a crash") != NULL && strstr(t, "CRASH") != NULL);
        CHECK(strstr(t, "No compare errors.") != NULL);
        free(t);
    }
    mtp_free(&p);
}

/* M9: "MemAvailable could not be read" is information (it says nothing about the RAM), not a reason a pass is less certain */
static void t_report_memavail_note(void)
{
    static mtest_status st;
    memset(&st, 0, sizeof st);
    st.phase = 3; st.nrows = 1; st.cycles = 1; st.cycle = 1; st.errors_checked = 1; st.locked_mib = st.total_mib = 32;
    st.row[0].state = MTR_DONE; st.row[0].test = MT_RANDOM; st.last_seq = 0; st.mem_unreadable = 2;
    snprintf(st.edac_line, sizeof st.edac_line, "EDAC: not present");
    ctl_env();
    char *t = saved_report(&st);
    if (t) {
        const char *l = strstr(t, "MemAvailable could not be read 2 times"), *h = strstr(t, "What makes this result less certain");
        CHECK(l != NULL); CHECK(h == NULL);
        free(t);
    }
}

/* an orange reason is printed under a green or red verdict too; LLC fallback is a note, not a recolouring */
static void t_report_notes(void)
{
    static mtest_status st;
    memset(&st, 0, sizeof st);
    st.phase = 3; st.nrows = 1; st.cycles = 1; st.cycle = 1; st.errors_checked = 1; st.llc_fallback = 1; st.edac_lost = 1; st.edac_unwatched = 3;
    st.log_lost = 1; st.locked_mib = st.total_mib = 32; st.row[0].state = MTR_DONE; st.row[0].test = MT_RANDOM; st.last_seq = 0;
    snprintf(st.edac_line, sizeof st.edac_line, "EDAC: could not be read during the run (x)");
    ctl_env();
    char *t = saved_report(&st);
    if (t) {
        {   const char *l = strstr(t, "The last-level cache size could not be read"), *h = strstr(t, "What makes this result less certain");
            CHECK(l != NULL); CHECK(!h || l < h);                           // printed as information, not as a reason that makes a pass less certain
        }
        CHECK(strstr(t, "MemAvailable could not be read") == NULL);
        CHECK(strstr(t, "ECC (EDAC) counts could not be read") != NULL);
        CHECK(strstr(t, "watched only some of the modules (3 not watched)") != NULL);
        CHECK(strstr(t, "kernel log overran") != NULL);
        CHECK(strstr(t, "Verdict  No errors found, but ") != NULL);
        free(t);
    }
    st.errors = 5; st.row[0].errors = 5; st.row[0].state = MTR_FAIL; st.read_errs = 5;
    t = saved_report(&st);
    if (t) { CHECK(strstr(t, "kernel log overran") != NULL); CHECK(strstr(t, "Verdict  FAIL - ") != NULL); free(t); }   // red keeps the reasons
}

/* 4.0 chain D, Task 16 fix: the green suffix only for live settings; an "unknown" note (or none) never gets it */
static void t_verdict_live_kinds(void)
{
    mtest_status s = vt_green();
    char vs[400];
    snprintf(s.live_note, sizeof s.live_note, "%s", STUB_NOTE);
    CHECK_EQ(mtest_verdict(&s, vs, sizeof vs), MTV_GREEN); CHECK(!strcmp(vs, "PASS - 3 cycles, 0 errors with the live CPU settings"));
    snprintf(s.live_note, sizeof s.live_note, "live CPU settings changed during the run: at the start core 3 CO -28; at the end none");
    CHECK_EQ(mtest_verdict(&s, vs, sizeof vs), MTV_GREEN); CHECK(!strcmp(vs, "PASS - 3 cycles, 0 errors with the live CPU settings"));
    snprintf(s.live_note, sizeof s.live_note, "CPU settings: unknown (SRS could not read the service: no answer)");
    CHECK_EQ(mtest_verdict(&s, vs, sizeof vs), MTV_GREEN); CHECK(!strcmp(vs, "PASS - 3 cycles, 0 errors"));   // the note line is still printed by the report (so_kv), no suffix
    s.live_note[0] = 0;
    CHECK_EQ(mtest_verdict(&s, vs, sizeof vs), MTV_GREEN); CHECK(!strcmp(vs, "PASS - 3 cycles, 0 errors"));
}

static void t_report_live_note(void)
{
    mtest_profile p; mtest_status st; char vs[400];
    ctl_env();
    if (ctl_prof(&p, NULL, P_FADE(6) "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 0);                                          // the full late wait: skipping it is orange
    int locked = can_lock(32);
    stub_note_mode = 1; stub_t0 = tnow();                                   /* the note for 2 s, then "": the session ended mid-run */
    if (ctl_run(&p, &o, &st, 60)) { stub_note_mode = 0; mtp_free(&p); return; }
    CHECK(!strcmp(st.live_note, STUB_NOTE));                                // the last non-empty value is kept
    int v = verdict(&st, vs, sizeof vs);
    if (locked) { CHECK_EQ(v, MTV_GREEN); CHECK(!strcmp(vs, "PASS - 1 cycle, 0 errors with the live CPU settings")); }
    else { CHECK_EQ(v, MTV_ORANGE); CHECK(strstr(vs, "live CPU settings") == NULL); }   // orange and red sentences are unchanged
    char *t = saved_report(&st);
    if (t) {
        int k = 0;
        for (const char *q = t; (q = strstr(q, STUB_NOTE)); q += 10) k++;
        CHECK_EQ(k, 1);                                                     // the line, exactly once
        if (locked) CHECK(strstr(t, "Verdict  PASS - 1 cycle, 0 errors with the live CPU settings") != NULL);
        free(t);
    }
    char *r = record_text();
    CHECK(r && strstr(r, "\"live_note\":\"" STUB_NOTE "\"")); free(r);      // in the record
    mtp_free(&p);
    /* and across a Resume */
    stub_t0 = tnow();                                                       // the child samples the note as it starts
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); stub_note_mode = 0; return; }
    stub_note_mode = 0;
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK(!strcmp(st.live_note, STUB_NOTE));
    char why[300];
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    CHECK_EQ(mtest_tick(&st), 1); CHECK(!strcmp(st.live_note, STUB_NOTE));  // kept: the stub says "" now
    mtest_stop(); mtest_tick(&st);
    mtp_free(&p);
    /* with no note at all: no "live CPU settings" text anywhere, the green sentence is the plain one */
    ctl_env();
    if (ctl_prof(&p, NULL, P_FADE(1) "Sequence=0\n")) return;
    stub_note_mode = 0;
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    CHECK_EQ(st.live_note[0], 0);
    v = verdict(&st, vs, sizeof vs);
    if (locked) { CHECK_EQ(v, MTV_GREEN); CHECK(!strcmp(vs, "PASS - 1 cycle, 0 errors")); }
    t = saved_report(&st);
    if (t) { CHECK(strstr(t, "live CPU settings") == NULL); free(t); }
    mtp_free(&p);
}

static void t_rec_dimm_count(void)
{
    fresh_root();
    CHECK_EQ(mtest_dimm_count(), -1);
    wr("sys/class/hwmon/hwmon0/name", "spd5118\n"); wr("sys/class/hwmon/hwmon1/name", "k10temp\n"); wr("sys/class/hwmon/hwmon2/name", "spd5118\n");
    CHECK_EQ(mtest_dimm_count(), 2);
}


/* ======================================================================
 * Task 8 fix round 1
 * ====================================================================== */
static long long rec_num_of(const char *key)
{
    char pat[64], *t = slurp(rec_path()), *p; long long v = -1;
    snprintf(pat, sizeof pat, "\"%s\":", key);
    p = t ? strstr(t, pat) : NULL;
    if (p) v = atoll(p + strlen(pat));
    free(t);
    return v;
}
static char *big_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "r"); if (!f) return NULL;
    char *b = calloc(1, 1 << 22); size_t k = fread(b, 1, (1 << 22) - 1, f); fclose(f); b[k] = 0; if (n) *n = k; return b;
}

/* I-1: every orange reason is printed under a red verdict too */
static void t_report_orange_under_red(void)
{
    static mtest_status st;
    ctl_env();
    for (int v = 0; v < 4; v++) {
        memset(&st, 0, sizeof st);
        st.phase = 3; st.nrows = 2; st.cycles = 3; st.cycle = 1; st.errors_checked = 1; st.locked_mib = st.total_mib = 32; st.last_seq = 0;
        st.errors = 5; st.read_errs = 5; st.row[0].state = MTR_FAIL; st.row[0].errors = 5; st.row[0].test = MT_RANDOM; st.row[1].test = MT_RANDOM; st.row[1].state = MTR_DONE;
        const char *want;
        if (v == 0) { st.stopped = 1; snprintf(st.end_why, sizeof st.end_why, "stopped to protect the desktop (MemAvailable below 512 MB)"); want = "stopped to protect the desktop"; }
        else if (v == 1) { st.oom_killed = 1; st.end_why[0] = 0; st.stopped = 1; want = "out-of-memory killer ended the test"; }
        else if (v == 2) { st.row[1].state = MTR_WAIT; want = "Not every step ran"; }
        else { want = "cycles finished"; }
        char *t = saved_report(&st);
        if (!t) continue;
        char vs[600]; int rv = mtest_verdict(&st, vs, sizeof vs);
        CHECK_EQ(rv, MTV_RED);
        if (!strstr(t, want)) { printf("  case %d: report lacks \"%s\"\n", v, want); fails++; }
        free(t);
    }
}

/* I-2: a record cut anywhere never reads cleaner than the original (and the reviewer's mutation sweep never crashes) */
static void t_rec_truncation_sweep(void)
{
    mtest_profile p; mtest_status st; size_t n = 0;
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:20", 1);
    if (ctl_prof(&p, NULL, P_ONE_RANDOM "Sequence=0\n")) return;
    mtest_opts o = ctl_opts(2, 1);
    if (ctl_run(&p, &o, &st, 60)) { mtp_free(&p); return; }
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    char *orig = big_file(rec_path(), &n);
    CHECK(orig != NULL && n > 1000);
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(mtest_verdict(&st, NULL, 0), MTV_RED);
    int bad = 0, loaded = 0;
    for (size_t cut = 0; orig && cut < n; cut++) {                          // every byte (the full record minus its newline reads the same: well formed)
        char *t = malloc(cut + 1); memcpy(t, orig, cut); t[cut] = 0;
        put_file(rec_path(), t, "w"); free(t);
        mtest_status c;
        if (!mtest_record_get(&c, NULL, NULL)) continue;
        loaded++;
        if (c.rec_kind == MT_REC_DAMAGED || c.rec_kind == MT_REC_FOREIGN) continue;
        if (mtest_verdict(&c, NULL, 0) != MTV_RED) { if (bad++ < 5) printf("  cut at %zu of %zu reads %d\n", cut, n, mtest_verdict(&c, NULL, 0)); }
        if (cut % 97 == 0) { char path[900]; mtest_save_report(&c, path, sizeof path); }
    }
    CHECK_EQ(bad, 0);
    CHECK(loaded > 100);                                                    // damaged cuts are shown as damaged, not skipped
    unsigned long long x = 0x1234567ULL;
    for (int it = 0; orig && it < 1500; it++) {                             // random byte mutations: no crash, no sanitizer report
        char *t = malloc(n + 1); memcpy(t, orig, n); t[n] = 0;
        for (int k = 0; k < 1 + (int)(prng(&x) % 3); k++) t[prng(&x) % n] = (char)(prng(&x) & 0xff);
        put_file(rec_path(), t, "w"); free(t);
        mtest_status c; mtest_profile pp;
        if (mtest_record_get(&c, &pp, NULL)) { if (it % 10 == 0) { char path[900]; mtest_save_report(&c, path, sizeof path); } mtp_free(&pp); }
    }
    put_file(rec_path(), orig, "w"); free(orig);
    mtp_free(&p);
}

/* I-3: the unreadable-MemAvailable count survives a Resume */
static void t_rec_mem_unreadable_resume(void)
{
    mtest_profile p; mtest_status st; char why[300];
    if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
    rec_set_num("mem_unreadable", "7");
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    double t0 = tnow();
    while (tnow() - t0 < 2.5) { mtest_tick(&st); nap_ms(20); }              // past the first 1 s samples
    CHECK_EQ(st.mem_unreadable, 7);
    mtest_stop(); mtest_tick(&st);
    mtp_free(&p);
}

static void hook_machine(void) { wr("etc/machine-id", "aaaabbbbccccddddeeeeffff00001111\n"); }
/* I-4: another PC's (or user's) record is not shown as this PC's, and is never resumed */
static void t_rec_foreign(void)
{
    mtest_profile p; mtest_status st; char why[300];
    cut_hook = hook_machine;
    int ok = cut_run(&p, 1, 1);
    cut_hook = NULL;
    if (!ok) { mtp_free(&p); return; }
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);   // the same PC: as before
    wr("etc/machine-id", "99990000999900009999000099990000\n");             // the state folder now lies on another PC
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(st.rec_kind, MT_REC_FOREIGN);
    CHECK(strstr(st.status, "another PC or user") != NULL);
    CHECK(mtest_verdict(&st, why, sizeof why) == MTV_NONE);
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "another PC or user") != NULL);
    char *t = saved_report(&st);
    if (t) { CHECK(strstr(t, "Verdict  PASS") == NULL); free(t); }
    wr("etc/machine-id", "aaaabbbbccccddddeeeeffff00001111\n");
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(st.rec_kind, MT_REC_ABORTED);
    if (geteuid() != 4242) { rec_set_num("uid", "4242"); CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1); CHECK_EQ(st.rec_kind, MT_REC_FOREIGN); }   // another user
    CHECK_EQ(mtest_resume(why, sizeof why), -1);
    mtp_free(&p);
}

/* I-5: a same-boot Resume reads the kernel log for the time SRS was down */
static char gap_file[700];
static void put_gap(long long first_ts, long long mce_ts)
{
    char *u = fixture("memtest-umc.txt"), *out = calloc(1, 1 << 16), *l, *save = NULL;
    char line[2000];
    snprintf(out, 1 << 16, "6,1,%lld,-;old line\n", first_ts);
    long long k = 0;
    for (l = strtok_r(u, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char *a, *b; if (*l == '#') continue;
        a = strchr(l, ','); b = a ? strchr(a + 1, ',') : NULL; char *c = b ? strchr(b + 1, ',') : NULL;
        if (!c) continue;
        snprintf(line, sizeof line, "%.*s,%lld%s\n", (int)(b - l), l, mce_ts + k++, c);
        strncat(out, line, (1 << 16) - strlen(out) - 1);
    }
    put_file(gap_file, out, "w"); free(u); free(out);
}
static void t_rec_gap_kernel(void)
{
    mtest_profile p; mtest_status st; char why[300];
    for (int c = 0; c < 4; c++) {
        if (!cut_run(&p, 1, 1)) { mtp_free(&p); return; }
        long long K = rec_num_of("kern_us");
        CHECK(K > 0);
        snprintf(gap_file, sizeof gap_file, "%s/gap-kmsg", root);
        if (c == 0) put_gap(1000, K + 3000000);                             // the log reaches back; a memory-controller error while SRS was down
        else if (c == 1) { char nl[100]; snprintf(nl, sizeof nl, "6,1,%lld,-;a newer line\n", K + 5000000); put_file(gap_file, nl, "w"); }   // the oldest line is newer than the record: the ring wrapped
        else if (c == 2) put_file(gap_file, "6,1,1000,-;old line\n", "w"); // reaches back, nothing in the gap
        else snprintf(gap_file, sizeof gap_file, "%s/does-not-exist", root); // cannot be read
        setenv("SRS_TEST_MEMTEST_GAPKMSG", gap_file, 1);
        CHECK_EQ(mtest_resume(why, sizeof why), 0);
        ctl_finish(&st, 60);
        unsetenv("SRS_TEST_MEMTEST_GAPKMSG");
        if (c == 0) { CHECK(st.mce[MCE_C_MEM] >= 1); CHECK_EQ(st.gap_kern, 0); CHECK_VERDICT(&st, MTV_RED, "memory controller"); }
        else if (c == 1 || c == 3) { CHECK_EQ(st.gap_kern, 1); CHECK_EQ(st.mce[MCE_C_MEM], 0); CHECK_VERDICT(&st, MTV_ORANGE, "machine checks not watched across the restart"); }
        else { CHECK_EQ(st.gap_kern, 0); CHECK_EQ(st.mce[MCE_C_MEM], 0); }
        mtp_free(&p);
    }
}

/* ruling 5 + 7: what a Resume could not watch or compare is orange and named */
static void hook_readable(void)
{
    wr("proc/meminfo", "MemTotal:       16384000 kB\nMemAvailable:    8388608 kB\n");
    wr("proc/cpuinfo", "processor\t: 0\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: AMD Made-Up 16-Core Processor\nstepping\t: 2\n");
    wr("sys/class/hwmon/hwmon0/name", "spd5118\n"); wr("sys/class/hwmon/hwmon1/name", "spd5118\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_label", "DIMM_A1\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ce_count", "0\n");
    wr("sys/devices/system/edac/mc/mc0/dimm0/dimm_ue_count", "0\n");
}
static void t_rec_resume_gaps(void)
{
    mtest_profile p; mtest_status st; char why[300];
    cut_hook = hook_readable;
    int ok = cut_run(&p, 1, 1);
    cut_hook = NULL;
    if (!ok) { mtp_free(&p); return; }
    other_boot();                                                           // a PC restart: EDAC counts of another boot
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK_EQ(st.gap_edac, 1); CHECK_EQ(st.uncompared, 0);
    CHECK_VERDICT(&st, MTV_RED, "PC restarted during this test");           // red from the crashed step; the orange reason is in the report
    char *t = saved_report(&st);
    if (t) { CHECK(strstr(t, "EDAC not watched across the restart") != NULL); free(t); }
    mtp_free(&p);
    cut_hook = hook_readable;                                               // the DIMM count changed: refused
    ok = cut_run(&p, 1, 1);
    cut_hook = NULL;
    if (!ok) return;
    char h1[700]; snprintf(h1, sizeof h1, "%s/sys/class/hwmon/hwmon1/name", root); put_file(h1, "k10temp\n", "w");
    CHECK_EQ(mtest_resume(why, sizeof why), -1); CHECK(strstr(why, "DIMM") != NULL);
    put_file(h1, "spd5118\n", "w");
    char cpu[700]; snprintf(cpu, sizeof cpu, "%s/proc/cpuinfo", root); unlink(cpu);   // the CPU cannot be read now: not refused, but said
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK_EQ(st.uncompared, 1);
    CHECK_VERDICT(&st, MTV_ORANGE, "could not be compared at Resume");
    mtp_free(&p);
}

/* ruling 3: errors counted from a cut attempt are labelled; the total is both attempts */
static void t_rec_cut_attempt_label(void)
{
    mtest_profile p; mtest_status st; char why[300];
    ctl_env();
    setenv("SRS_TEST_MEMTEST_FAULT", "burst:20", 1);
    if (ctl_prof(&p, "Cycles=1\nTime=100\nWorkers=0", "[Step0]\nTest=random\nTime=1000\nSeed=0x1E5F00001234\nSequence=0\n")) return;   // long enough to be cut after its burst
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 0, 3));
    CHECK_EQ(mtest_record_get(&st, NULL, NULL), 1);
    long long e0 = st.errors; CHECK(e0 >= 1);
    if (getenv("MEMTEST_UNIT_LOG")) printf("  cut record: errors %lld phase %d cur_seq %d kind %d state %d\n", e0, st.phase, st.cur_seq, st.rec_kind, st.row[0].state);
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK_EQ(st.row[0].aborts, 1); CHECK_EQ(st.errors, e0 + 20);
    char *t = saved_report(&st);
    if (t) { CHECK(strstr(t, "includes errors seen before SRS ended during this step") != NULL); free(t); }
    unsetenv("SRS_TEST_MEMTEST_FAULT");
    mtp_free(&p);
}

/* ruling 8: a TestMem5 profile (SRS-invented fixture) is resumed from its embedded copy */
static void t_rec_resume_tm5(void)
{
    mtest_profile p, rp; mtest_status st; char why[300], f[700];
    ctl_env();
    snprintf(f, sizeof f, "%s/synthetic-tm5.cfg", root);
    put_file(f, "Memory Test config file v0.02\nSynthetic fixture written for SRS's own tests: not a real TestMem5 profile\n\n[Main Section]\n"
                "Config Name=Resume Fixture\nConfig Author=srs-tests\nCores=2\nTests=3\nTime (%)=1\nCycles=1\nLanguage=English\nTest Sequence=0,1,2\n\n"
                "[Global Memory Setup]\nTesting Window Size (Mb)=256\nLock Memory Granularity (Mb)=8\nReserved Memory for Windows (Mb)=0\n\n"
                "[Test0]\nEnable=1\nTime (%)=100\nFunction=SimpleTest\nPattern Mode=0\nPattern Param0=0x2\nPattern Param1=0x1\nParameter=0\nTest Block Size (Mb)=0\n\n"
                "[Test1]\nEnable=1\nTime (%)=5\nFunction=RefreshStable\nPattern Mode=0\nPattern Param0=0x55555555\nPattern Param1=0x55555555\nParameter=0\nTest Block Size (Mb)=0\n\n"
                "[Test2]\nEnable=1\nTime (%)=100\nFunction=MirrorMove\nPattern Mode=0\nPattern Param0=0\nPattern Param1=0\nParameter=1\nTest Block Size (Mb)=0\n", "w");
    if (mtp_load(f, &p, why, sizeof why) || p.kind != MTK_TM5) { printf("  %s\n", why); fails++; return; }
    mtest_opts o = ctl_opts(2, 1);
    CHECK(crash_child(&p, &o, 0, 1, 1));
    CHECK_EQ(mtest_record_get(&st, &rp, NULL), 1);
    CHECK_EQ(rp.kind, MTK_TM5); CHECK_EQ(rp.hash, p.hash); CHECK(rp.text && !memcmp(rp.text, p.text, p.textlen)); mtp_free(&rp);
    unlink(f);
    other_boot();
    CHECK_EQ(mtest_resume(why, sizeof why), 0);
    ctl_finish(&st, 60);
    CHECK(strstr(st.profile_note, "missing") != NULL);
    CHECK_EQ(st.row[1].state, MTR_CRASH); CHECK_EQ(st.row[2].state, MTR_DONE); CHECK_EQ(st.profile_kind, MTK_TM5);
    CHECK_VERDICT(&st, MTV_RED, "PC restarted during this test");
    mtp_free(&p);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--memtest-engine")) return mtk_engine_main(argc, argv);   /* the engine child (Task 6) */
    if (argc > 2 && !strcmp(argv[1], "--ctl-interlock-outside")) return interlock_child(atoi(argv[2]));   /* t_ctl_interlock_outside */
    alarm(1500);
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
        { "t_eng_nolock", t_eng_nolock }, { "t_minor_files_safe", t_minor_files_safe }, { "t_eng_floor_stops", t_eng_floor_stops }, { "t_eng_floor_big_granule", t_eng_floor_big_granule }, { "t_eng_affinity_subset", t_eng_affinity_subset }, { "t_eng_pdeathsig", t_eng_pdeathsig },
        { "t_eng_hooks", t_eng_hooks }, { "t_eng_alias_only_when_asked", t_eng_alias_only_when_asked },
        { "t_eng_stop_in_alloc", t_eng_stop_in_alloc }, { "t_algo_beat", t_algo_beat },
        { "t_eng_heartbeat", t_eng_heartbeat }, { "t_eng_stop_in_block", t_eng_stop_in_block },
        { "t_eng_closed_stdio", t_eng_closed_stdio }, { "t_eng_last_progress", t_eng_last_progress },
        { "t_ctl_watchdog_rule", t_ctl_watchdog_rule }, { "t_verdict_table", t_verdict_table }, { "t_hints", t_hints }, { "t_report_memavail_note", t_report_memavail_note },
        { "t_ctl_interlock", t_ctl_interlock }, { "t_ctl_interlock_outside", t_ctl_interlock_outside },
        { "t_precheck_warnings", t_precheck_warnings }, { "t_ctl_gate_refuse", t_ctl_gate_refuse },
        { "t_ctl_gate_ask", t_ctl_gate_ask }, { "t_ctl_gate_live_cpu", t_ctl_gate_live_cpu }, { "t_ctl_own_lock", t_ctl_own_lock },
        { "t_ctl_start_nonblocking", t_ctl_start_nonblocking }, { "t_ctl_stop_in_alloc", t_ctl_stop_in_alloc }, { "t_ctl_floor_locked", t_ctl_floor_locked }, { "t_ctl_floor_nolock", t_ctl_floor_nolock },
        { "t_ctl_chunk_note", t_ctl_chunk_note }, { "t_ctl_clean_standard_mini", t_ctl_clean_standard_mini },
        { "t_ctl_fault_red", t_ctl_fault_red }, { "t_ctl_skip_unavailable", t_ctl_skip_unavailable },
        { "t_ctl_watchdog", t_ctl_watchdog }, { "t_ctl_oom", t_ctl_oom }, { "t_ctl_child_signal", t_ctl_child_signal },
        { "t_ctl_child_garbage", t_ctl_child_garbage }, { "t_ctl_child_short_record", t_ctl_child_short_record },
        { "t_ctl_safety_net", t_ctl_safety_net }, { "t_ctl_safety_stop", t_ctl_safety_stop },
        { "t_ctl_swap_locked", t_ctl_swap_locked }, { "t_ctl_swap_failclosed", t_ctl_swap_failclosed },
        { "t_ctl_mce_classes", t_ctl_mce_classes }, { "t_ctl_memfail", t_ctl_memfail }, { "t_ctl_edac_rise", t_ctl_edac_rise },
        { "t_ctl_lost_log", t_ctl_lost_log }, { "t_ctl_stop_in_hold", t_ctl_stop_in_hold },
        { "t_ctl_stop_first_error", t_ctl_stop_first_error }, { "t_ctl_sigbus_hold", t_ctl_sigbus_hold }, { "t_ctl_two_cycles", t_ctl_two_cycles },
        { "t_ctl_memavail_unreadable", t_ctl_memavail_unreadable }, { "t_edac_lost", t_edac_lost },
        { "t_ctl_edac_unreadable", t_ctl_edac_unreadable }, { "t_ctl_peer_bus", t_ctl_peer_bus },
        { "t_ctl_hang_keeps_reason", t_ctl_hang_keeps_reason },
        { "t_rec_never_green_after_crash", t_rec_never_green_after_crash }, { "t_rec_dimm_count", t_rec_dimm_count },
        { "t_rec_json_roundtrip", t_rec_json_roundtrip }, { "t_rec_crash", t_rec_crash }, { "t_rec_aborted_twice", t_rec_aborted_twice },
        { "t_rec_aborted_once_orange", t_rec_aborted_once_orange }, { "t_rec_unsure", t_rec_unsure }, { "t_rec_live", t_rec_live },
        { "t_rec_untied", t_rec_untied }, { "t_rec_profile_changed", t_rec_profile_changed }, { "t_rec_smaller_size", t_rec_smaller_size },
        { "t_rec_refuse_changed", t_rec_refuse_changed }, { "t_rec_edac_baseline", t_rec_edac_baseline },
        { "t_rec_timings_changed", t_rec_timings_changed }, { "t_rec_write_fail", t_rec_write_fail }, { "t_rec_bounded", t_rec_bounded }, { "t_rec_burst_once", t_rec_burst_once },
        { "t_report_contents", t_report_contents }, { "t_report_record", t_report_record }, { "t_report_notes", t_report_notes },
        { "t_verdict_live_kinds", t_verdict_live_kinds },
        { "t_report_live_note", t_report_live_note },
        { "t_report_orange_under_red", t_report_orange_under_red }, { "t_rec_truncation_sweep", t_rec_truncation_sweep },
        { "t_rec_mem_unreadable_resume", t_rec_mem_unreadable_resume }, { "t_rec_resume_precheck", t_rec_resume_precheck }, { "t_rec_foreign", t_rec_foreign },
        { "t_rec_gap_kernel", t_rec_gap_kernel }, { "t_rec_resume_gaps", t_rec_resume_gaps },
        { "t_rec_cut_attempt_label", t_rec_cut_attempt_label }, { "t_rec_resume_tm5", t_rec_resume_tm5 },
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
