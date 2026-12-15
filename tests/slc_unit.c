/* tests/slc_unit.c - unit tests of slc.c (SRS 4.2 A): the safety plan, the knee / drop detector, the HMPRE and HMB-log
   parsers, the DRAM line and the btrfs member scan. Made-up numbers and text only; nothing is written to a drive.
   Values are in decimal GB / MB/s. main returns 1 on the first failure.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "slc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(name, cond) do { if (!(cond)) { printf("FAIL %s\n", name); return 1; } } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

static int t_plan(void)
{
    slc_plan p; char why[400];
    CHECK("plan_big ok", slc_plan_make(2000e9, 1000e9, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1);
    CHECK("plan_big margin", NEAR(p.margin_b, 50e9));   /* 5 % = 100 GB, at most 50 GB */
    CHECK("plan_big write", NEAR(p.write_b, 512e9));
    CHECK("plan_big pct", NEAR(p.used_pct, 50));
    /* the margin: 5 % of the file system, at least 20 GB, at most 50 GB (2 TB -> 50, 1 TB -> 50, 500 GB -> 25, 200 GB -> 20) */
    CHECK("margin 1 TB", slc_plan_make(1000e9, 500e9, 500e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.margin_b, 50e9));
    CHECK("margin 500 GB", slc_plan_make(500e9, 100e9, 400e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.margin_b, 25e9)
          && NEAR(p.write_b, 75e9));
    CHECK("margin 200 GB", slc_plan_make(200e9, 100e9, 100e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.margin_b, 20e9));
    CHECK("margin 4 TB", slc_plan_make(4000e9, 1000e9, 3000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.margin_b, 50e9));
    /* the owner's ADATA run (2 TB, 233 GB free): was 201 GB kept, now 50 GB, so up to 183 GB may be written */
    CHECK("margin adata", slc_plan_make(2010e9, 233e9, 1777e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.margin_b, 50e9)
          && NEAR(p.write_b, 183e9));
    CHECK("plan_small_ok", slc_plan_make(100e9, 30e9, 70e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1);
    CHECK("plan_small margin", NEAR(p.margin_b, 20e9));
    CHECK("plan_small write", NEAR(p.write_b, 10e9));
    CHECK("plan_refused", slc_plan_make(100e9, 22e9, 78e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_refused 24 GB", strstr(why, "24 GB") != NULL);
    CHECK("plan_refused 22 GB free", strstr(why, "22 GB free") != NULL);
    /* 53.7 GB free, 1,000 GB file system (margin 50 GB, needs 54 GB): free rounds down, the need up, never equal */
    CHECK("plan_refused_round", slc_plan_make(1000e9, 53.7e9, 946.3e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_refused_round needs 54", strstr(why, "so it needs 54 GB free") != NULL);
    CHECK("plan_refused_round 53 free", strstr(why, "there are 53 GB free") != NULL);
    CHECK("plan_refused_round not 54 free", strstr(why, "there are 54 GB free") == NULL);
    /* a margin with a fraction (5 % of 993.7 GB = 49.685 GB would print 50 but 49 + ... could not add up): rounded up, so
       keep + write = need still adds up */
    CHECK("plan_refused_frac", slc_plan_make(993.7e9, 52.9e9, 940.8e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_refused_frac sums", strstr(why, "at least 50 GB free") && strstr(why, "needs 4 GB to write, so it needs 54 GB free")
          && strstr(why, "there are 52 GB free"));
    /* a margin one 4 KiB block above 40 GB (5 % of 800,000,081,920 bytes) and exactly 44 GB free: refused, and the two
       numbers still differ */
    CHECK("plan_refused_hair", slc_plan_make(800000081920.0, 44e9, 756e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_refused_hair margin", p.margin_b > 40e9 && p.margin_b < 40e9 + 8192);
    CHECK("plan_refused_hair not 44 free", strstr(why, "there are 44 GB free") == NULL || strstr(why, "so it needs 44 GB free") == NULL);
    CHECK("plan_refused_hair 45", strstr(why, "so it needs 45 GB free; there are 44 GB free") != NULL);
    CHECK("plan_user_cap", slc_plan_make(2000e9, 1000e9, 1000e9, 50e9, SLC_MIN_B, &p, why, sizeof why) == 1 && NEAR(p.write_b, 50e9));
    CHECK("plan_full_disk", slc_plan_make(100e9, 5e9, 95e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0 && why[0]);
    CHECK("plan_user_below_min", slc_plan_make(2000e9, 1000e9, 1000e9, 1e9, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_min_lifted", slc_plan_make(100e9, 22e9, 78e9, 0, 0.5e9, &p, why, sizeof why) == 1 && NEAR(p.write_b, 2e9));
    /* fail closed: a size that could not be read (NaN, negative, zero) never lets the test run */
    CHECK("plan_nan_free", slc_plan_make(2000e9, NAN, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0 && p.write_b == 0 && why[0]);
    CHECK("plan_nan_fs", slc_plan_make(NAN, 1000e9, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0 && p.write_b == 0);
    CHECK("plan_neg_free", slc_plan_make(2000e9, -5e9, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_neg_fs", slc_plan_make(-2000e9, 1000e9, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_zero_fs", slc_plan_make(0, 1000e9, 0, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_nan_used", slc_plan_make(2000e9, 1000e9, NAN, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_nan_min", slc_plan_make(2000e9, 1000e9, 1000e9, 0, NAN, &p, why, sizeof why) == 0 && p.write_b == 0);
    CHECK("plan_nan_user_max", slc_plan_make(2000e9, 1000e9, 1000e9, NAN, SLC_MIN_B, &p, why, sizeof why) == 0 && p.write_b == 0);
    CHECK("plan_inf_fs", slc_plan_make(INFINITY, 1000e9, 1000e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    return 0;
}

/* feed segs of (count, mbs) pairs; gb accumulates mbs/1000 per second; returns the call number of the first 1 (0 = none) */
typedef struct { int n; double v; } seg;
static int feed(slc_knee *k, const seg *s, int ns)
{
    double gb = 0; int call = 0, first = 0;
    slc_knee_init(k);
    for (int a = 0; a < ns; a++)
        for (int i = 0; i < s[a].n; i++) {
            gb += s[a].v / 1000.0; call++;
            if (slc_knee_add(k, s[a].v, gb) == 1 && !first) first = call;
        }
    return first;
}

static int t_knee(void)
{
    static slc_knee k;
    double cg, cm, am;
    { seg s[] = {{20, 6000}, {20, 1500}};
      CHECK("knee_clean call", feed(&k, s, 2) == 36);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("knee_clean knee", k.found && k.knee == 20);
      CHECK("knee_clean cache_gb", NEAR(cg, 120.0));
      CHECK("knee_clean cache_mbs", NEAR(cm, 6000));
      CHECK("knee_clean after", NEAR(am, 1500)); }
    { seg s[] = {{20, 6000}, {5, 1000}, {20, 6000}, {20, 1500}};
      CHECK("knee_dip call", feed(&k, s, 4) != 0);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("knee_dip knee", k.knee == 45);
      CHECK("knee_dip cache_gb", NEAR(cg, 245.0)); }
    { slc_knee_init(&k); int hit = 0;
      for (int i = 0; i < 20; i++) slc_knee_add(&k, 6000, (i + 1) * 6.0);
      for (int i = 0; i < 30; i++) if (slc_knee_add(&k, i % 2 ? 500 : 3000, 120 + i) == 1) hit = 1;
      CHECK("knee_spiky", hit && k.found && k.knee == 20); }
    { seg s[] = {{100, 2000}};
      CHECK("knee_none call", feed(&k, s, 1) == 0);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("knee_none", !k.found && NEAR(cg, -1) && NEAR(cm, 2000) && NEAR(am, -1)); }
    { seg s[] = {{1, 1500}, {4, 6000}, {30, 1400}};
      CHECK("knee_early call", feed(&k, s, 3) != 0);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("knee_early ref", NEAR(k.ref, 5100));
      CHECK("knee_early knee", k.knee == 5);
      CHECK("knee_early cache_gb", NEAR(cg, 25.5)); }
    { seg s[] = {{1, 3000}, {19, 6000}, {20, 1500}};
      CHECK("knee_ramp call", feed(&k, s, 3) != 0);
      CHECK("knee_ramp", k.knee == 20); }
    { slc_knee_init(&k); int bad = 0;
      for (int i = 0; i < SLC_MAXS + 5; i++) {
          int r = slc_knee_add(&k, 100, i * 0.1);
          if (i < SLC_MAXS && r != 0) bad = 1;
          if (i >= SLC_MAXS && r != 2) bad = 1;
      }
      CHECK("knee_full", !bad && k.n == SLC_MAXS); }
    return 0;
}

/* a drop at the end of a run (F2, owner 2026-12-14) */
static int t_end(void)
{
    static slc_knee k;
    double cg, cm, am;
    /* a replay shaped like the owner's ADATA run (2 TB, 86 % full): 12.9 GB at 5 s, 22.3 at 10, 25.6 at 15, 28.9 at 20,
       31.4 at 24 s, where the write limit ended it. The drop starts at second 9; only 14 judged seconds are below, so the
       15-s rule never fires during the run */
    { seg s[] = {{5, 2580}, {3, 2340}, {1, 1300}, {1, 1050}, {10, 660}, {4, 630}};
      CHECK("adata no mid-run drop", feed(&k, s, 6) == 0 && !k.found && k.n == 24);
      CHECK("adata totals", fabs(k.gb[4] - 12.9) < 0.05 && fabs(k.gb[9] - 22.27) < 0.05 && fabs(k.gb[14] - 25.57) < 0.05
            && fabs(k.gb[19] - 28.87) < 0.05 && fabs(k.gb[23] - 31.39) < 0.05);
      CHECK("adata below 14", k.below == 14);
      CHECK("adata finish", slc_knee_finish(&k) == 1 && k.found && k.end);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("adata knee second 9", k.knee == 8);
      CHECK("adata cache 13-20 GB", cg >= 13 && cg <= 20 && fabs(cg - 19.92) < 0.01);
      CHECK("adata cache ~2.5 GB/s", cm > 2000 && cm < 3000 && NEAR(cm, (5 * 2580 + 3 * 2340) / 8.0));
      CHECK("adata after ~0.7 GB/s", am > 600 && am < 800 && NEAR(am, (1300 + 1050 + 10 * 660 + 4 * 630) / 16.0));
      CHECK("adata seen 16 s", NEAR(slc_knee_secs_from(&k, k.knee), 16));
      CHECK("adata finish twice", slc_knee_finish(&k) == 1 && k.knee == 8); }
    /* a partial last interval is never judged: 4 judged seconds + a 0.25 s tail stay "no drop found" (review 2) */
    { seg s[] = {{20, 2000}, {6, 1000}};
      feed(&k, s, 2);
      CHECK("tail not judged rc", slc_knee_add_part(&k, 1000, 46.25, 0.25) == 0 && k.n == 27 && k.below == 4);
      CHECK("tail not judged", slc_knee_finish(&k) == 0 && !k.found); }
    /* fewer than 5 judged seconds below at the end: still "no drop found" */
    { seg s[] = {{20, 2000}, {6, 1000}};   /* smoothing: the 6 slow seconds are judged below only from the 3rd -> 4 */
      feed(&k, s, 2);
      CHECK("end 4 below", k.below == 4);
      CHECK("end 4 not found", slc_knee_finish(&k) == 0 && !k.found && !k.end);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("end 4 result", NEAR(cg, -1) && NEAR(am, -1)); }
    { seg s[] = {{20, 2000}, {7, 1000}};   /* one more slow second: 5 judged below -> the drop at the end */
      feed(&k, s, 2);
      CHECK("end 5 below", k.below == 5);
      CHECK("end 5 found", slc_knee_finish(&k) == 1 && k.found && k.end && k.knee == 20);
      CHECK("end 5 seen 7 s", NEAR(slc_knee_secs_from(&k, k.knee), 7));
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("end 5 result", NEAR(cg, 40) && NEAR(cm, 2000) && NEAR(am, 1000)); }
    /* a kept partial tail after the judged seconds does not move a drop found at the end (re-check I-1: the knee was one
       second late, 51.4 GB at 2,446 MB/s): 20 s at 2,500, then 7 s at 1,375 -> knee 20, 50.0 GB, 2,500 -> 1,375 MB/s, the
       same with or without a 0.5 s tail at 1,375 */
    for (int tail = 0; tail < 2; tail++) {
        seg s[] = {{20, 2500}, {7, 1375}};
        feed(&k, s, 2);
        if (tail) CHECK("i1 tail kept, not judged", slc_knee_add_part(&k, 1375, k.gb[k.n - 1] + 0.6875, 0.5) == 0
                        && k.n == 28 && k.nj == 27 && k.below == 5);
        CHECK(tail ? "i1 tail found at the end" : "i1 found at the end", slc_knee_finish(&k) == 1 && k.found && k.end);
        CHECK(tail ? "i1 tail knee 20" : "i1 knee 20", k.knee == 20);
        slc_knee_result(&k, &cg, &cm, &am);
        CHECK(tail ? "i1 tail 50.0 GB at 2,500 MB/s" : "i1 50.0 GB at 2,500 MB/s", NEAR(cg, 50) && NEAR(cm, 2500));
        CHECK(tail ? "i1 tail after 1,375 MB/s" : "i1 after 1,375 MB/s", NEAR(am, 1375));
    }
    /* no drop (F3): the speed in the cache is the best 5 s, the speed at the end the last 5 s */
    { seg s[] = {{3, 1000}, {10, 3000}, {8, 2500}, {4, 1000}};
      feed(&k, s, 4);
      CHECK("f3 no drop", slc_knee_finish(&k) == 0 && !k.found);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("f3 best 5 s", NEAR(cm, 3000) && NEAR(cg, -1) && NEAR(am, -1));
      CHECK("f3 end 5 s", NEAR(slc_knee_end_mbs(&k), (2500 + 4 * 1000) / 5.0)); }
    { seg s[] = {{3, 1200}};   /* shorter than 5 s: both are the mean of the run */
      feed(&k, s, 1);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("f3 short", NEAR(cm, 1200) && NEAR(slc_knee_end_mbs(&k), 1200) && !slc_knee_has_best(&k)); }
    /* 4 whole seconds + a kept 0.6 s tail: 5 samples but no best 5 seconds (re-check M-2), so the mean of the run */
    { seg s[] = {{1, 400}, {3, 1000}};
      feed(&k, s, 2);
      CHECK("m2 tail kept", slc_knee_add_part(&k, 1000, k.gb[3] + 0.6, 0.6) == 0 && k.n == 5 && k.nj == 4);
      slc_knee_result(&k, &cg, &cm, &am);
      CHECK("m2 no best 5 s", !slc_knee_has_best(&k) && NEAR(cm, (400 + 3 * 1000 + 0.6 * 1000) / 4.6)); }
    { seg s[] = {{1, 400}, {4, 1000}};   /* 5 whole seconds: the best 5 s exist */
      feed(&k, s, 2);
      CHECK("m2 5 whole s", slc_knee_has_best(&k) && NEAR(k.ref, (400 + 4 * 1000) / 5.0)); }
    slc_knee_init(&k);
    CHECK("f3 empty", NEAR(slc_knee_end_mbs(&k), -1));
    /* a drop found mid-run is not "at the end" */
    { seg s[] = {{20, 6000}, {20, 1500}};
      feed(&k, s, 2);
      CHECK("mid-run not end", k.found && slc_knee_finish(&k) == 1 && !k.end && k.knee == 20); }
    /* a slowdown that recovered before the end is no drop */
    { seg s[] = {{20, 2000}, {8, 1000}, {3, 2000}};
      feed(&k, s, 3);
      CHECK("recovered", slc_knee_finish(&k) == 0 && !k.found); }
    /* too short a run for a reference: nothing */
    { seg s[] = {{3, 2000}};
      feed(&k, s, 1);
      CHECK("short run", slc_knee_finish(&k) == 0); }
    return 0;
}

/* the run's last, partial interval and the speed table (F4, owner 2026-12-14) */
static int t_tail_rows(void)
{
    static slc_knee k;
    int end[64]; double rm[64]; int nr;
    /* kept: a 0.5 s tail at 1000 MB/s after 4 s at 2000 is its own sample of 0.5 s; the means are time-weighted */
    slc_knee_init(&k);
    for (int i = 0; i < 4; i++) slc_knee_add(&k, 2000, (i + 1) * 2.0);
    CHECK("part kept rc", slc_knee_add_part(&k, 1000, 8.5, 0.5) == 0);
    CHECK("part kept", k.n == 5 && NEAR(k.len[4], 0.5) && NEAR(k.mbs[4], 1000) && NEAR(k.gb[4], 8.5));
    CHECK("part mean weighted", NEAR(slc_knee_mean(&k, 0, 5), (8000 + 500) / 4.5));
    /* merged: a 0.1 s tail joins the sample before it (1 s at 2000 + 0.1 s at 500 -> 1.1 s at 1863.6...) */
    slc_knee_init(&k);
    for (int i = 0; i < 4; i++) slc_knee_add(&k, 2000, (i + 1) * 2.0);
    CHECK("part merged rc", slc_knee_add_part(&k, 500, 8.05, 0.1) == 0);
    CHECK("part merged", k.n == 4 && NEAR(k.len[3], 1.1) && NEAR(k.mbs[3], 2050 / 1.1) && NEAR(k.gb[3], 8.05));
    /* the first sample is always kept, however short (the 64 MB real run is all tail) */
    slc_knee_init(&k);
    CHECK("part first", slc_knee_add_part(&k, 1500, 0.064, 0.04) == 0 && k.n == 1 && NEAR(k.len[0], 0.04) && NEAR(slc_knee_mean(&k, 0, 1), 1500));
    CHECK("part zero secs ignored", slc_knee_add_part(&k, 1500, 0.07, 0) == 0 && k.n == 1);
    /* a fast partial tail moves neither the reference ("the best 5 seconds") nor the count below (review 2: 2,600 before) */
    slc_knee_init(&k);
    for (int i = 0; i < 5; i++) slc_knee_add(&k, 1000, i + 1.0);
    CHECK("part not in ref", slc_knee_add_part(&k, 9000, 10.0, 0.5555) == 0 && NEAR(k.ref, 1000));
    { double cg, cm, am; slc_knee_result(&k, &cg, &cm, &am); CHECK("part best 5 s", NEAR(cm, 1000)); }
    /* the speed at the end covers at least 5 s of time: 0.5555 + 4 x 1 s is not enough, so all 5.5555 s */
    CHECK("end 5 s of time", NEAR(slc_knee_end_mbs(&k), (5000 + 9000 * 0.5555) / 5.5555));
    /* the owner's PNY run: 15 s around 3,000 MB/s, then a 0.76 s tail at 264 MB/s. The table's last row (0.76 s) is folded
       into the row before: no "264 MB/s" row, and that row is the average of its 5.76 s */
    slc_knee_init(&k);
    { double gb = 0;
      for (int i = 0; i < 15; i++) { double v = i < 5 ? 3252 : i < 10 ? 3099 : 2732; gb += v / 1000; slc_knee_add(&k, v, gb); }
      CHECK("pny tail", slc_knee_add_part(&k, 264, gb + 0.2, 0.76) == 0 && k.n == 16); }
    nr = slc_rows(&k, 5, end, rm, 64);
    CHECK("pny rows", nr == 3 && end[0] == 4 && end[1] == 9 && end[2] == 15);
    CHECK("pny rows speeds", NEAR(rm[0], 3252) && NEAR(rm[1], 3099) && NEAR(rm[2], (2732 * 5 + 264 * 0.76) / 5.76));
    for (int i = 0; i < nr; i++) CHECK("pny no 264 row", rm[i] > 2000);
    /* a last row of 2 s or more stays its own row */
    slc_knee_init(&k);
    for (int i = 0; i < 12; i++) slc_knee_add(&k, 1000 + i, i + 1.0);
    nr = slc_rows(&k, 5, end, rm, 64);
    CHECK("rows 12", nr == 3 && end[2] == 11 && NEAR(rm[2], 1010.5) && NEAR(rm[0], 1002));
    /* 11 samples: the last row (1 s) is folded into the one before (6 s, samples 5..10) */
    slc_knee_init(&k);
    for (int i = 0; i < 11; i++) slc_knee_add(&k, 1000 + i, i + 1.0);
    nr = slc_rows(&k, 5, end, rm, 64);
    CHECK("rows 11 folded", nr == 2 && end[1] == 10 && NEAR(rm[1], 1007.5));
    /* with a drop: rows end before the knee and at the knee; the knee row is never folded, nor anything into it */
    { seg s[] = {{20, 6000}, {40, 1500}};
      feed(&k, s, 2); }
    CHECK("rows knee found", k.found && k.knee == 20 && k.n == 60);
    nr = slc_rows(&k, 5, end, rm, 64);
    { int has19 = 0, has20 = 0;
      for (int i = 0; i < nr; i++) { if (end[i] == 19) has19 = 1; if (end[i] == 20) { has20 = 1; CHECK("rows knee single", end[i - 1] == 19 && NEAR(rm[i], 1500)); } }
      CHECK("rows knee cuts", has19 && has20 && end[nr - 1] == 59); }
    /* the knee is the last sample: that row stays (a short row, but it is the drop) */
    slc_knee_init(&k);
    for (int i = 0; i < 6; i++) slc_knee_add(&k, 1000, i + 1.0);
    k.found = 1; k.knee = 5;
    nr = slc_rows(&k, 5, end, rm, 64);
    CHECK("rows knee last", nr == 2 && end[0] == 4 && end[1] == 5);
    /* one sample after the knee row: not folded into the knee row */
    slc_knee_init(&k);
    for (int i = 0; i < 8; i++) slc_knee_add(&k, 1000, i + 1.0);
    k.found = 1; k.knee = 6;
    nr = slc_rows(&k, 5, end, rm, 64);
    CHECK("rows after knee", nr == 4 && end[1] == 5 && end[2] == 6 && end[3] == 7);
    return 0;
}

/* the per-second free-space rule (fix round 1) */
static int t_space(void)
{
    const double M = 1048576.0, W = 500e9, MG = 200e9;
    double lim; int use;
    /* lowered while another program fills the drive, then raised again when it frees the space */
    CHECK("space_lowered", slc_space_step(100e9, 100e9 + 8 * M, 0, 0, 350e9, MG, W, &lim, &use) == SLC_SP_GO && NEAR(lim, 250e9) && use == 1);
    CHECK("space_recovered", slc_space_step(120e9, 120e9 + 8 * M, 0, 0, 700e9, MG, W, &lim, &use) == SLC_SP_GO && NEAR(lim, W));
    /* held at the margin: free space still >= the margin, it cannot write another MiB -> the most it may write, not LOW */
    CHECK("space_held_margin", slc_space_step(250e9, 250e9, 1, 1, MG + 0.5 * M, MG, W, &lim, &use) == SLC_SP_LIMIT && use == 0 && NEAR(lim, 250e9 + 0.5 * M));
    /* held near the cap (a plan limited by free space, at its natural end) */
    CHECK("space_held_cap", slc_space_step(W - 4 * M, W - 4 * M, 1, 1, MG + 0.5 * M, MG, W, &lim, &use) == SLC_SP_LIMIT && use == 0);
    CHECK("space_held_room_left", slc_space_step(W - 4 * M, W - 4 * M, 1, 1, MG + 10 * M, MG, W, &lim, &use) == SLC_SP_GO && NEAR(lim, W));
    /* held earlier in this second but writing again now: go on, but the second is not a speed sample */
    CHECK("space_seen_not_now", slc_space_step(300e9, 300e9 + 8 * M, 0, 1, 600e9, MG, W, &lim, &use) == SLC_SP_GO && use == 0);
    /* LOW only below the margin; a value that is not a number fails closed */
    CHECK("space_low", slc_space_step(300e9, 300e9, 0, 0, MG - 1e9, MG, W, &lim, &use) == SLC_SP_LOW && NEAR(lim, 300e9));
    CHECK("space_at_margin_not_low", slc_space_step(300e9, 300e9 + 8 * M, 0, 0, MG, MG, W, &lim, &use) == SLC_SP_GO && NEAR(lim, 300e9));
    CHECK("space_nan", slc_space_step(300e9, 300e9, 0, 0, NAN, MG, W, &lim, &use) == SLC_SP_LOW);
    CHECK("space_never_below_done", slc_space_step(300e9, 300e9, 0, 0, MG + 1e9, MG, 100e9, &lim, &use) == SLC_SP_GO && NEAR(lim, 300e9));
    /* an idle writer never feeds 0 MB/s into the drop detector: 20 s at 6000 MB/s, then 30 held seconds */
    {
        static slc_knee k;
        int fed_drop = 0;
        slc_knee_init(&k);
        for (int i = 0; i < 20; i++) slc_knee_add(&k, 6000, (i + 1) * 6.0);
        for (int i = 0; i < 30; i++) {
            slc_space_step(120e9, 120e9, 1, 1, MG + 400e9, MG, W, &lim, &use);
            if (use && slc_knee_add(&k, 0, 120) == 1) fed_drop = 1;
        }
        CHECK("space_idle_no_false_drop", !fed_drop && !k.found && k.n == 20);
        /* the same 30 seconds fed as 0 MB/s would have been a false drop: the rule above is what prevents it */
        for (int i = 0; i < 30; i++) if (slc_knee_add(&k, 0, 120) == 1) fed_drop = 1;
        CHECK("space_idle_would_drop", fed_drop);
    }
    return 0;
}

static int t_parsers(void)
{
    CHECK("hmpre", slc_parse_hmpre("vid       : 0x1cc1\nhmpre     : 16384\nhmmin     : 8192\n") == 16384);
    CHECK("hmpre none", slc_parse_hmpre("vid : 0x1cc1\nhmmin : 8192\n") == -1);
    CHECK("hmpre zero", slc_parse_hmpre("hmpre : 0\n") == 0);
    CHECK("hmpre leading zero is decimal", slc_parse_hmpre("hmpre : 010\n") == 10);
    CHECK("hmpre hex text refused", slc_parse_hmpre("hmpre : 0x10\n") == -1);
    CHECK("hmpre trailing junk refused", slc_parse_hmpre("hmpre : 16384abc\n") == -1);
    CHECK("hmpre CRLF", slc_parse_hmpre("hmpre : 16384\r\n") == 16384);
    CHECK("hmpre at end without newline", slc_parse_hmpre("hmpre : 8") == 8);
    const char *log =
        "[    1.0] nvme nvme1: allocated 40 MiB host memory buffer (10 segments).\n"
        "[    1.1] nvme nvme0: pci function 0000:01:00.0\n"
        "[    1.2] nvme nvme3: allocated 40 MiB host memory buffer (10 segments).\n";
    CHECK("hmb_log nvme1", slc_parse_hmb_log(log, "nvme1") == 40);
    CHECK("hmb_log nvme0", slc_parse_hmb_log(log, "nvme0") == -1);
    CHECK("hmb_log nvme3", slc_parse_hmb_log(log, "nvme3") == 40);
    CHECK("hmb_log nvme", slc_parse_hmb_log("nvme nvme10: allocated 64 MiB host memory buffer\n", "nvme1") == -1);
    CHECK("hmb_log last", slc_parse_hmb_log("nvme nvme1: allocated 40 MiB host memory buffer\nnvme nvme1: allocated 64 MiB host memory buffer\n", "nvme1") == 64);
    return 0;
}

static int t_dram(void)
{
    char o[200];
    slc_dram_line(1, 16384, -1, o, sizeof o);
    CHECK("dram hmpre", strstr(o, "64 MiB") && strstr(o, "HMPRE 16384 x 4 KiB") && !strncmp(o, "DRAM-less: borrows 64 MiB", 25));
    slc_dram_line(1, 0, -1, o, sizeof o);
    CHECK("dram own", strcmp(o, "doesn't use system memory as a cache (HMB); likely has its own DRAM (HMPRE = 0)") == 0);
    slc_dram_line(1, -1, 40, o, sizeof o);
    CHECK("dram log", strstr(o, "40 MiB") && strstr(o, "kernel log"));
    slc_dram_line(0, -1, -1, o, sizeof o);
    CHECK("dram not nvme", strstr(o, "not checked") != NULL);
    slc_dram_line(1, -1, -1, o, sizeof o);
    CHECK("dram unknown", !strncmp(o, "unknown (needs root", 19));
    slc_dram_line(1, 16384, -1, o, 10);
    CHECK("dram truncates", strlen(o) == 9);
    return 0;
}

static void mk(const char *a, const char *b, const char *c)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", a, b); mkdir(p, 0700);
    if (c) { snprintf(p, sizeof p, "%s/%s/%s", a, b, c); mkdir(p, 0700); }
}

static int t_btrfs(void)
{
    char root[] = "/tmp/slc_unit_XXXXXX";
    if (!mkdtemp(root)) { printf("FAIL mkdtemp\n"); return 1; }
    char fs[512], p[600];
    snprintf(fs, sizeof fs, "%s/fs", root); mkdir(fs, 0700);
    mk(fs, "AAAA", NULL); mk(fs, "AAAA/devices", NULL); mk(fs, "AAAA/devices", "nvme1n1p1"); mk(fs, "AAAA/devices", "nvme0n1p2");
    mk(fs, "BBBB", NULL); mk(fs, "BBBB/devices", NULL); mk(fs, "BBBB/devices", "sda1");
    char out[8][64];
    int n = slc_btrfs_members(fs, "nvme1n1p1", out, 8);
    int ok = n == 2 && !strcmp(out[0], "nvme0n1p2") && !strcmp(out[1], "nvme1n1p1");
    int n1 = slc_btrfs_members(fs, "sda1", out, 8);
    ok = ok && n1 == 1 && !strcmp(out[0], "sda1");
    ok = ok && slc_btrfs_members(fs, "nvme9n1", out, 8) == 0;
    ok = ok && slc_btrfs_members("/nonexistent-slc-dir", "sda1", out, 8) == 0;
    ok = ok && slc_btrfs_members(fs, "nvme1n1p1", out, 1) == 1;
    const char *rm[] = {"AAAA/devices/nvme1n1p1", "AAAA/devices/nvme0n1p2", "AAAA/devices", "AAAA", "BBBB/devices/sda1", "BBBB/devices", "BBBB", NULL};
    for (int i = 0; rm[i]; i++) { snprintf(p, sizeof p, "%s/%s", fs, rm[i]); rmdir(p); }
    rmdir(fs); rmdir(root);
    CHECK("btrfs_members", ok);
    return 0;
}

int main(void)
{
    if (t_plan() || t_knee() || t_end() || t_tail_rows() || t_space() || t_parsers() || t_dram() || t_btrfs()) return 1;
    printf("slc_unit: all checks passed\n");
    return 0;
}
