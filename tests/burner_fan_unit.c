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
#include "tjson.h"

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

    puts("== the first point (3.0 phase 10 triple check, M2)");
    CHECK(check("81:100,82:100,83:100,84:100,85:100", why, sizeof why) == -1 && strstr(why, "first point"), "81:100,82:100,... : refused (nothing below 81 C would be set)");
    CHECK(check("41:30,47:34,60:58,72:81,85:100", why, sizeof why) == -1 && strstr(why, "40 C or lower"), "a first point at 41 C: refused (40 C or lower)");
    CHECK(!check("40:30,47:34,60:58,72:81,85:100", why, sizeof why), "a first point at 40 C: allowed");
    CHECK(!check("25:15,39:19,56:60,70:85,80:100", why, sizeof why), "the curve one RX 9070 XT showed (25:15,39:19,56:60,70:85,80:100): inside the rules");
    {
        bf_curve k;
        bf_pt q[5] = { { 45, 40 }, { 55, 45 }, { 65, 65 }, { 75, 85 }, { 85, 100 } };
        bf_parse_curve("OD_FAN_CURVE:\n0: 45C 30%\n1: 55C 40%\n2: 65C 60%\n3: 75C 80%\n4: 85C 100%\nOD_RANGE:\n"
                       "FAN_CURVE(hotspot temp): 45C 100C\nFAN_CURVE(fan speed): 15% 100%\n", &k);
        CHECK(!bf_check_curve(&k, q, 5, why, sizeof why), "a driver whose lowest temperature is 45 C: a first point at 45 C is allowed");
        q[0].t_c = 46;
        CHECK(bf_check_curve(&k, q, 5, why, sizeof why) == -1 && strstr(why, "45 C or lower"), "  ... at 46 C: refused");
        bf_parse_curve("OD_FAN_CURVE:\n0: 0C 0%\n1: 0C 0%\n2: 0C 0%\n3: 0C 0%\n4: 0C 0%\nOD_RANGE:\n"
                       "FAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n", &k);
        CHECK(bf_curve_all_zero(&k) && !bf_curve_all_zero(&c), "the all-zero curve RDNA 3 shows is told apart");
    }

    puts("== zero RPM");
    {
        bf_value en, st;
        bf_parse_value("FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &en);
        bf_parse_value("FAN_ZERO_RPM_STOP_TEMPERATURE:\n30\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n", "FAN_ZERO_RPM_STOP_TEMPERATURE", "ZERO_RPM_STOP_TEMPERATURE", &st);
        CHECK(!bf_check_zero(&en, &st, 0, BF_NONE, why, sizeof why) && !bf_check_zero(&en, &st, 1, 45, why, sizeof why) && !bf_check_zero(&en, &st, 1, 50, why, sizeof why),
              "off, on at 45 C, on at 50 C: allowed");
        CHECK(bf_check_zero(&en, &st, 1, 51, why, sizeof why) == BF_UNSAFE && strstr(why, "highest"), "51 C: above SRS's 50 C (BF_UNSAFE: fan-unsafe)");
        /* 3.0 phase 10 triple check (H1): turning it on without a stop temperature keeps the card's own - it must be known and 50 C or lower */
        CHECK(!bf_check_zero(&en, &st, 1, BF_NONE, why, sizeof why), "on without a stop temperature, the card's own is 30 C: allowed");
        st.v = 70;
        CHECK(bf_check_zero(&en, &st, 1, BF_NONE, why, sizeof why) == BF_UNSAFE && strstr(why, "70 C"), "  ... the card's own is 70 C (left by another program): refused (fan-unsafe), says 70 C");
        CHECK(!bf_check_zero(&en, &st, 1, 45, why, sizeof why), "  ... with a stop temperature of 45 C given: allowed (that one will be in force)");
        CHECK(!bf_check_zero(&en, &st, 0, BF_NONE, why, sizeof why), "  ... off: allowed (the stop temperature does not matter then)");
        st.v = 50;
        CHECK(!bf_check_zero(&en, &st, 1, BF_NONE, why, sizeof why), "  ... the card's own is 50 C: allowed");
        st.v = 30;
        CHECK(bf_check_zero(&en, NULL, 1, BF_NONE, why, sizeof why) == BF_UNSAFE && strstr(why, "not known"), "on, and the card has no stop temperature file (or it cannot be read): refused");
        CHECK(!bf_check_zero(&en, NULL, 0, BF_NONE, why, sizeof why), "  ... off without the file: allowed");
        /* a curve while zero RPM is on with an unsafe stop temperature: refused (H1, the curve path) */
        CHECK(!bf_check_curve_zero(0, NULL, 0, NULL, why, sizeof why), "a curve on a card without zero-RPM files: allowed");
        CHECK(!bf_check_curve_zero(1, &en, 1, &st, why, sizeof why), "a curve while zero RPM is on below 30 C: allowed");
        st.v = 70;
        CHECK(bf_check_curve_zero(1, &en, 1, &st, why, sizeof why) == BF_UNSAFE && strstr(why, "70 C"), "a curve while zero RPM is on below 70 C: refused");
        CHECK(bf_check_curve_zero(1, &en, 0, NULL, why, sizeof why) == BF_UNSAFE && strstr(why, "not known"), "  ... on with no stop temperature file: refused");
        CHECK(bf_check_curve_zero(1, &en, -1, &st, why, sizeof why) == BF_UNSAFE, "  ... on with a stop temperature file that cannot be read: refused");
        CHECK(bf_check_curve_zero(-1, &en, 1, &st, why, sizeof why) == BF_UNSAFE, "  ... a zero-RPM file that cannot be read: refused");
        en.v = 0;
        CHECK(!bf_check_curve_zero(1, &en, 1, &st, why, sizeof why), "  ... zero RPM off (stop 70 C does not matter): allowed");
        en.v = 1;
        st.v = 30;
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
        memset(blob, 0xff, 120);
        blob[0] = 0xff; blob[1] = 0xff; blob[2] = 1; blob[3] = 3;   /* size 65535 on a 120-byte v1.3 blob (3.0 phase 10 triple check, L10) */
        memset(blob + 112, 0, 8);
        bl_limited(blob, 120, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "a header size (65535) that is not the bytes read (120): \"not reported\"");
        blob[0] = 120; blob[1] = 0;
        bl_limited(blob, 200, w, sizeof w, nm, sizeof nm);
        CHECK(!strcmp(w, "not reported"), "  ... size 120 in 200 bytes read: \"not reported\"");
    }

    puts("== CSV, sample sets, the launch-option text");
    bl_csv_text("=HYPERLINK(1)", b, sizeof b); CHECK(!strcmp(b, "'=HYPERLINK(1)"), "a text starting with = gets a ' (no formula in a spreadsheet)");
    bl_csv_text("-1", b, sizeof b); CHECK(!strcmp(b, "'-1"), "  ... - too");
    bl_csv_text("a, \"b\"", b, sizeof b); CHECK(!strcmp(b, "\"a, \"\"b\"\"\""), "a comma and quotes: quoted, quotes doubled");
    bl_csv_text("a\nb", b, sizeof b); CHECK(!strcmp(b, "\"a b\""), "a line break: quoted, made a space");
    bl_csv_text("\t=1+2", b, sizeof b); CHECK(b[0] == '\'' && !strchr(b, '\t'), "a leading tab: a ' in front, the tab made a space (3.0 phase 10 triple check)");
    {
        char q[200], cell[300];
        int k2, nq = 0;
        memset(q, '"', 199); q[199] = 0;
        bl_csv_text(q, cell, sizeof cell);
        for (k2 = 0; cell[k2]; k2++) nq += cell[k2] == '"';
        CHECK(cell[0] == '"' && cell[strlen(cell) - 1] == '"' && nq % 2 == 0 && strlen(cell) < sizeof cell, "199 quotes in a 300-byte cell: cut, but the closing quote is kept (an even count)");
        bl_csv_text("a,b", cell, 4); CHECK(!strcmp(cell, "\"a\""), "  ... a 4-byte cell: \"a\" (never an open quote)");
    }
    puts("== tjson and burner csv: broken records never loop (3.0 phase 10 triple check, M1)");
    {
        static const char *bad[] = { "{\"kind\":\"undervolt\",\"steps\":[{\"value\":-10},{\"value\":-20,\"seconds\":1},\"gflops\":7020.1,\"errors\":3}]}",
                                     "{\"kind\":\"undervolt\",\"steps\":[1 2]}", "{\"kind\":\"undervolt\",\"steps\":[,]}", "{\"kind\":\"undervolt\",\"steps\":[]} x",
                                     "{\"kind\":\"undervolt\",\"steps\":[{\"value\":}]}" };
        size_t k3;
        int all = 1;
        FILE *dn = fopen("/dev/null", "w");
        for (k3 = 0; k3 < sizeof bad / sizeof bad[0]; k3++) if (bl_csv_run(bad[k3], dn, why, sizeof why) != -1) { all = 0; printf("        (taken: %s)\n", bad[k3]); }
        CHECK(all, "a stray } in the steps, two values without a comma, an empty value, text after the record: refused at once");
        CHECK(tj_at("[1,}", 1) == NULL && tj_at("[1,}", 5) == NULL && tj_at("[1,2,3]", 2) && !tj_at("[1,2,3]", 3), "tj_at: no element past a broken one");
        CHECK(!tj_at("[1]", TJ_MAX_ELEMS) && !tj_at("[1]", -1), "  ... and none at TJ_MAX_ELEMS or below 0");
        {
            size_t big = 30 + (size_t)(BL_MAX_ROWS + 1) * 2;
            char *t = malloc(big + 10);
            size_t o = (size_t)snprintf(t, big, "{\"kind\":\"undervolt\",\"steps\":[");
            int r;
            for (r = 0; r <= BL_MAX_ROWS; r++) { t[o++] = '1'; t[o++] = r < BL_MAX_ROWS ? ',' : ']'; }
            t[o++] = '}'; t[o] = 0;
            CHECK(bl_csv_run(t, dn, why, sizeof why) == -1 && strstr(why, "more than"), "more than BL_MAX_ROWS steps: refused before a line is written");
            free(t);
        }
        {
            char *mem = NULL;
            size_t ml = 0;
            FILE *mf = open_memstream(&mem, &ml);
            int ok = !bl_csv_run("{\"kind\":\"=1+2,x\",\"run\":\"r1\",\"steps\":[{\"value\":-10,\"verdict\":\"pass\"}]}", mf, why, sizeof why);
            fclose(mf);
            CHECK(ok && mem && strstr(mem, "\nr1,\"'=1+2,x\",-10,") != NULL, "a kind of =1+2,x: quoted with a ' in front (no formula, no extra column)");
            free(mem);
        }
        if (dn) fclose(dn);
    }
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
        {   /* 3.0 phase 10 triple check (L8): a pipe or a link in place of the file is not read (a pipe would hold the window) */
            char fifo[700], lnk[700];
            snprintf(fifo, sizeof fifo, "%s/pipe.csv", dir);
            snprintf(lnk, sizeof lnk, "%s/link.csv", dir);
            CHECK(!mkfifo(fifo, 0600) && bl_set_load(fifo, &set, why, sizeof why) == -1 && strstr(why, "not a plain file"), "  ... a pipe (FIFO) in place of a set: refused at once, not read");
            CHECK(!symlink(path, lnk) && bl_set_load(lnk, &set, why, sizeof why) == -1, "  ... a link in place of a set: refused");
            unlink(fifo);
            unlink(lnk);
        }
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
        /* 3.0 phase 10 triple check (L6): a path that is not a plain word is single-quoted; only ' % and control characters are refused */
        CHECK(!bl_launch_text("/a b/R&D (x);y|z*/SRS.AppImage", "x", st, sizeof st, wr, sizeof wr, why, sizeof why) &&
              !strcmp(st, "'/a b/R&D (x);y|z*/SRS.AppImage' burner profile apply 'x' --until-exit --yes -- %command%"), "  ... a program path with a space, & ; | ( ) *: single-quoted");
        CHECK(bl_launch_text("/a'b/SRS.AppImage", "x", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1 &&
              bl_launch_text("/a%command%/SRS.AppImage", "x", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1 &&
              bl_launch_text("/a\tb/SRS.AppImage", "x", st, sizeof st, wr, sizeof wr, why, sizeof why) == -1, "  ... with ', % or a tab: refused");
        {
            char ex[300], fpath[4200];
            FILE *ff;
            char sabs[4096];   /* (PATH_MAX for realpath; an absolute path: $APPIMAGE is only ever used when absolute, and make passes a relative DIST) */
            snprintf(fpath, sizeof fpath, "%s/other-%d.AppImage", realpath(scr, sabs) ? sabs : scr, (int)getpid());
            if ((ff = fopen(fpath, "w"))) fclose(ff);
            setenv("APPIMAGE", fpath, 1);
            setenv("APPDIR", src, 1);   /* this test program does not run from inside it */
            CHECK(!strcmp(bl_launch_exe(ex, sizeof ex), "sysreport-search"), "  ... $APPIMAGE of ANOTHER AppImage (this program is not in its $APPDIR): not used");
            {
                char me[600], *sl;
                ssize_t r = readlink("/proc/self/exe", me, sizeof me - 1);
                if (r > 0) { me[r] = 0; if ((sl = strrchr(me, '/'))) *sl = 0; }
                setenv("APPDIR", r > 0 ? me : "/nonexistent", 1);   /* the folder this program runs from: as an AppImage's mount */
                CHECK(!strcmp(bl_launch_exe(ex, sizeof ex), fpath), "  ... $APPIMAGE whose $APPDIR holds this program: used");
            }
            unsetenv("APPIMAGE");
            unsetenv("APPDIR");
            unlink(fpath);
        }
    }
    if (fails) { printf("burner_fan_unit: %d FAILED\n", fails); return 1; }
    puts("burner_fan_unit: all ok");
    return 0;
}
