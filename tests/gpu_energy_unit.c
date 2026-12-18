/* tests/gpu_energy_unit.c - 4.2.1: the amdgpu gpu_metrics energy counter (gpu_energy.c) and its use in Power & Cost
 * (power_src.c psrc_read). Made-up gpu_metrics blobs only - never the live card:
 *   - decode: v1.3 (RDNA4) with a value, all ones (old power firmware), v1.0's 32-bit field (value / all ones), an APU table
 *     (no energy field), an unknown version, a blob shorter than its layout, the GPU Top fixture of an RX 9070 XT
 *   - psrc_read on a made-up card (a power1_average file and a gpu_metrics file in a temp folder): the sampled power while
 *     the counter is not reported, waits for its first value, or is being checked (20 s); then the counter's watts; a
 *     32-bit wrap; a driver that holds the counter (the 4.2.1 held rule: the last reading held, never 0 W); a counter that
 *     stops moving (back to the sampled power, not 0 W); a counter that disagrees with the sampled power (not used for
 *     the session); a 64-bit counter above 2^32; an unknown layout
 *   - psrc_detect on a made-up /sys/class/drm (SRS_TESTING=1 + SRS_TEST_SYSFS_ROOT): the card's gpu_metrics path is found
 *     without reading it, and the Sources lines say how the counter is used
 * Build and run: make test-power
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../gpu_energy.h"
#include "../power_src.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b, tol) (fabs((a) - (b)) <= (tol))

static void put_le(unsigned char *p, unsigned long long v, int size)
{
    int i;
    for (i = 0; i < size; i++) p[i] = (unsigned char)(v >> (8 * i));
}
/* a gpu_metrics blob of format fmt.cnt, size bytes, all ones (as the driver starts it) with the header filled in */
static size_t blob(unsigned char *b, int size, int fmt, int cnt)
{
    memset(b, 0xFF, (size_t)size);
    put_le(b, (unsigned long long)size, 2);
    b[2] = (unsigned char)fmt;
    b[3] = (unsigned char)cnt;
    return (size_t)size;
}

static char g_dir[64], g_pw[200], g_gm[200];
static void write_file(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(data, 1, n, f); fclose(f); }
}
/* the made-up card: power1_average in microwatts, the counter in gpu_metrics v1.3 (raw counts; ~0 = all ones) */
static void card(double watts, unsigned long long raw, int fmt, int cnt)
{
    unsigned char b[120];
    char t[40];
    int n = snprintf(t, sizeof t, "%.0f\n", watts * 1e6);
    write_file(g_pw, t, (size_t)n);
    blob(b, 120, fmt, cnt);
    put_le(b + 24, raw, 8);
    write_file(g_gm, b, sizeof b);
}
static void fresh(psrc *s)
{
    pm_meas m;
    int fl;
    memset(s, 0, sizeof *s);
    s->ngpu = 1;
    snprintf(s->gpu[0].path, sizeof s->gpu[0].path, "%s", g_pw);
    snprintf(s->gpu[0].gm, sizeof s->gpu[0].gm, "%s", g_gm);
    snprintf(s->gpu[0].label, sizeof s->gpu[0].label, "amdgpu PPT power1_average (card0)");
    s->gpu[0].max_w = 1500;
    s->gpu[0].w = s->gpu[0].g_w = s->gpu[0].chk.ratio = NAN;
    s->gpu[0].g_state = -1;
    psrc_read(s, 0, &m, &fl);   /* the baseline */
}
static double rd(psrc *s, double dt, int *fl)
{
    pm_meas m;
    psrc_read(s, dt, &m, fl);
    return m.gpu_w;
}
#define J2RAW(j) ((unsigned long long)((j) * 65536.0 + 0.5))   /* joules -> counts (2^-16 J) */

static void decode_tests(void)
{
    unsigned char b[512];
    ge_read_t r;
    size_t n;

    n = blob(b, 120, 1, 3);
    put_le(b + 24, 0x00cb5131ULL, 8);
    CHECK(ge_decode(b, n, &r) == GE_OK && r.raw == 0x00cb5131ULL && r.bits == 64 && r.fmt == 1 && r.cnt == 3,
          "v1.3 with a value: GE_OK, raw read at byte 24 (st %d raw %llx bits %d)", r.st, r.raw, r.bits);
    n = blob(b, 120, 1, 3);
    CHECK(ge_decode(b, n, &r) == GE_NOT_REPORTED, "v1.3 all ones: not reported (st %d)", r.st);
    CHECK(strstr(ge_state_text(GE_NOT_REPORTED), "firmware") != NULL, "all ones is said as the firmware's: %s", ge_state_text(GE_NOT_REPORTED));
    n = blob(b, 80, 1, 0);
    put_le(b + 36, 12345, 4);
    CHECK(ge_decode(b, n, &r) == GE_OK && r.raw == 12345 && r.bits == 32, "v1.0: the 32-bit field at byte 36 (st %d raw %llu bits %d)", r.st, r.raw, r.bits);
    n = blob(b, 80, 1, 0);
    CHECK(ge_decode(b, n, &r) == GE_NOT_REPORTED, "v1.0 all ones (0xFFFFFFFF): not reported (st %d)", r.st);
    n = blob(b, 120, 2, 0);
    CHECK(ge_decode(b, n, &r) == GE_NO_FIELD, "v2.0 (APU): no energy field (st %d)", r.st);
    n = blob(b, 120, 1, 9);
    CHECK(ge_decode(b, n, &r) == GE_UNKNOWN && r.fmt == 1 && r.cnt == 9, "v1.9 (no layout in SRS): unknown (st %d)", r.st);
    n = blob(b, 120, 4, 0);
    CHECK(ge_decode(b, n, &r) == GE_UNKNOWN, "v4.0: unknown (st %d)", r.st);
    n = blob(b, 120, 1, 3);
    CHECK(ge_decode(b, 60, &r) == GE_UNKNOWN, "a v1.3 blob cut at 60 bytes: unknown, nothing read past the end (st %d)", r.st);
    CHECK(ge_decode(b, 3, &r) == GE_UNKNOWN && ge_decode(NULL, 0, &r) == GE_UNKNOWN, "no header: unknown");
    CHECK(ge_read("/nonexistent/srs-test/gpu_metrics", &r) == GE_NO_FILE, "no file: GE_NO_FILE (st %d)", r.st);
    {
        const char *fx = "tests/gpu_top_fixtures/rx9070xt/sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/0000:03:00.0/gpu_metrics";
        if (access(fx, R_OK) == 0)
            CHECK(ge_read(fx, &r) == GE_OK && r.fmt == 1 && r.cnt == 3 && r.raw == 0x00cb5131ULL,
                  "GPU Top's RX 9070 XT fixture: v1.3, counter 0x00cb5131 (st %d raw %llx)", r.st, r.raw);
        else printf("  (GPU Top fixture not found from this folder: skipped)\n");
    }
}

static void psrc_tests(void)
{
    psrc s;
    int fl, i;
    double w, e = 1000;   /* the counter, joules */
    psrc_chan *c = &s.gpu[0];

    /* all ones: the sampled power, and the badge says why */
    card(80, ~0ULL, 1, 3);
    fresh(&s);
    w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 80, 1e-9) && !c->g_use, "all ones: the sampled 80 W (got %g, use %d)", w, c->g_use);
    CHECK(strstr(s.gpu_how, "sampled power") && strstr(s.gpu_how, "not reported"), "badge: sampled power, counter not reported (%s)", s.gpu_how);

    /* a counter that moves: sampled power while it is checked (20 s), then the counter's watts */
    card(80, J2RAW(e), 1, 3);
    fresh(&s);
    CHECK(strstr(s.gpu_how, "waiting for its first reading") != NULL, "first read: waiting for its first reading (%s)", s.gpu_how);
    for (i = 0; i < 19; i++) {
        e += 100;
        card(90, J2RAW(e), 1, 3);
        w = rd(&s, 1, &fl);
        CHECK(NEAR(w, 90, 1e-9) && !c->g_use, "check, second %d: the sampled 90 W meanwhile (got %g)", i + 1, w);
    }
    CHECK(strstr(s.gpu_how, "being checked") != NULL, "badge while checking: %s", s.gpu_how);
    e += 100;
    card(90, J2RAW(e), 1, 3);
    w = rd(&s, 1, &fl);
    CHECK(c->chk.st == 1 && c->g_use && NEAR(w, 100, 0.01), "after 20 s: the check passed (ratio %.3f), the counter's 100 W (got %g)", c->chk.ratio, w);
    CHECK(!strcmp(s.gpu_how, "GPU energy counter (amdgpu)"), "badge: GPU energy counter (%s)", s.gpu_how);
    CHECK(!strcmp(c->how, "GPU energy counter"), "the live Sources line: GPU energy counter (%s)", c->how);

    /* a 32-bit wrap: 2^32 counts = 65536 J; 150 J across the wrap */
    {
        double top = 65536.0 - 50;
        card(150, J2RAW(top), 1, 3);
        w = rd(&s, 1, &fl);
        card(150, J2RAW(100), 1, 3);   /* 50 J to the top, then 100 J past 0 */
        w = rd(&s, 1, &fl);
        CHECK(c->g_use && NEAR(w, 150, 0.01) && !(fl & PM_F_RESET), "32-bit wrap: 150 W, not a reset (got %g flags %d)", w, fl);
        e = 100;
    }

    /* a driver that holds the counter 2 s: the last reading held (never 0 W), then 2 s of energy over 2 s */
    card(120, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 150, 0.01), "held 1 s: the last reading, 150 W, not 0 W (got %g)", w);
    CHECK(fl & PM_F_EST, "held: marked estimated (flags %d)", fl);
    e += 240; card(120, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 120, 0.01), "then 240 J over the 2 s: 120 W (got %g)", w);

    /* not moving for 2.5 s: back to the sampled power (an awake card is never at 0 W), and the badge says so */
    card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(!c->g_use && NEAR(w, 70, 1e-9), "not moving 3 s: the sampled 70 W, not 0 W (got %g)", w);
    CHECK(strstr(s.gpu_how, "not moving") != NULL, "badge: not moving (%s)", s.gpu_how);
    card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(!c->g_use && NEAR(w, 70, 1e-9) && strstr(s.gpu_how, "not moving"), "still not moving: sampled, still said (got %g, %s)", w, s.gpu_how);
    e += 70; card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 35, 0.01), "it moves again: the counter (70 J over the 2 s since it was found still: %g W)", w);
    e += 70; card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 35, 0.01) && (fl & PM_F_EST), "a counter that has held: 1 s is too short (1.5 s), the last reading held (got %g)", w);
    e += 70; card(70, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 70, 0.01), "then 140 J over 2 s: 70 W (got %g)", w);

    /* the layout changes to one SRS does not know: sampled */
    card(65, J2RAW(e), 1, 9); w = rd(&s, 1, &fl);
    CHECK(!c->g_use && NEAR(w, 65, 1e-9) && strstr(s.gpu_how, "does not know"), "unknown layout: the sampled 65 W (got %g, %s)", w, s.gpu_how);

    /* a counter 10 times the sampled power: the check fails, the sampled power while it does not agree */
    e = 1000;
    card(50, J2RAW(e), 1, 3);
    fresh(&s);
    for (i = 0; i < 21; i++) { e += 500; card(50, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == -1 && !c->g_use && NEAR(w, 50, 1e-9), "10x: the check failed (ratio %.2f), the sampled 50 W (got %g)", c->chk.ratio, w);
    CHECK(strstr(s.gpu_how, "not used") && strstr(s.gpu_how, "it read 10 times"), "badge: not used, it read 10 times (3 significant digits, so a wrong unit shows as 0.001) (%s)", s.gpu_how);
    e += 50; card(50, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(!c->g_use && NEAR(w, 50, 1e-9), "one agreeing second does not undo it: still unused (got %g)", w);
    /* (Fable review finding 3) the check goes on: 20 s that agree, and the counter is used again */
    for (i = 0; i < 20; i++) { e += 50; card(50, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == 1 && c->g_use && NEAR(w, 50, 0.01) && c->chk.passes == 1 && c->chk.fails == 1,
          "a later window that agrees: the counter again (chk %d, passes %d, fails %d, got %g)", c->chk.st, c->chk.passes, c->chk.fails, w);

    /* (finding 3, the reproduced case) a counter that agreed at a light load, then reads 30 W while the card draws 300 W:
       it was used for good before; now it leaves the band within 20 s and the sampled power is shown, and said */
    e = 1000;
    card(20, J2RAW(e), 1, 3);
    fresh(&s);
    for (i = 0; i < 600; i++) { e += 20; card(20, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == 1 && c->g_use, "10 min at 20 W, the counter agreeing: used (chk %d)", c->chk.st);
    e += 30; card(300, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 30, 0.01) && c->chk.st == 1, "1 s at 300 W sampled with the counter at 30 W: the last 20 s still agree (ratio %.2f) (got %g)", c->chk.ratio, w);
    for (i = 0; i < 3; i++) { e += 30; card(300, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == -1 && !c->g_use && NEAR(w, 300, 1e-9), "4 s of it: the counter left the band (ratio %.2f): the sampled 300 W, never 30 W (got %g)", c->chk.ratio, w);
    for (i = 0; i < 30; i++) { e += 30; card(300, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == -1 && !c->g_use && NEAR(w, 300, 1e-9), "... and for as long as it lasts (30 s more: got %g)", w);
    CHECK(strstr(s.gpu_how, "not used") && strstr(s.gpu_how, "0.1 times") && strstr(s.gpu_how, "last 20 s"), "badge: not used, 0.1 times over the last 20 s (%s)", s.gpu_how);

    /* (finding 9) a counter that restarts (a GPU reset) 200 J below the top of 32 bits: read as a wrap it would be 203 W;
       the card draws 30 W, so the interval is a reset - the last reading held - and never in the check */
    {
        double top = 65536.0 - 290;   /* after the 3 reads below: 200 J below the top */
        int n0;
        e = 1000;
        card(30, J2RAW(e), 1, 3);
        fresh(&s);
        for (i = 0; i < 21; i++) { e += 30; card(30, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
        card(30, J2RAW(top), 1, 3); w = rd(&s, 1, &fl);   /* (one big step up: a reset-like jump, held) */
        for (i = 0; i < 3; i++) { top += 30; card(30, J2RAW(top), 1, 3); w = rd(&s, 1, &fl); }
        CHECK(c->g_use && NEAR(w, 30, 0.01), "near the top of 32 bits: 30 W (got %g)", w);
        n0 = c->chk.n;
        {
            double cj = c->chk.cj, t = c->chk.t;
            card(30, J2RAW(3), 1, 3); w = rd(&s, 1, &fl);   /* restarted at 3 J: as a wrap 200 + 3 = 203 J in 1 s */
            CHECK(!NEAR(w, 203, 5) && NEAR(w, 30, 0.01) && (fl & PM_F_EST), "a restart just below 2^32: not a phantom 203 W - the last 30 W held, estimated (got %g, flags %d)", w, fl);
            CHECK(c->chk.n == n0 && c->chk.cj == cj && c->chk.t == t, "... and that interval is not in the check");
        }
        e = 3;
        for (i = 0; i < 2; i++) { e += 30; card(30, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
        CHECK(c->g_use && NEAR(w, 30, 0.01), "then the counter from its new start: 30 W (got %g)", w);
    }

    /* (finding 9) a true wrap that agrees with the sampled power is a value, but not in the check either */
    {
        double top = 65536.0 - 160, cj, t;   /* (+100 below: 60 J below the top, never above 2^32 counts) */
        e = 1000;
        card(100, J2RAW(e), 1, 3);
        fresh(&s);
        for (i = 0; i < 21; i++) { e += 100; card(100, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
        card(100, J2RAW(top), 1, 3); w = rd(&s, 1, &fl);
        top += 100; card(100, J2RAW(top), 1, 3); w = rd(&s, 1, &fl);
        cj = c->chk.cj; t = c->chk.t;
        card(100, J2RAW(top + 150 - 65536.0), 1, 3); w = rd(&s, 1, &fl);   /* 150 J across the wrap: 1.5 times, inside the band */
        CHECK(c->g_use && NEAR(w, 150, 0.01), "a wrap that agrees with the sampled power (150 vs 100 W): used (got %g)", w);
        CHECK(fabs(c->chk.cj - cj) < 1e-6 && fabs(c->chk.t - t) < 1e-6, "... and not in the check (window %.0f J over %.0f s, was %.0f over %.0f)", c->chk.cj, c->chk.t, cj, t);
    }

    /* an idle check (under 5 W on average) does not decide: still checking */
    e = 1000;
    card(2, J2RAW(e), 1, 3);
    fresh(&s);
    for (i = 0; i < 25; i++) { e += 2; card(2, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == 0 && NEAR(w, 2, 1e-9), "2 W for 25 s: the check goes on (chk %d, got %g)", c->chk.st, w);
    for (i = 0; i < 80; i++) { e += 30; card(30, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->chk.st == 1 && NEAR(w, 30, 0.01), "then busy: it passes once the average is 5 W or more (chk %d ratio %.3f, got %g)", c->chk.st, c->chk.ratio, w);

    /* a true 64-bit counter above 2^32 counts: no 32-bit wrap rule */
    {
        unsigned long long big = (1ULL << 40);
        card(30, big, 1, 3); w = rd(&s, 1, &fl);
        card(30, big + J2RAW(30), 1, 3); w = rd(&s, 1, &fl);
        CHECK(c->g_wide && c->gc.max_range == 0 && c->g_use && NEAR(w, 30, 0.01), "64-bit counter: wide, no wrap range, 30 W (wide %d, got %g)", c->g_wide, w);
    }

    /* a gap of 70 s (a stalled sampler): a 32-bit counter could have wrapped twice (65.5 s at 1000 W), so that interval
       is not read from the counter; the next 1 s is */
    e = 1000;
    card(90, J2RAW(e), 1, 3);
    fresh(&s);
    for (i = 0; i < 21; i++) { e += 100; card(90, J2RAW(e), 1, 3); w = rd(&s, 1, &fl); }
    CHECK(c->g_use, "gap test: the counter is in use before the gap");
    e += 70 * 40;   /* 40 W over the 70 s (or 40 W + 936 W if it wrapped once more: a counter cannot tell) */
    card(90, J2RAW(e), 1, 3); w = rd(&s, 70, &fl);
    CHECK(!NEAR(w, 40, 0.5) && (fl & PM_F_GAP) && (fl & PM_F_EST), "70 s gap: not read from the counter (gap, estimated), not its 40 W (got %g, flags %d)", w, fl);
    e += 100; card(90, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    e += 100; card(90, J2RAW(e), 1, 3); w = rd(&s, 1, &fl);
    CHECK(c->g_use && NEAR(w, 100, 0.01), "after the gap: the counter again, 100 W (got %g)", w);
}

static void detect_test(void)
{
    char root[200], p[400], q[400];
    psrc s;
    int i, said = 0;
    snprintf(root, sizeof root, "%s/root", g_dir);
    snprintf(p, sizeof p, "mkdir -p %s/sys/class/drm/card0/device/hwmon/hwmon3 %s/sys/bus/pci/drivers/amdgpu %s/sys/class/hwmon", root, root, root);
    if (system(p) != 0) { CHECK(0, "mkdir"); return; }
    snprintf(p, sizeof p, "%s/sys/class/drm/card0/device/driver", root);
    snprintf(q, sizeof q, "%s/sys/bus/pci/drivers/amdgpu", root);
    CHECK(symlink(q, p) == 0, "driver link");
    snprintf(p, sizeof p, "%s/sys/class/drm/card0/device/mem_info_vram_total", root);
    write_file(p, "17163091968\n", 12);
    snprintf(p, sizeof p, "%s/sys/class/drm/card0/device/hwmon/hwmon3/power1_average", root);
    write_file(p, "45000000\n", 9);
    snprintf(p, sizeof p, "%s/sys/class/drm/card0/device/gpu_metrics", root);
    {
        unsigned char b[120];
        blob(b, 120, 1, 3);
        write_file(p, b, sizeof b);
    }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    psrc_detect(&s);
    CHECK(s.ngpu == 1 && !strcmp(s.gpu[0].gm, "/sys/class/drm/card0/device/gpu_metrics"), "detect: the card's gpu_metrics (ngpu %d, gm '%s')",
          s.ngpu, s.ngpu ? s.gpu[0].gm : "");
    for (i = 0; i < s.nlines; i++) if (strstr(s.lines[i], "energy counter") && strstr(s.lines[i], "104.80")) said = 1;
    CHECK(said, "detect: a Sources line says how the energy counter is used");
    CHECK(s.ngpu == 1 && NEAR(s.gpu[0].w, 45, 1e-9) && strstr(s.gpu_how, "not reported"), "detect's first read: sampled 45 W, not reported (%g, %s)",
          s.ngpu ? s.gpu[0].w : NAN, s.gpu_how);
    unsetenv("SRS_TEST_SYSFS_ROOT");
    unsetenv("SRS_TESTING");
    snprintf(p, sizeof p, "rm -rf %s", root);
    if (system(p) != 0) printf("  (could not remove %s)\n", root);
}

/* 4.2.1: the shared plausibility check of gpu_energy.h, as Power & Cost and the sensor log run it */
static void check_tests(void)
{
    ge_check_t k;
    int i, st = 0;
    ge_check_init(&k);
    CHECK(k.st == 0 && isnan(k.ratio), "a new check: running, no ratio");
    /* the counter at 2^-16 J on the author's RX 9070 XT at idle: ~0.03 W against 28.5 W reported */
    for (i = 0; i < 19; i++) st = ge_check_add(&k, 0.0303, 28.5, 1.0);
    CHECK(st == 0, "19 s of a counter 1000x low: still running (not used, never failed early) (st %d)", st);
    st = ge_check_add(&k, 0.0303, 28.5, 1.0);
    CHECK(st == -1 && k.ratio > 0.0009 && k.ratio < 0.0013, "20 s: failed, ratio %.5f", k.ratio);
    st = ge_check_add(&k, 28.5, 28.5, 5.0);
    CHECK(st == -1, "5 s that agree: the last 20 s still do not (st %d)", st);
    st = ge_check_add(&k, 28.5, 28.5, 100.0);
    CHECK(st == 1 && k.passes == 1 && k.fails == 1, "(Fable review finding 3) a later window that agrees: passed again - the check goes on (st %d)", st);
    ge_check_init(&k);
    for (i = 0; i < 20; i++) st = ge_check_add(&k, 31.0, 28.5, 1.0);
    CHECK(st == 1 && k.ratio > 1.08 && k.ratio < 1.09, "a counter that agrees (31 vs 28.5 W): passed, ratio %.3f", k.ratio);
    ge_check_init(&k);
    for (i = 0; i < 40; i++) st = ge_check_add(&k, NAN, 28.5, 1.0);
    st = ge_check_add(&k, 28.0, NAN, 1.0);
    CHECK(st == 0 && k.t == 0, "intervals without both readings are not counted (st %d, %.0f s)", st, k.t);
    ge_check_init(&k);
    for (i = 0; i < 30; i++) st = ge_check_add(&k, 1.0, 2.0, 1.0);
    CHECK(st == 0 && k.t == 0, "2 W for 30 s: below 5 W, not counted at all (st %d, %.0f s)", st, k.t);
    ge_check_init(&k);
    for (i = 0; i < 20; i++) st = ge_check_add(&k, 300.0, 100.0, 1.0);
    CHECK(st == -1, "3x the sampled power: failed (ratio %.2f)", k.ratio);
    /* Fable review finding 3, the two reproduced cases */
    ge_check_init(&k);
    for (i = 0; i < 3600; i++) st = ge_check_add(&k, 4.9, 4.9, 1.0);
    CHECK(st == 0 && k.t == 0, "1 h idle at 4.9 W, the counter agreeing: below 5 W, not counted (st %d, %.0f s)", st, k.t);
    for (i = 0; i < 20; i++) st = ge_check_add(&k, 30.0, 300.0, 1.0);
    CHECK(st == -1 && k.ratio > 0.099 && k.ratio < 0.101, "then 300 W sampled, the counter at 30 W: FAILED (ratio %.3f; the old whole-time sums passed it at 0.97)", k.ratio);
    ge_check_init(&k);
    for (i = 0; i < 3600; i++) st = ge_check_add(&k, 6.0, 6.0, 1.0);
    CHECK(st == 1, "1 h at 6 W, the counter agreeing: passed");
    for (i = 0; i < 20; i++) st = ge_check_add(&k, 30.0, 300.0, 1.0);
    CHECK(st == -1 && k.passes == 1 && k.fails == 1, "... then 20 s at 300 W read as 30 W: the pass is not kept - it left the band (ratio %.3f)", k.ratio);
    ge_check_init(&k);
    for (i = 0; i < 600; i++) st = ge_check_add(&k, 0.01, 8.0, 1.0);
    CHECK(st == -1, "mirror case: 10 min at 8 W with the counter disagreeing: failed");
    for (i = 0; i < 20; i++) st = ge_check_add(&k, 250.0, 250.0, 1.0);
    CHECK(st == 1 && k.ratio > 0.99 && k.ratio < 1.01, "... then 20 s of load read exactly: passed (not rejected for the session; ratio %.3f)", k.ratio);
    /* intervals much shorter than 1 s: the window still covers 20 s (the oldest are merged, never dropped) */
    ge_check_init(&k);
    for (i = 0; i < 400; i++) st = ge_check_add(&k, 10.0, 10.0, 0.05);
    CHECK(st == 1 && k.n <= GE_CHECK_N && k.t >= GE_CHECK_S - 1e-9, "400 intervals of 0.05 s: judged over %.1f s in %d entries (st %d)", k.t, k.n, st);
    /* a long interval alone (a sensor log every 60 s) covers the window by itself */
    ge_check_init(&k);
    st = ge_check_add(&k, 1000.0, 100.0, 60.0);
    CHECK(st == -1 && k.n == 1, "one 60 s interval at 10 times: judged on its own (st %d, n %d)", st, k.n);
    st = ge_check_add(&k, 100.0, 100.0, 60.0);
    CHECK(st == 1 && k.n == 1, "the next 60 s agree: passed, the old one out of the window (st %d, n %d)", st, k.n);
    /* not counted: infinite or negative readings */
    ge_check_init(&k);
    st = ge_check_add(&k, 1.0 / 0.0, 100.0, 30.0);
    st = ge_check_add(&k, -5.0, 100.0, 30.0);
    CHECK(st == 0 && k.n == 0, "an infinite or negative counter reading is not counted (st %d, n %d)", st, k.n);
    CHECK(ge_wrap_plausible(150, 100) && !ge_wrap_plausible(203, 30) && !ge_wrap_plausible(30, NAN) && !ge_wrap_plausible(30, 0),
          "ge_wrap_plausible: 150 vs 100 W yes; 203 vs 30 W no; no sampled power: no");
}

int main(void)
{
    snprintf(g_dir, sizeof g_dir, "/tmp/srs-gpuen-XXXXXX");
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); return 2; }
    snprintf(g_pw, sizeof g_pw, "%s/power1_average", g_dir);
    snprintf(g_gm, sizeof g_gm, "%s/gpu_metrics", g_dir);
    decode_tests();
    check_tests();
    psrc_tests();
    detect_test();
    unlink(g_pw);
    unlink(g_gm);
    rmdir(g_dir);
    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
