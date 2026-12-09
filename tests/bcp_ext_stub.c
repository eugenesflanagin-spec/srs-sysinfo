/* tests/bcp_ext_stub.c - a test-only stand-in for chain D's use of the CPU CO session's extension points (burnerd_cpu.h
 * bcp_ext, IR-2). Linked into srs-burnerd's TEST build and the unit test only - never into a package. The test build
 * registers it when SRS_BURNERD_TEST_EXT=1 (tests/burnerd-co-write-test.sh); the unit test registers it itself.
 *
 *   begin        appends "stub_ext":true to the begin answer
 *   dispatch     counts its calls (bcp_test_stub_dispatched) and answers {"ok":true,"result":{"stub":true}}
 *   rec_put      appends "stub_key = 1" to the record
 *   rec_key      accepts "stub_key = 1" only
 *   rec_final    -1 unless that line was there (all or none); it also forgets it, for the next record
 *   ret_after_co logs "stub ext: ret_after_co (REASON)" and appends {"kind":"stub","ok":true} to "kinds"
 *   load         (Task 8) logs "stub ext: load (same_boot N)"
 *   status       (Task 8) appends "stub_status":true inside status "cpu"
 *   earlier      (Task 8) appends "stub_earlier":true inside "earlier_boot"; (Task 11) SRS_BURNERD_TEST_STUB_EARLIER_PAD=N puts
 *                "stub_pad":"x..." (N bytes) before it, to make the object large
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../burnerd_cpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int dispatched, key_seen;

static void s_begin(const bd_ctx *ctx, const bd_request *rq, bd_buf *o) { (void)ctx; (void)rq; bd_puts(o, ",\"stub_ext\":true"); }
static void s_dispatch(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    (void)ctx; (void)rq;
    dispatched++;
    bd_puts(o, "{\"ok\":true,\"result\":{\"stub\":true}}\n");
}
static void s_rec_put(bd_buf *rec) { bd_puts(rec, "stub_key = 1\n"); }
static int s_rec_key(const char *key, const char *val, char *why, size_t n)
{
    if (!strcmp(key, "stub_key") && !strcmp(val, "1")) { key_seen = 1; return 0; }
    snprintf(why, n, "the stub does not know %.24s = %.24s", key, val);
    return -1;
}
static int s_rec_final(char *why, size_t n)
{
    int seen = key_seen;
    key_seen = 0;
    if (!seen) { snprintf(why, n, "the stub's line stub_key is missing"); return -1; }
    return 0;
}
static int s_ret_after_co(const char *reason, bd_buf *kinds)
{
    fprintf(stderr, "<5>srs-burnerd: stub ext: ret_after_co (%s)\n", reason);
    bd_puts(kinds, ",{\"kind\":\"stub\",\"ok\":true}");
    return 0;
}

static void s_load(int same_boot) { fprintf(stderr, "<5>srs-burnerd: stub ext: load (same_boot %d)\n", same_boot); }
static void s_status(bd_buf *o, unsigned uid) { (void)uid; bd_puts(o, ",\"stub_status\":true"); }
static void s_earlier(bd_buf *o, const char *rec_text)
{
    const char *pad = getenv("SRS_BURNERD_TEST_STUB_EARLIER_PAD");   /* (4.0 A Task 11) N more bytes of D members, before stub_earlier */
    int n = pad ? atoi(pad) : 0, i;
    if (n > 0 && n <= 8000) {
        bd_puts(o, ",\"stub_pad\":\"");
        for (i = 0; i < n; i++) bd_puts(o, "x");
        bd_puts(o, "\"");
    }
    bd_puts(o, rec_text && strstr(rec_text, "stub_key = 1") ? ",\"stub_earlier\":true" : ",\"stub_earlier\":false");
}

static const bcp_ext stub = { s_begin, s_dispatch, s_rec_put, s_rec_key, s_rec_final, s_load, s_ret_after_co, s_status, s_earlier };

const bcp_ext *bcp_test_stub_ext(void) { return &stub; }
int bcp_test_stub_dispatched(void) { return dispatched; }
