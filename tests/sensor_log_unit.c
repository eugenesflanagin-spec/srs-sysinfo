/* tests/sensor_log_unit.c - 4.2.1: the CSV sensor log's engine (sensor_log.c), with made-up readings: the header (time,
 * elapsed, run, one column per sensor with its unit), CSV quoting, numbers with a dot under a comma locale (de_DE), ISO-8601
 * times with milliseconds and the UTC offset, empty cells for missing readings (never 0), columns that stay as they were at
 * the start, the "run" column and per-run summaries, min / average / max, the sidecar FILE.summary.txt, durations, the
 * --sensors patterns, and an unwritable file.
 * Build and run: make test-sensor-log (the shell test with a made-up hwmon tree runs there too)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../sensor_log.h"

#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void val(slog_val *v, const char *key, const char *name, const char *unit, int dec, double x)
{
    memset(v, 0, sizeof *v);
    snprintf(v->key, sizeof v->key, "%s", key);
    snprintf(v->name, sizeof v->name, "%s", name);
    snprintf(v->unit, sizeof v->unit, "%s", unit);
    v->dec = dec;
    v->v = x;
}

/* text with every run of spaces made one space (the summary's columns are padded) */
static char *squeeze(char *t)
{
    char *r = t, *w = t;
    for (; *r; r++) if (!(*r == ' ' && w > t && w[-1] == ' ')) *w++ = *r;
    *w = 0;
    return t;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = calloc((size_t)n + 1, 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) b[0] = 0;
    fclose(f);
    return b;
}

/* line k (0-based) of text, without its line end */
static void line_of(const char *t, int k, char *out, size_t n)
{
    const char *e;
    out[0] = 0;
    while (k-- > 0 && t && (t = strchr(t, '\n'))) t++;
    if (!t) return;
    e = strpbrk(t, "\r\n");
    snprintf(out, n, "%.*s", (int)(e ? e - t : (long)strlen(t)), t);
}

int main(void)
{
    char dir[] = "/tmp/srs-slog-XXXXXX", path[300], sp[400], b[400], err[300], ln[1200];
    slog_val v[6];
    unsigned char keep[6];
    const char *pats[2];
    slog L;
    char *t, *sum;
    int locale_ok;

    setenv("TZ", "UTC", 1);
    locale_ok = setlocale(LC_ALL, "de_DE.UTF-8") != NULL || setlocale(LC_ALL, "de_DE.utf8") != NULL;
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(path, sizeof path, "%s/log.csv", dir);

    /* helpers */
    slog_num(55.25, 1, b, sizeof b);
    CHECK(!strcmp(b, "55.2") || !strcmp(b, "55.3"), "a number with a dot%s: %s", locale_ok ? " under de_DE" : " (de_DE not installed)", b);
    slog_num(1234.5678, 3, b, sizeof b);
    CHECK(!strcmp(b, "1234.568"), "3 decimals, no thousands mark: %s", b);
    slog_num(NAN, 2, b, sizeof b);
    CHECK(b[0] == 0, "NAN = an empty cell: '%s'", b);
    slog_num(-0.001, 1, b, sizeof b);
    CHECK(!strcmp(b, "0.0"), "no '-0.0': %s", b);
    slog_time(1797500000.123, b, sizeof b);
    CHECK(!strcmp(b, "2026-12-17T09:33:20.123+00:00"), "ISO-8601, ms, offset (TZ=UTC): %s", b);
    slog_csv(b, sizeof b, "plain");
    CHECK(!strcmp(b, "plain"), "plain field: %s", b);
    slog_csv(b, sizeof b, "a, b");
    CHECK(!strcmp(b, "\"a, b\""), "comma quoted: %s", b);
    slog_csv(b, sizeof b, "say \"hi\"");
    CHECK(!strcmp(b, "\"say \"\"hi\"\"\""), "quotes doubled: %s", b);
    slog_csv(b, sizeof b, " lead");
    CHECK(!strcmp(b, "\" lead\""), "a leading space quoted: %s", b);
    CHECK(slog_parse_duration("90") == 90 && slog_parse_duration("10m") == 600 && slog_parse_duration("2h") == 7200 &&
          slog_parse_duration("1h30m") == 5400 && slog_parse_duration("45s") == 45, "durations 90, 10m, 2h, 1h30m, 45s");
    CHECK(slog_parse_duration("") < 0 && slog_parse_duration("ten") < 0 && slog_parse_duration("5x") < 0 && slog_parse_duration("-5") < 0,
          "bad durations refused");
    slog_hms(252, b, sizeof b);
    CHECK(!strcmp(b, "4:12"), "4:12 so far: %s", b);
    slog_hms(3723, b, sizeof b);
    CHECK(!strcmp(b, "1:02:03"), "1:02:03: %s", b);

    /* the readings: a label with a comma (sensors.conf), a missing value, a fan */
    val(&v[0], "k10temp-pci-00c3/temp1", "k10temp Tctl", "C", 1, 40.0);
    val(&v[1], "nct6799-isa-0290/fan2", "nct6799 CPU fan", "RPM", 0, 900);
    val(&v[2], "nct6799-isa-0290/in0", "nct6799 Vcore, CPU", "V", 3, 1.1);
    val(&v[3], "zenergy-isa-0000/energy9", "zenergy Esocket0 power", "W", 2, NAN);

    /* patterns */
    pats[0] = "*TCTL*";
    CHECK(slog_pick(v, 4, pats, 1, keep) == 1 && keep[0] && !keep[1], "--sensors *TCTL* (case ignored): only Tctl");
    pats[0] = "nct6799*"; pats[1] = "zenergy-isa-0000/*";
    CHECK(slog_pick(v, 4, pats, 2, keep) == 3 && !keep[0] && keep[3], "two patterns, by name or by key: 3 columns");
    CHECK(slog_pick(v, 4, NULL, 0, keep) == 4, "no pattern: every sensor");
    pats[0] = "nothing*";
    CHECK(slog_pick(v, 4, pats, 1, keep) == 0, "a pattern that matches nothing: 0");

    /* bad starts */
    CHECK(slog_open(&L, path, 0.2, v, 4, NULL, err, sizeof err) != 0 && strstr(err, "0.5"), "interval 0.2 refused: %s", err);
    CHECK(slog_open(&L, path, 61, v, 4, NULL, err, sizeof err) != 0, "interval 61 refused");
    CHECK(slog_open(&L, "/nonexistent-srs-test/x.csv", 1, v, 4, NULL, err, sizeof err) != 0 && strstr(err, "cannot write"), "unwritable: %s", err);

    /* a log: 2 rows, a run of 2 rows, one more row with Vcore gone and an extra reading that is not a column */
    CHECK(slog_open(&L, path, 1, v, 4, NULL, err, sizeof err) == 0, "open: %s", err);
    CHECK(L.ncol == 4, "4 columns (%d)", L.ncol);
    slog_row(&L, 1797500000.0, 100.0, "", v, 4);
    v[0].v = 50; v[3].v = 61.5;
    slog_row(&L, 1797500001.0, 101.0, NULL, v, 4);
    v[0].v = 80; v[3].v = 120.25;
    slog_row(&L, 1797500002.0, 102.0, "CPU Benchmark", v, 4);
    v[0].v = 90; v[3].v = 130.75;
    slog_row(&L, 1797500003.0, 103.0, "CPU Benchmark", v, 4);
    v[0].v = 60; v[3].v = NAN;
    {
        slog_val w[5];
        memcpy(w, v, sizeof v[0] * 2);
        val(&w[2], "new/temp1", "a sensor that came later", "C", 1, 33);
        memcpy(&w[3], &v[3], sizeof v[3]);
        slog_row(&L, 1797500004.5, 104.5, "", w, 4);   /* Vcore (in0) is not in this row's readings */
    }
    v[0].v = 70;
    slog_row(&L, 1797500005.0, 105.0, "Stress & Burnin", v, 4);
    CHECK(slog_close(&L, "stopped", stderr, sp, sizeof sp) == 0, "close");
    t = slurp(path);
    CHECK(t != NULL, "the CSV is there");
    if (t) {
        line_of(t, 0, ln, sizeof ln);
        CHECK(!strcmp(ln, "time,elapsed [s],run,k10temp Tctl [C],nct6799 CPU fan [RPM],\"nct6799 Vcore, CPU [V]\",zenergy Esocket0 power [W]"),
              "header: %s", ln);
        CHECK(strstr(t, "\r\n") != NULL, "CRLF line ends (RFC 4180)");
        line_of(t, 1, ln, sizeof ln);
        CHECK(!strcmp(ln, "2026-12-17T09:33:20.000+00:00,0.000,,40.0,900,1.100,"), "row 1, energy waiting = empty cell: %s", ln);
        line_of(t, 3, ln, sizeof ln);
        CHECK(!strcmp(ln, "2026-12-17T09:33:22.000+00:00,2.000,CPU Benchmark,80.0,900,1.100,120.25"), "row 3, the run: %s", ln);
        line_of(t, 5, ln, sizeof ln);
        CHECK(!strcmp(ln, "2026-12-17T09:33:24.500+00:00,4.500,,60.0,900,,"), "row 5: a sensor gone and a missing value = empty cells, no extra column: %s", ln);
        line_of(t, 6, ln, sizeof ln);
        CHECK(!strcmp(ln, "2026-12-17T09:33:25.000+00:00,5.000,Stress & Burnin,70.0,900,1.100,"), "row 6, a second run: %s", ln);
        CHECK(!strstr(t, ",0.00\r\n") && !strstr(t, ",0.0,"), "no 0 for a missing value");
        free(t);
    }
    snprintf(b, sizeof b, "%s.summary.txt", path);
    CHECK(!strcmp(sp, b), "the summary beside it: %s", sp);
    sum = slurp(sp);
    CHECK(sum != NULL, "the summary is there");
    if (sum) {
        squeeze(sum);
        CHECK(strstr(sum, "Log file: log.csv\n") != NULL, "the summary names the file, not its folder");
        CHECK(!strstr(sum, dir), "no folder path in the summary");
        CHECK(strstr(sum, "Ended by: stopped") != NULL, "how it ended");
        CHECK(strstr(sum, "6 rows, one every 1 s") != NULL, "rows and interval");
        CHECK(strstr(sum, "Run 2, Stress & Burnin:") && strstr(strstr(sum, "Run 2, Stress & Burnin:"), " zenergy Esocket0 power W 0 - - -\n"),
              "a column with no reading in a run: '-', not 0");
        CHECK(strstr(sum, "Test runs: 2") && strstr(sum, "1. CPU Benchmark: from 2026-12-17T09:33:22.000+00:00, 0:01, 2 rows") &&
              strstr(sum, "2. Stress & Burnin: from 2026-12-17T09:33:25.000+00:00, 0:00, 1 row\n"), "the two runs listed");
        /* whole log: Tctl 40 50 80 90 60 70 -> min 40, avg 65.00, max 90 (the average gets one decimal more) */
        CHECK(strstr(sum, " k10temp Tctl C 6 40.0 65.00 90.0\n"), "Tctl min/avg/max:\n%s", sum);
        /* energy: 61.5 120.25 130.75 -> 3 readings, avg 104.167 */
        CHECK(strstr(sum, " zenergy Esocket0 power W 3 61.50 104.167 130.75\n") != NULL, "energy: 3 readings (empty cells left out)");
        /* Vcore: 5 readings (one row without it) */
        CHECK(strstr(sum, " nct6799 Vcore, CPU V 5 1.100 1.1000 1.100\n") != NULL, "Vcore: 5 readings");
        /* per run: CPU Benchmark Tctl 80, 90 */
        CHECK(strstr(sum, "Run 1, CPU Benchmark:") && strstr(strstr(sum, "Run 1, CPU Benchmark:"), " k10temp Tctl C 2 80.0 85.00 90.0\n"),
              "run 1's own min/avg/max");
        free(sum);
    }

    /* no rows: still a summary */
    CHECK(slog_open(&L, path, 0.5, v, 4, NULL, err, sizeof err) == 0, "open again");
    CHECK(slog_close(&L, "stopped", stderr, sp, sizeof sp) == 0, "close with no rows");
    sum = slurp(sp);
    CHECK(sum && strstr(sum, "No rows were written."), "no rows: said");
    free(sum);

    /* (Fable review of 4.2.1, finding 11) */
    slog_fmt(b, sizeof b, "%.3g times over %.1f s", 0.00106, 20.5);
    CHECK(!strcmp(b, "0.00106 times over 20.5 s"), "slog_fmt: a dot%s: %s", locale_ok ? " under de_DE" : " (de_DE not installed)", b);
    CHECK(slog_parse_duration("1e999") < 0 && slog_parse_duration("1e400m") < 0, "--duration 1e999 (infinite) refused");
    /* a header that cannot be written (/dev/full): refused, and the file and the columns are not left open (ASan: no leak) */
    if (access("/dev/full", W_OK) == 0) {
        CHECK(slog_open(&L, "/dev/full", 1, v, 4, NULL, err, sizeof err) != 0 && !L.f && !L.col && strstr(err, "cannot write"),
              "/dev/full: refused, nothing left open (%s)", err);
    }
    /* a file that cannot be synced to the disk (/dev/null: EINVAL): fflush only, and the summary says so */
    if (access("/dev/null", W_OK) == 0) {
        CHECK(slog_open(&L, "/dev/null", 1, v, 4, NULL, err, sizeof err) == 0 && L.sync_fail && L.sync_errno == EINVAL,
              "/dev/null: no fdatasync (%d, errno %d)", L.sync_fail, L.sync_errno);
        snprintf(L.path, sizeof L.path, "%s/nosync.csv", dir);   /* (its summary beside a file of the test folder) */
        slog_close(&L, "stopped", stderr, sp, sizeof sp);
        sum = slurp(sp);
        CHECK(sum && strstr(sum, "Disk sync:   not possible on this file (") && strstr(sum, "a hard reset can lose the last rows"),
              "the summary says the rows were not forced to the disk: %s", sum ? sum : "(none)");
        free(sum);
    }
    /* more columns than SLOG_MAXCOL, and more test runs than SLOG_MAXRUN: counted, and said */
    {
        int nv = SLOG_MAXCOL + 3, i;
        slog_val *mv = calloc((size_t)nv, sizeof *mv);
        char rn[40];
        for (i = 0; mv && i < nv; i++) {
            snprintf(rn, sizeof rn, "chip/in%d", i);
            val(&mv[i], rn, rn, "V", 1, 1.0);
        }
        CHECK(mv && slog_open(&L, path, 1, mv, nv, NULL, err, sizeof err) == 0 && L.ncol == SLOG_MAXCOL && L.drop_cols == 3,
              "%d columns picked: %d logged, %d counted as not logged", nv, L.ncol, L.drop_cols);
        for (i = 0; mv && i < SLOG_MAXRUN + 5; i++) {
            snprintf(rn, sizeof rn, "Run %d", i);
            slog_row(&L, 1797500000.0 + i, 100.0 + i, rn, mv, nv);
            slog_row(&L, 1797500000.5 + i, 100.5 + i, rn, mv, nv);   /* (the same run twice: counted once) */
        }
        L.drop_vals = 7;
        CHECK(L.nrun == SLOG_MAXRUN && L.drop_runs == 5, "%d runs: %d listed, %d counted past the list", SLOG_MAXRUN + 5, L.nrun, L.drop_runs);
        slog_close(&L, "stopped", stderr, sp, sizeof sp);
        sum = slurp(sp);
        CHECK(sum && strstr(sum, "3 more sensors matched but were not logged: at most 512 columns"), "summary: the columns not logged");
        CHECK(sum && strstr(sum, "5 more test runs are not listed here (at most 32); the \"run\" column still names them."), "summary: the runs not listed");
        CHECK(sum && strstr(sum, "SRS reads at most 1024 readings at a row; 7 more were not read"), "summary: the readings not read");
        free(sum);
        free(mv);
    }

    snprintf(b, sizeof b, "rm -rf %s", dir);
    if (system(b) != 0) printf("  (could not remove %s)\n", dir);
    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
