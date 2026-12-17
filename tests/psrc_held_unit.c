/* tests/psrc_held_unit.c - 4.2.1: Power & Cost's counter reader (power_src.c psrc_read) with a driver that holds its value
 * 1 - 2 s (zenergy as its code means to work, the old amd_energy). A made-up counter file in a temp folder; psrc_read is
 * called with made-up intervals, as the recorder (every 2 s) and the performance view (every 1 s) call it. Checks: a
 * counter that moves at every read is unchanged by 4.2.1; no new value = the last reading held (never 0 W); a new value
 * soon after the start is added up, not a spike; 2.5 s unchanged = 0 W; a counter that goes down is no reading.
 * Build and run: make test-power
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../power_src.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b, tol) (fabs((a) - (b)) <= (tol))

static char g_path[300];
static double g_e = 1e9;   /* the counter, microjoules */

static void put(double add_j)
{
    FILE *f = fopen(g_path, "w");
    g_e += add_j * 1e6;
    if (f) { fprintf(f, "%.0f\n", g_e); fclose(f); }
}
static double rd(psrc *s, double dt, int *fl)
{
    pm_meas m;
    psrc_read(s, dt, &m, fl);
    return m.cpu_w;
}
static void fresh(psrc *s)
{
    int fl;
    memset(s, 0, sizeof *s);
    s->ncpu = 1;
    snprintf(s->cpu[0].path, sizeof s->cpu[0].path, "%s", g_path);
    s->cpu[0].counter = 1;
    s->cpu[0].max_w = 1000;
    s->cpu[0].w = NAN;
    put(0);
    rd(s, 0, &fl);   /* the baseline */
}

int main(void)
{
    char dir[] = "/tmp/srs-psrc-XXXXXX";
    psrc s;
    int fl, i;
    double w;
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(g_path, sizeof g_path, "%s/energy9_input", dir);

    /* a counter that moves at every read: as before 4.2.1 */
    fresh(&s);
    for (i = 0; i < 3; i++) { put(50); w = rd(&s, 1, &fl); CHECK(NEAR(w, 50, 1e-9) && !(fl & PM_F_EST), "live: 50 W each second (got %g flags %d)", w, fl); }
    CHECK(!s.cpu[0].held, "live: not marked held");

    /* the performance view (1 s) on a driver that makes a new value every 2 s */
    put(0); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 50, 1e-9) && (fl & PM_F_EST), "no new value yet: the last reading held, marked estimated (got %g flags %d)", w, fl);
    CHECK(s.cpu[0].held, "held: marked");
    put(100); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 50, 1e-9) && !(fl & PM_F_EST), "the new value: 100 J over the 2 s = 50 W, not 100 W (got %g)", w);
    put(0); w = rd(&s, 1, &fl);
    put(80); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 40, 1e-9), "held 1 s, then 80 J: 40 W over 2 s (got %g)", w);

    /* a value another reader brought in just after our last read: 90 J (1.8 s of 50 W) only 1 s after the start */
    put(90); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 40, 1e-9) && (fl & PM_F_EST), "a new value 1 s after the start is not a 90 W spike: last reading held (got %g flags %d)", w, fl);
    put(0); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 45, 1e-9) && !(fl & PM_F_EST), "then 90 J over the 2 s: 45 W (got %g)", w);

    /* the recorder (2 s) on the same driver: every read has a new value */
    for (i = 0; i < 3; i++) { put(100); w = rd(&s, 2, &fl); CHECK(NEAR(w, 50, 1e-9), "recorder every 2 s: 50 W (got %g)", w); }

    /* unchanged for 2.5 s or more: 0 W is real */
    put(0); w = rd(&s, 1, &fl); CHECK(NEAR(w, 50, 1e-9), "1 s unchanged: still the last reading (got %g)", w);
    put(0); w = rd(&s, 1, &fl); CHECK(NEAR(w, 50, 1e-9), "2 s unchanged: still the last reading (got %g)", w);
    put(0); w = rd(&s, 1, &fl); CHECK(w == 0 && !(fl & PM_F_EST), "3 s unchanged: 0 W (got %g flags %d)", w, fl);

    /* never 0 W before the first new value */
    fresh(&s);
    put(0); w = rd(&s, 1, &fl);
    CHECK(isnan(w), "held from the start: no reading yet, not 0 W (got %g)", w);
    put(60); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 30, 1e-9), "then 60 J over 2 s: 30 W (got %g)", w);

    /* a counter that goes down (driver reloaded): no reading for that interval, the last one held; then normal */
    g_e = 5e6; put(0); w = rd(&s, 1, &fl);
    CHECK(NEAR(w, 30, 1e-9) && (fl & (PM_F_RESET | PM_F_EST)), "went down: the last reading held, flagged (got %g flags %d)", w, fl);
    put(100); w = rd(&s, 2, &fl);
    CHECK(NEAR(w, 50, 1e-9), "after the reset: 50 W (got %g)", w);

    unlink(g_path);
    rmdir(dir);
    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
