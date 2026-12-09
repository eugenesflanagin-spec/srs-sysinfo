/* tests/cpw_earlier_unit.c - chain D Task 13: an earlier boot's record in words.
 *
 *   dist/test/cpw-earlier-unit                built-in records: A's earlier-boot sentence (co_run.c cor_earlier_text, the CO Search report's line)
 *                                             with chain D's kinds added through A's IR-7 hook (cor_earlier_hook, registered by cpu_tune.c), the
 *                                             window's crash sentence (ctune_crash_sentence), and the CO Search report (cor_render) carrying it
 *   dist/test/cpw-earlier-unit FILE           FILE = one earlier_boot object (as srs-burnerd's status gives it): prints the two sentences
 *
 * Pure: nothing is sent, nothing is read but FILE. It links the runner's set (CORUNLIB), so the stand-ins of its other loads are here.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "co_run.h"
#include "cpu_tune.h"
#include "sec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int burn_active(void) { return 0; }
int gpu_busy(void) { return 0; }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return 0; }
int bench_lock_other(char *who, size_t wn, int *pid) { if (wn) who[0] = 0; if (pid) *pid = 0; return 0; }
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1], sec_bus[1], sec_siv[1];

static int fails, checks;
static void has(const char *got, const char *want, const char *what)
{
    checks++;
    if (strstr(got, want)) printf("  ok    %s\n", what);
    else { printf("  FAIL  %s\n        got:  %s\n        want: %s\n", what, got, want); fails++; }
}
static void hasnt(const char *got, const char *no, const char *what)
{
    checks++;
    if (!strstr(got, no)) printf("  ok    %s\n", what);
    else { printf("  FAIL  %s (has \"%s\")\n        got:  %s\n", what, no, got); fails++; }
}

static const char *const THREE =
    "{\"boot\":\"x\",\"uid\":1000,\"id\":\"abcdef0123456789\",\"core\":3,\"co\":-28,\"phase\":\"applied\","
    "\"start\":[{\"core\":0,\"co\":-10},{\"core\":3,\"co\":-10}],\"cur\":[{\"core\":0,\"co\":-10},{\"core\":3,\"co\":-28}],\"time\":null,"
    "\"limits\":{\"touched\":true,\"start\":{\"ppt\":88,\"tdc\":75,\"edc\":150,\"tctl\":89},\"cur\":{\"ppt\":120,\"tdc\":75,\"edc\":150,\"tctl\":89},\"write\":\"ppt:120\"},"
    "\"boost\":{\"touched\":[\"boost\",\"max\"],\"start\":{\"boost\":1,\"epp\":\"balance_performance\",\"cores\":[{\"core\":0,\"max_mhz\":5700},{\"core\":1,\"max_mhz\":5700}]},"
    "\"cur\":{\"boost\":0,\"epp\":\"balance_performance\",\"cores\":[{\"core\":0,\"max_mhz\":4200},{\"core\":1,\"max_mhz\":4200}]}}}";
static const char *const A_ONLY =
    "{\"boot\":\"x\",\"uid\":1000,\"id\":\"abcdef0123456789\",\"core\":3,\"co\":-28,\"phase\":\"applied\","
    "\"start\":[{\"core\":3,\"co\":-10}],\"cur\":[{\"core\":3,\"co\":-28}],\"time\":null,\"limits\":null,\"boost\":null}";

int main(int argc, char **argv)
{
    char b[1200], c[1200];
    if (argc > 1) {   /* a record from the service's status */
        char *t = NULL;
        size_t n = 0;
        FILE *f = fopen(argv[1], "r");
        if (!f || getdelim(&t, &n, 0, f) < 0) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
        fclose(f);
        cor_earlier_text(t, b, sizeof b);
        ctune_crash_sentence(t, c, sizeof c);
        printf("A's sentence: %s\nBanner: %s\n", b, c);
        free(t);
        return 0;
    }
    printf("== A's earlier-boot sentence with chain D's kinds (IR-7 hook)\n");
    cor_earlier_text(THREE, b, sizeof b);
    has(b, "The PC went down before SRS put the start values back (the service's record: core 3 at CO -28, applied).", "A's own sentence stays as it is");
    has(b, " When the PC went down: PPT 120 W, boost off.", "  ... then D's kinds through the hook (limits, then boost; the max clocks a boost change moved are not listed)");
    hasnt(b, "core 3 CO -28, PPT", "  ... the CO is said once (A's words), never again in D's");
    cor_earlier_text(A_ONLY, b, sizeof b);
    hasnt(b, "When the PC went down:", "an A-only record: no D words");
    printf("== the window's crash banner sentence\n");
    ctune_crash_sentence(THREE, c, sizeof c);
    has(c, "The PC went down while SRS had set: core 3 CO -28, PPT 120 W, boost off. After a restart the BIOS values are back.", "three kinds in one sentence (CO, limits, boost)");
    ctune_crash_sentence(A_ONLY, c, sizeof c);
    has(c, "The PC went down while SRS had set: core 3 CO -28. After a restart", "a CO-only record");
    printf("== the CO Search report carries A's sentence with D's kinds (cor_render)\n");
    {
        static cor_status st;
        char *buf = NULL;
        size_t bn = 0;
        FILE *m = open_memstream(&buf, &bn);
        srs_out o;
        memset(&st, 0, sizeof st);
        st.cur_core = st.cur_load = st.cur_set = -1;
        st.rec_kind = COR_REC_STOPPED;
        cor_earlier_text(THREE, st.earlier_boot, sizeof st.earlier_boot);
        so_text_init(&o, m);
        cor_render(&o, &st, NULL);
        fclose(m);
        has(buf ? buf : "", "When the PC went down: PPT 120 W, boost off.", "the report's earlier-boot line has D's kinds");
        free(buf);
    }
    printf("%s: %d checks, %d failed\n", fails ? "FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
