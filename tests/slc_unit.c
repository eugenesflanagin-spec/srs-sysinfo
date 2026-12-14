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
    CHECK("plan_big margin", NEAR(p.margin_b, 200e9));
    CHECK("plan_big write", NEAR(p.write_b, 512e9));
    CHECK("plan_big pct", NEAR(p.used_pct, 50));
    CHECK("plan_small_ok", slc_plan_make(100e9, 30e9, 70e9, 0, SLC_MIN_B, &p, why, sizeof why) == 1);
    CHECK("plan_small margin", NEAR(p.margin_b, 20e9));
    CHECK("plan_small write", NEAR(p.write_b, 10e9));
    CHECK("plan_refused", slc_plan_make(100e9, 22e9, 78e9, 0, SLC_MIN_B, &p, why, sizeof why) == 0);
    CHECK("plan_refused 24 GB", strstr(why, "24 GB") != NULL);
    CHECK("plan_refused 22 GB free", strstr(why, "22 GB free") != NULL);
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
    CHECK("dram own", strstr(o, "has its own DRAM cache") != NULL);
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
    if (t_plan() || t_knee() || t_parsers() || t_dram() || t_btrfs()) return 1;
    printf("slc_unit: all checks passed\n");
    return 0;
}
