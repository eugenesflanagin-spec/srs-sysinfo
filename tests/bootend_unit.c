/* tests/bootend_unit.c - SRS 4.3: unit tests of how the last start-up ended (bootend.h).
 * Task 1 (the shared scaffold): the class keys (be_class_key / be_class_of_key, complete in Task 1); stream B (Task 12 on)
 * adds the rest. Build and run: make test-bootend
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../bootend.h"

#include <stdio.h>
#include <string.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void t_class_keys(void)
{
    static const char *const want[BE_N] = { "not-known", "clean", "unfinished", "panic", "hardware-error", "gpu-reset",
                                            "watchdog", "no-shutdown" };
    for (int c = 0; c < BE_N; c++) {
        const char *k = be_class_key(c);
        CHECK(k && !strcmp(k, want[c]), "be_class_key(%d) = \"%s\", want \"%s\"", c, k ? k : "(NULL)", want[c]);
        CHECK(be_class_of_key(want[c]) == c, "be_class_of_key(\"%s\") = %d, want %d", want[c], be_class_of_key(want[c]), c);
    }
}

static void t_class_out_of_range(void)
{
    const int bad[] = { -1, BE_N, BE_N + 1, -1000, 1000 };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        const char *k = be_class_key(bad[i]);
        CHECK(k && !strcmp(k, "not-known"), "be_class_key(%d) = \"%s\", want \"not-known\"", bad[i], k ? k : "(NULL)");
    }
    CHECK(be_class_of_key(NULL) == -1, "be_class_of_key(NULL) = %d, want -1", be_class_of_key(NULL));
    CHECK(be_class_of_key("") == -1, "be_class_of_key(\"\") = %d, want -1", be_class_of_key(""));
    CHECK(be_class_of_key("crash") == -1, "be_class_of_key(\"crash\") = %d, want -1", be_class_of_key("crash"));
    CHECK(be_class_of_key("Clean") == -1, "be_class_of_key(\"Clean\") = %d, want -1 (exact match)", be_class_of_key("Clean"));
    CHECK(be_class_of_key("clean ") == -1, "be_class_of_key(\"clean \") = %d, want -1 (exact match)", be_class_of_key("clean "));
}

int main(void)
{
    t_class_keys();
    t_class_out_of_range();
    printf("bootend-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
