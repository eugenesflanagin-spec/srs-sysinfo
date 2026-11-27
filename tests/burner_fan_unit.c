/* tests/burner_fan_unit.c - SRS Burner's fan rules (burner_fan.c) and the read-only comfort features' pure parts
 * (burner_live.c: "limited by", the CSV text, the sample sets, the launch-option text), alone. No card, no service, no
 * GPU: the fan files are the texts amdgpu prints (one real RX 9070 XT's, read only), the gpu_metrics blobs are the
 * Big Top's fixture of that card and made-up ones.
 *
 *   tests/burner_fan_unit SRCDIR SCRATCH
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_fan.h"
#include "burner_live.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok    %s\n", what); else { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static const char *CURVE = "OD_FAN_CURVE:\n0: 25C 15%\n1: 39C 19%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\n"
                           "FAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n";

static int check(const char *pts, char *why, size_t n)
{
    bf_curve c;
    bf_pt p[BF_MAX_PTS];
    int np;
    bf_parse_curve(CURVE, &c);
    if (bf_parse_points(pts, p, BF_MAX_PTS, &np, why, n)) return -2;
    return bf_check_curve(&c, p, np, why, n);
}

int main(int argc, char **argv)
{
    bf_curve c;
    bf_value v;
    bf_pt p[BF_MAX_PTS];
    char why[400], b[400];
    int np, i;
    const char *src = argc > 1 ? argv[1] : ".", *scr = argc > 2 ? argv[2] : "/tmp";

    puts("== the fan files as amdgpu prints them (smu_v14_0_2_ppt.c)");
    CHECK(!bf_parse_curve(CURVE, &c) && c.n == 5 && c.p[0].t_c == 25 && c.p[0].pct == 15 && c.p[4].t_c == 80 && c.p[4].pct == 100 &&
          c.t_lo == 25 && c.t_hi == 100 && c.s_lo == 15 && c.s_hi == 100, "fan_curve: five points and the driver's range");
    CHECK(bf_parse_curve("OD_FAN_CURVE:\n1: 25C 15%\n", &c), "points must be numbered 0, 1, 2, ... in order");
    CHECK(bf_parse_curve("OD_FAN_CURVE:\n0: 25C 15 %\n", &c), "\"15 %\" (a space) is not amdgpu's text");
    CHECK(bf_parse_curve("OD_FAN_CURVE:\nOD_RANGE:\n", &c), "no point: not a curve");
    CHECK(bf_parse_curve("FAN_MINIMUM_PWM:\n15\n", &c), "another fan file is not a curve");
    CHECK(bf_parse_curve("OD_FAN_CURVE:\n0: 25C 15%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C\n", &c), "a broken range line: not read");
    CHECK(bf_parse_curve("OD_FAN_CURVE:\n0: 9999999C 15%\n", &c), "a number of more than 6 digits: not read");
    CHECK(!bf_parse_value("FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &v) && v.have && v.v == 1 && v.lo == 0 && v.hi == 1,
          "fan_zero_rpm_enable: 1, range 0 .. 1");
    CHECK(!bf_parse_value("FAN_ZERO_RPM_STOP_TEMPERATURE:\n30\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n", "FAN_ZERO_RPM_STOP_TEMPERATURE", "ZERO_RPM_STOP_TEMPERATURE", &v) &&
          v.v == 30 && v.lo == 30 && v.hi == 80, "fan_zero_rpm_stop_temperature: 30, range 30 .. 80");
    CHECK(bf_parse_value("FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 0 1\n", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &v), "  ... another file's range word: not read");
    CHECK(bf_parse_value("FAN_ZERO_RPM_ENABLE:\n-1\n", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &v), "  ... a negative value: not read");

    puts("== a curve as the user gives it");
    CHECK(!bf_parse_points("35:30,47:34,60:58,72:81,85:100", p, BF_MAX_PTS, &np, why, sizeof why) && np == 5 && p[2].t_c == 60 && p[2].pct == 58, "35:30,47:34,60:58,72:81,85:100");
    CHECK(!strcmp(bf_points_text(p, np, b, sizeof b), "35:30,47:34,60:58,72:81,85:100"), "  ... as text again");
    CHECK(!strcmp(bf_points_words(p, 2, b, sizeof b), "35 C 30 %, 47 C 34 %"), "  ... in words");
    {
        static const char *bad[] = { "", "35", "35:", ":30", "35:30,", ",35:30", "35:30 ,47:34", "35:30;47:34", "35:256", "-5:30", "35:30,47:34,1:1,2:2,3:3,4:4,5:5,6:6,7:7" };
        int k, all = 1;
        for (k = 0; k < (int)(sizeof bad / sizeof bad[0]); k++) if (!bf_parse_points(bad[k], p, BF_MAX_PTS, &np, why, sizeof why)) { printf("        read: '%s'\n", bad[k]); all = 0; }
        CHECK(all, "11 broken curve texts are refused (empty, a missing number, a trailing comma, a space, 256 %, a minus, 9 points)");
    }

    puts("== SRS's fan rules: a safe minimum, the floor line, full speed at 85 C or lower");
    CHECK(bf_floor_pct(25) == 15 && bf_floor_pct(40) == 15 && bf_floor_pct(41) == 17 && bf_floor_pct(60) == 53 && bf_floor_pct(70) == 72 &&
          bf_floor_pct(84) == 99 && bf_floor_pct(85) == 100 && bf_floor_pct(100) == 100, "the floor line: 15 % up to 40 C, 53 % at 60 C, 72 % at 70 C, 100 % from 85 C (rounded up)");
    CHECK(!check("25:15,39:19,56:60,70:85,80:100", why, sizeof why), "the curve one RX 9070 XT showed (LACT may have set it; not known to be the factory curve) keeps the rules");
    CHECK(!check("35:30,47:34,60:58,72:81,85:100", why, sizeof why), "SRS's suggestion keeps them");
    CHECK(check("25:14,39:19,56:60,70:85,80:100", why, sizeof why) == -1 && strstr(why, "outside the driver's range"), "14 % (below the driver's 15 %): refused");
    CHECK(check("35:30,47:34,70:40,72:81,85:100", why, sizeof why) == -1 && strstr(why, "too slow") && strstr(why, "72 %"), "40 % at 70 C (the line: 72 %): too slow");
    CHECK(check("35:30,47:34,70:71,72:81,85:100", why, sizeof why) == -1, "  ... 71 % at 70 C too");
    CHECK(!check("35:30,47:34,70:72,72:81,85:100", why, sizeof why), "  ... 72 % at 70 C is on the line: allowed");
    CHECK(check("35:30,47:34,60:58,72:81,80:99", why, sizeof why) == -1 && strstr(why, "last point"), "the last point at 99 %: refused (full speed from there up)");
    CHECK(check("35:30,47:34,60:58,75:85,86:100", why, sizeof why) == -1 && strstr(why, "85 C or lower"), "full speed only at 86 C: refused");
    CHECK(!check("30:30,40:40,50:60,60:80,70:100", why, sizeof why), "full speed already at 70 C: allowed (the safe side)");
    CHECK(check("35:30,47:34,60:58,72:50,85:100", why, sizeof why) == -1 && strstr(why, "never gets slower"), "a slower point after a faster one: refused");
    CHECK(check("35:30,47:34,47:58,72:81,85:100", why, sizeof why) == -1 && strstr(why, "must be higher"), "two points at 47 C: refused");
    CHECK(check("35:30,47:34,60:58,85:100", why, sizeof why) == -1 && strstr(why, "has 5 points"), "4 points for a curve of 5: refused (always all of them)");
    CHECK(check("35:30,47:34,60:58,72:81,85:100,90:100", why, sizeof why) == -1, "6 points for a curve of 5: refused");
    CHECK(check("101:100,102:100,103:100,104:100,105:100", why, sizeof why) == -1 && strstr(why, "outside the driver's range"), "above the driver's 100 C: refused");
    {
        bf_curve k;
        bf_pt q[5] = { { 35, 30 }, { 47, 34 }, { 60, 58 }, { 72, 81 }, { 85, 100 } };
        bf_parse_curve("OD_FAN_CURVE:\n0: 25C 15%\n1: 39C 19%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\n", &k);
        CHECK(bf_check_curve(&k, q, 5, why, sizeof why) == -1 && strstr(why, "range"), "a card that shows no range: refused (never \"no limit\")");
        bf_parse_curve("OD_FAN_CURVE:\n0: 25C 15%\n1: 39C 19%\n2: 56C 60%\n3: 70C 85%\n4: 80C 90%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 90%\n", &k);
        CHECK(bf_check_curve(&k, q, 5, why, sizeof why) == -1 && strstr(why, "at most 90 %"), "a driver that allows at most 90 %: no curve (it could not reach full speed)");
        CHECK(bf_check_curve(NULL, q, 5, why, sizeof why) == -1, "no curve file: refused");
    }
    {   /* the rule holds between the points too: the firmware draws straight lines, the floor line bends upward only */
        int t, ok = 1;
        bf_pt q[5] = { { 40, 15 }, { 50, 34 }, { 65, 63 }, { 75, 82 }, { 85, 100 } };
        bf_parse_curve(CURVE, &c);
        CHECK(!bf_check_curve(&c, q, 5, why, sizeof why), "a curve right on the floor line's points: allowed");
        for (t = 40; t <= 85; t++) {
            int k = 0;
            double s;
            while (k < 4 && t > q[k + 1].t_c) k++;
            s = q[k].pct + (double)(q[k + 1].pct - q[k].pct) * (t - q[k].t_c) / (q[k + 1].t_c - q[k].t_c);
            if (s + 1e-9 < bf_floor_pct(t) - 1) ok = 0;   /* (the line is rounded up; the straight pieces may lie within its rounding) */
        }
        CHECK(ok, "  ... and every temperature between them stays on or above the line (within its rounding)");
    }
    bf_parse_points("35:30,47:34,60:58,72:81,85:100", p, BF_MAX_PTS, &np, why, sizeof why);
    CHECK(bf_full_c(p, np) == 85, "the typed number: the temperature where the curve reaches 100 % (85)");
    bf_parse_points("30:30,40:40,50:60,60:100,70:100", p, BF_MAX_PTS, &np, why, sizeof why);
    CHECK(bf_full_c(p, np) == 60, "  ... the FIRST 100 % point (60 C)");
    bf_parse_curve(CURVE, &c);
    bf_parse_points("25:15,39:19,56:60,70:85,80:100", p, BF_MAX_PTS, &np, why, sizeof why);
    CHECK(bf_curve_is(&c, p, np) && !bf_curve_is(&c, p, np - 1), "the read-back compares every point");
    bf_suggest(&c, p, &np);
    CHECK(np == 5 && !strcmp(bf_points_text(p, np, b, sizeof b), "35:30,47:34,60:58,72:81,85:100") && !bf_check_curve(&c, p, np, why, sizeof why), "SRS's suggestion for the card: 35:30,47:34,60:58,72:81,85:100, inside its own rules");

    puts("== zero RPM");
    {
        bf_value en, st;
        bf_parse_value("FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &en);
        bf_parse_value("FAN_ZERO_RPM_STOP_TEMPERATURE:\n30\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n", "FAN_ZERO_RPM_STOP_TEMPERATURE", "ZERO_RPM_STOP_TEMPERATURE", &st);
        CHECK(!bf_check_zero(&en, &st, 0, BF_NONE, why, sizeof why) && !bf_check_zero(&en, &st, 1, 45, why, sizeof why) && !bf_check_zero(&en, &st, 1, 50, why, sizeof why),
              "off, on at 45 C, on at 50 C: allowed");
        CHECK(bf_check_zero(&en, &st, 1, 51, why, sizeof why) == -1 && strstr(why, "highest"), "51 C: above SRS's 50 C");
        CHECK(bf_check_zero(&en, &st, 1, 29, why, sizeof why) == -1 && strstr(why, "30 to 80"), "29 C: below the driver's range");
        CHECK(bf_check_zero(&en, &st, 2, BF_NONE, why, sizeof why) == -1, "2: not on or off");
        CHECK(bf_check_zero(&en, NULL, 1, 40, why, sizeof why) == -1, "a stop temperature on a card without the file: refused");
        en.hi = 0;
        CHECK(bf_check_zero(&en, &st, 1, BF_NONE, why, sizeof why) == -1, "a driver whose range allows only off: on is refused");
    }

    puts("== \"limited by\" (gpu_metrics, read only)");
    {
        char path[600], w[100], nm[200];
        unsigned char blob[4096];
        FILE *f;
        size_t n;
        snprintf(path, sizeof path, "%s/tests/gpu_top_fixtures/rx9070xt/sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/0000:03:00.0/gpu_metrics", src);
        f = fopen(path, "rb");
        n = f ? fread(blob, 1, sizeof blob, f) : 0;
        if (f) fclose(f);
        bl_limited(blob, n, w, sizeof w, nm, sizeof nm);
        CHECK(n == 120 && (strstr(w, "nothing") || strstr(w, "power") || strstr(w, "temperature") || strstr(w, "current")), "the Big Top's RX 9070 XT fixture (v1.3): read");
        printf("        (it says: %s%s%s)\n", w, nm[0] ? " - " : "", nm);
        memset(blob, 0xff, 120);
        blob[0] = 120; blob[1] = 0; blob[2] = 1; blob[3] = 3;
        blob[6] = 95; blob[7] = 0;                          /* hotspot 95 C (amdgpu_top ignores TEMP_HOTSPOT below 90 C) */
        memset(blob + 112, 0, 8);
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "nothing holds it back") && !nm[0], "no bit on: \"nothing holds it back\"");
        blob[112] = 1;                                      /* PPT0 */
        blob[112 + 4] = 1 << 4;                             /* bit 36: TEMP_HOTSPOT */
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "power, temperature") && !strcmp(nm, "PPT0, TEMP_HOTSPOT"), "PPT0 + TEMP_HOTSPOT: \"power, temperature\"");
        memset(blob + 112, 0, 8);
        blob[112 + 2] = 1;                                  /* bit 16: TDC_GFX */
        blob[112 + 7] = 1;                                  /* bit 56: PPM */
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "current, other (the firmware's own reasons)"), "TDC_GFX + PPM: \"current, other\"");
        blob[6] = 70;
        memset(blob + 112, 0, 8);
        blob[112 + 4] = 1 << 4;
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "nothing holds it back"), "TEMP_HOTSPOT at 70 C: ignored, as amdgpu_top does (SMU 13 sets it nearly always)");
        bl_limited(blob, 3, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "a blob too short: \"not reported\" (never \"nothing\")");
        blob[2] = 9;
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "a layout SRS does not know: \"not reported\"");
        blob[2] = 1; blob[3] = 0; blob[0] = 80;             /* v1.0 has no indep_throttle_status */
        bl_limited(blob, 80, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "v1.0 (no indep_throttle_status): \"not reported\"");
        bl_limited(NULL, 0, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "no file: \"not reported\"");
    }

    puts("== CSV, sample sets, the launch-option text");
    bl_csv_text("=HYPERLINK(1)", b, sizeof b); CHECK(!strcmp(b, "'=HYPERLINK(1)"), "a text starting with = gets a ' (no formula in a spreadsheet)");
    bl_csv_text("-1", b, sizeof b); CHECK(!strcmp(b, "'-1"), "  ... - too");
    bl_csv_text("a, \"b\"", b, sizeof b); CHECK(!strcmp(b, "\"a, \"\"b\"\"\""), "a comma and quotes: quoted, quotes doubled");
    bl_csv_text("a\nb", b, sizeof b); CHECK(!strcmp(b, "\"a b\""), "a line break: quoted, made a space");
    {
        bl_sample s[3];
        bl_set set;
        char dir[600], path[700], names[8][BL_SET_NAME + 1];
        memset(s, 0, sizeof s);
        for (i = 0; i < 3; i++) { s[i].t_s = i; s[i].clock_mhz = 2800 + i; s[i].vddgfx_mv = 900 + i; s[i].junction_c = s[i].edge_c = s[i].mem_c = s[i].power_w = s[i].fan_rpm = -1; s[i].fan_pct = -1; snprintf(s[i].limited, sizeof s[i].limited, "power"); }
        s[1].vddgfx_mv = -1;   /* not reported: left out of the set */
        snprintf(dir, sizeof dir, "%s/burner-samples-%d", scr, (int)getpid());
        CHECK(!bl_set_save(dir, "before (stock)", s, 3, path, sizeof path, why, sizeof why), "a sample set kept under its name");
        CHECK(bl_set_save(dir, "before (stock)", s, 3, path, sizeof path, why, sizeof why) == -1 && strstr(why, "exists already"), "  ... the same name again: refused (never written over)");
        CHECK(bl_set_save(dir, "../x", s, 3, path, sizeof path, why, sizeof why) == -1 && bl_set_save(dir, ".hidden", s, 3, path, sizeof path, why, sizeof why) == -1 &&
              bl_set_save(dir, "", s, 3, path, sizeof path, why, sizeof why) == -1, "  ... names with / or a leading dot, or empty: refused");
        snprintf(path, sizeof path, "%s/before (stock).csv", dir);
        CHECK(!bl_set_load(path, &set, why, sizeof why) && set.n == 2 && set.mhz[0] == 2800 && set.mv[1] == 902, "  ... read back: the samples with both a clock and a voltage (2 of 3)");
        CHECK(bl_set_list(dir, names, 8) == 1 && !strcmp(names[0], "before (stock)"), "  ... listed");
        unlink(path);
        rmdir(dir);
    }
    {
        char st[400], wr[400];
        CHECK(!bl_launch_text("sysreport-search", "Game (quiet) 1", st, sizeof st, wr, sizeof wr, why, sizeof why) &&
              !strcmp(st, "sysreport-search burner profile apply 'Game (quiet) 1' --until-exit --yes -- %command%") &&
              !strcmp(wr, "sysreport-search burner profile apply 'Game (quiet) 1' --until-exit --yes --"), "the launch text: the Steam line and the wrapper, the name in single quotes");
        CHECK(bl_launch_text("sysreport-search", "it's", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1 &&
              bl_launch_text("sysreport-search", "a;rm", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1 &&
              bl_launch_text("sysreport-search", "$(x)", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1 &&
              bl_launch_text("sysreport-search", "-x", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1, "  ... a name with ' ; $ ( or a leading -: refused, never quoted wrongly");
        CHECK(bl_launch_text("/a b/SRS.AppImage", "x", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1, "  ... a program path with a space: refused");
    }
    if (fails) { printf("burner_fan_unit: %d FAILED\n", fails); return 1; }
    puts("burner_fan_unit: all ok");
    return 0;
}
