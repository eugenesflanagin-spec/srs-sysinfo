/* tests/bootcheck_unit.c - SRS 4.3: unit tests of Boot Check (bootcheck.h).
 * Task 1 (the shared scaffold): bc_short, the short names "settings changed since that run: FCLK, CO" uses (complete in
 * Task 1, stream D's tests need it); stream A (Task 2 on) adds the rest. Build and run: make test-bootcheck
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../bootcheck.h"

#include <stdio.h>
#include <string.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void short_is(const char *key, const char *want)
{
    const char *got = bc_short(key);
    CHECK(got && !strcmp(got, want), "bc_short(%s) = \"%s\", want \"%s\"", key ? key : "NULL", got ? got : "(NULL)", want);
}

static void t_short_exact(void)
{
    short_is("mem.fclk", "FCLK");
    short_is("mem.uclk", "UCLK");
    short_is("mem.mclk", "MCLK");
    short_is("mem.mts", "memory speed");
    short_is("mem.ratio", "UCLK:MCLK");
    short_is("mem.expo", "EXPO");
    short_is("mem.interleave", "interleaving");
    short_is("mem.dimms", "DIMMs");
    short_is("cpu.eclk", "eCLK");
    short_is("cpu.boost", "boost");
    short_is("cpu.fmax", "Fmax");
    short_is("cpu.epp", "EPP");
    short_is("cpu.pstate_driver", "CPU driver");
    short_is("board", "board");
    short_is("cpu.model", "CPU");
}

static void t_short_prefix(void)
{
    short_is("mem.timing.tCL", "memory timings");
    short_is("mem.timing.tRFC1", "memory timings");
    short_is("cpu.co.0", "CO");
    short_is("cpu.co.15", "CO");
    short_is("cpu.pbo.ppt", "PBO");
    short_is("cpu.pbo.edc", "PBO");
    short_is("bios.version", "BIOS");
    short_is("bios.date", "BIOS");
    short_is("bios.agesa", "BIOS");
    short_is("gpu0.od.voltage_mv", "GPU tuning");
    short_is("gpu1.od.sclk_off", "GPU tuning");
    short_is("gpu12.od.mclk_max", "GPU tuning");
    short_is("gpu1.power_cap_w", "GPU power limit");
    short_is("gpu0.vbios", "VBIOS");
}

/* anything else is its own key; NULL is "" (never NULL) */
static void t_short_other(void)
{
    short_is("cpu.co.", "cpu.co.");
    short_is("mem.timing.", "mem.timing.");
    short_is("bios.", "bios.");
    short_is("gpu0.od.", "gpu0.od.");
    short_is("gpu0", "gpu0");
    short_is("gpu0.power_cap_wx", "gpu0.power_cap_wx");
    short_is("cpu.modelx", "cpu.modelx");
    short_is("os.kernel", "os.kernel");
    short_is("cpu.microcode", "cpu.microcode");
    short_is("no.such.key", "no.such.key");
    short_is(NULL, "");
}

int main(void)
{
    t_short_exact();
    t_short_prefix();
    t_short_other();
    printf("bootcheck-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
