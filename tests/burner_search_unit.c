/* tests/burner_search_unit.c - the deciding part of SRS Burner's searches (burner_search.c, 3.0 phase 6), alone: the
 * plan and its limits (the service's floor, the suggested floor, the typed confirmation, a step that never finished),
 * the judge of every way a step test can end, the suggestion and its margin, the event lines and the run records.
 * Pure functions: no service, no GPU. Also the kernel-log reader's summary (kmsg_watch.c, used by gpu-burn --watch-kernel
 * and the search) on one made-up log file in a throw-away folder (SRS_TEST_KMSG).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_search.h"
#include "kmsg_watch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok    %s\n", what); else { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static bs_bounds B(int floor, int crash)
{
    bs_bounds b = { -200, 0, floor, -110, crash, 0 };
    return b;
}

static const char *J(const char *res, int ex, const char *end, int errors)
{
    static char b[600];
    snprintf(b, sizeof b, "{\"tool\":\"srs gpu-burn\",\"result\":\"%s\",\"exit\":%d,\"reason\":\"why\",\"end\":\"%s\",\"seconds\":60.0,\"iterations\":9,"
             "\"errors\":%d,\"gflops_avg\":321.5,\"max\":{\"edge_c\":60,\"junction_c\":81,\"power_w\":255,\"clock_mhz\":3000}}", res, ex, end, errors);
    return b;
}

static void judge(int ex, const char *json, const char *want, int verdict, const char *what)
{
    bs_step_in in;
    bs_step_out o;
    memset(&in, 0, sizeof in);
    in.exit_code = ex;
    in.json = json;
    bs_judge(&in, &o);
    if (o.verdict == verdict && !strcmp(o.failure, want)) printf("  ok    judge: %s -> %s\n", what, want[0] ? want : "pass");
    else { printf("  FAIL  judge: %s -> %s/%d (want %s/%d)\n", what, o.failure, o.verdict, want, verdict); fails++; }
}

int main(void)
{
    bs_cfg c;
    bs_bounds b;
    char why[600];
    int v[BS_MAX_STEPS], n, s;

    puts("== the plan and its limits");
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    b = B(-110, BS_NONE);
    CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == -110, "defaults: 0 mV down to the service's floor -110 mV");
    n = bs_plan(&c, v, BS_MAX_STEPS);
    CHECK(n == 12 && v[0] == 0 && v[11] == -110, "12 values, 0 .. -110 mV, the start first");
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    b = B(-150, BS_NONE);
    CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == -110, "the administrator's floor at -150: the default stop stays at the suggested floor -110");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.stop = -130;
    CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "typed"), "past -110 mV without the typed value: refused");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.stop = -130;
    CHECK(!bs_check(&c, &b, 1, why, sizeof why), "... with it, and the floor at -150: allowed");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.stop = -160;
    CHECK(bs_check(&c, &b, 1, why, sizeof why) && strstr(why, "administrator"), "past the service's floor: refused even when typed");
    b = B(-110, BS_NONE); b.driver_lo = -80;
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == -80, "the driver's range (-80) is shallower than the floor: the search stops there");
    b = B(-110, BS_NONE);
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.start = 10;
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "a start above 0 mV (an overvolt): refused");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.step = 3;
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "a 3 mV step: refused (5 .. 25)");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.margin = 5;
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "a 5 mV margin: refused (10 .. 50: a suggestion always keeps a margin)");
    b.floor = BS_NONE;
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "the service reports no floor: refused, never \"no limit\"");
    b = B(-110, -70);
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == -60, "a step at -70 never finished: the search stops one step above it (-60)");
    b = B(-110, -70);
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.start = -70;
    CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "never finished"), "... a search that starts at it: refused");
    b = B(-110, 0);
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "... the start value itself never finished: refused");
    b = B(-110, BS_UNKNOWN);
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "cannot read") && strstr(why, "forget-crash"),
          "a step that never finished at a value SRS cannot read: no search until it is forgotten");
    b = B(-110, BS_UNKNOWN);
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.start = -30; c.stop = -40;
    CHECK(bs_check(&c, &b, 0, why, sizeof why), "... not even a short, shallow one");

    puts("== the judge: every way a step test ends");
    judge(0, J("pass", 0, "completed", 0), "", BSV_PASS, "exit 0 with a JSON result that says pass");
    judge(0, NULL, "setup-error", BSV_NOVERDICT, "exit 0 without JSON");
    judge(0, "{\"result\":\"pass\"}", "setup-error", BSV_NOVERDICT, "exit 0, JSON that is not gpu-burn's");
    judge(0, J("fail", 0, "completed", 3), "compute-errors", BSV_FAIL, "exit 0 but 3 wrong results");
    judge(11, J("fail", 11, "compute-errors", 7), "compute-errors", BSV_FAIL, "exit 11");
    judge(13, J("ended-early", 13, "no-answer", 0), "no-answer", BSV_FAIL, "exit 13 no-answer");
    judge(13, J("ended-early", 13, "device-lost", 0), "device-lost", BSV_FAIL, "exit 13 device-lost");
    judge(13, J("ended-early", 13, "runtime-error", 0), "runtime-error", BSV_FAIL, "exit 13 runtime-error");
    judge(14, J("fail", 14, "completed", 0), "kernel-reset", BSV_FAIL, "exit 14");
    judge(15, J("ended-early", 15, "temperature-limit", 0), "temperature-limit", BSV_NOVERDICT, "exit 15");
    judge(10, J("stopped", 10, "stopped", 0), "stopped", BSV_NOVERDICT, "exit 10");
    judge(12, J("not-started", 12, "not-started", 0), "not-started", BSV_NOVERDICT, "exit 12");
    judge(2, NULL, "setup-error", BSV_NOVERDICT, "exit 2 (a wrong option)");
    judge(99, NULL, "setup-error", BSV_NOVERDICT, "an unknown exit code");
    {
        bs_step_in in;
        bs_step_out o;
        memset(&in, 0, sizeof in);
        in.exit_code = 0; in.json = J("pass", 0, "completed", 0); in.kmsg_events = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "kernel-reset"), "the runner's own kernel log saw a ring timeout: fails a step the test passed");
        in.kmsg_events = 0; in.svc_resets = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "service-reset"), "only SRS's GPU service saw a reset: fails it too");
        in.svc_resets = 0; in.card_gone = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "card-gone"), "the card disappeared: fails it");
        memset(&in, 0, sizeof in); in.exit_code = -1; in.signal = 11;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "crash"), "ended by SIGSEGV: a crash");
        in.timed_out = 1; in.signal = 9;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "timeout"), "ended by the runner after its deadline: a hang, not a crash");
        memset(&in, 0, sizeof in); in.exit_code = -1; in.signal = 15; in.stopped = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "stopped"), "ended because the user stopped: no verdict");
        in.stopped = 0; in.session_lost = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "session-ended"), "ended because the service ended the session: no verdict");
        /* 7.s (c): another card's reset seen by the service is no verdict, not a failure; this card's own findings still fail */
        memset(&in, 0, sizeof in); in.exit_code = -1; in.signal = 15; in.svc_other = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "other-card-reset"), "only another card's reset (the runner ended the test): no verdict, not a crash");
        in.timed_out = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "other-card-reset"), "... nor a hang");
        memset(&in, 0, sizeof in); in.exit_code = -1; in.signal = 15; in.svc_unclear = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "unknown-card-reset"), "a reset SRS cannot pin on this card: no verdict, not a failure");
        memset(&in, 0, sizeof in); in.exit_code = 11; in.json = J("fail", 11, "compute-errors", 7); in.svc_other = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "compute-errors"), "another card's reset AND this card's wrong results: a failure");
        memset(&in, 0, sizeof in); in.exit_code = 0; in.json = J("pass", 0, "completed", 0); in.svc_other = 1; in.svc_resets = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "service-reset"), "this card's reset (or a lost event) seen by the service: a failure");
        memset(&in, 0, sizeof in); in.exit_code = -1; in.signal = 15; in.svc_restarted = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "service-restarted"), "the service restarted during the step: no verdict");
        in.svc_restarted = 0; in.svc_gone = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "service-gone") && strstr(o.detail, "nothing can put the card back"),
              "the service stopped running: no verdict, and it says nothing can put the card back");
        /* 3.0 phase 6 review 3: a test stuck after SIGKILL is a failure, before every ending without a verdict */
        memset(&in, 0, sizeof in); in.exit_code = -1; in.stuck = 1; in.timed_out = 1; in.svc_other = 1; in.svc_unclear = 1; in.svc_restarted = 1; in.svc_gone = 1; in.stopped = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "stuck") && strstr(o.detail, "SIGKILL"), "a test stuck after SIGKILL: a failure, even beside another card's reset, a restart, a gone service or Stop");
        in.card_gone = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "card-gone"), "... the more exact finding (the card gone) first");
        /* the final check's pause: the same rules; nothing found = it passes */
        memset(&in, 0, sizeof in); in.pause = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS, "a pause with no finding passes");
        in.svc_other = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "other-card-reset"), "a pause with another card's reset: no verdict (as a step)");
        in.svc_resets = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "service-reset"), "a pause with this card's reset: a failure (as a step)");
        memset(&in, 0, sizeof in); in.exit_code = 15;
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"ended-early\",\"exit\":15,\"end\":\"temperature-limit\",\"reason\":\"the GPU's hotspot (junction) temperature reached 95 C (limit 95 C)\"}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && strstr(o.detail, "hotspot (junction)"), "the temperature limit says which temperature (hotspot / junction)");
        CHECK(!strcmp(bs_failure_words("other-card-reset"), "a GPU reset of another card (no verdict)") && strstr(bs_failure_words("service-gone"), "stopped running"),
              "the new failure words have labels");
        memset(&in, 0, sizeof in); in.exit_code = 0; in.json = J("pass", 0, "completed", 0);
        bs_judge(&in, &o);
        CHECK(o.hot_c == 81 && o.power_w == 255 && o.clock_mhz == 3000 && o.gflops > 321 && o.errors == 0, "the step test's numbers are read (hottest, power, clock, speed)");
    }

    puts("== the suggestion");
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    b = B(-110, BS_NONE);
    bs_check(&c, &b, 0, why, sizeof why);
    CHECK(bs_suggest(&c, &b, 1, -60, &s, why, sizeof why) && s == -40, "last good -60: suggested -40 (the 20 mV margin)");
    CHECK(bs_suggest(&c, &b, 1, -110, &s, why, sizeof why) && s == -90, "every value passed to -110: -90");
    b = B(-150, BS_NONE);
    c.stop = -150;
    CHECK(bs_suggest(&c, &b, 1, -150, &s, why, sizeof why) && s == -110, "a deeper search passed -150: the suggestion is capped at -110");
    CHECK(!bs_suggest(&c, &b, 1, -10, &s, why, sizeof why) && strstr(why, "no undervolt"), "last good -10: the margin leaves nothing");
    CHECK(!bs_suggest(&c, &b, 0, 0, &s, why, sizeof why), "nothing passed: nothing suggested");
    c.margin = 30;
    CHECK(bs_suggest(&c, &b, 1, -70, &s, why, sizeof why) && s == -40, "a 30 mV margin: -70 -> -40");

    puts("== event lines and run records");
    {
        bs_event e;
        bs_record r;
        CHECK(bs_event_parse("{\"event\":\"step_result\",\"t_s\":4.2,\"run\":\"u1\",\"value\":-60,\"index\":4,\"total\":6,\"verdict\":\"fail\",\"failure\":\"compute-errors\","
                             "\"detail\":\"7 wrong\",\"seconds\":60,\"gflops\":120.5,\"errors\":7,\"hot_c\":77}", &e) &&
              e.kind == BSE_RESULT && e.value == -60 && e.verdict == BSV_FAIL && !strcmp(e.failure, "compute-errors") && e.errors == 7 && e.hot_c == 77 &&
              e.power_w == BS_NONE && !strcmp(e.run, "u1"), "a step_result line: every field");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":9,\"run\":\"u1\",\"ending\":\"failure\",\"last_good\":0,\"suggestion\":-20,\"checked\":true}", &e) &&
              e.kind == BSE_END && e.have_good && e.last_good == 0 && e.have_suggestion && e.suggestion == -20 && e.checked, "search_end: a last good value of 0 is a value");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":9,\"run\":\"u1\",\"returned\":false,\"start_value\":0}", &e) && !e.returned &&
              e.start_value == 0 && e.end_value == BS_NONE, "search_end: not returned, the end value not known");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":9,\"run\":\"u1\",\"ending\":\"no-verdict\",\"checked\":false}", &e) && !e.have_suggestion && !e.have_good,
              "search_end without a suggestion");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":1,\"run\":\"u1\",\"ending\":\"not-started\",\"failure\":\"\",\"checked\":false,\"text\":\"no session\"}", &e) &&
              !strcmp(e.ending, "not-started") && !e.returned && !strcmp(e.text, "no session"), "search_end of a search that did not start: its ending is read");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":1,\"run\":\"u1\",\"ending\":\"failure\",\"failure\":\"compute-errors\",\"service_gone\":true}", &e) &&
              e.service_gone, "search_end after a failure and a service that stopped: the flag is read");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"t_s\":9,\"run\":\"u1\",\"ending\":\"no-verdict\",\"failure\":\"stopped\",\"last_good\":-50,\"partial_suggestion\":-30,\"checked\":false}", &e) &&
              !e.have_suggestion && e.have_partial && e.partial == -30, "search_end after Stop: a partial suggestion, never the suggestion");
        CHECK(bs_event_parse("{\"event\":\"step_back\",\"t_s\":9,\"run\":\"u1\",\"value\":-50,\"ok\":false,\"detail\":\"busy\"}", &e) && e.kind == BSE_BACK && !e.ok &&
              !strcmp(e.detail, "busy"), "step_back that failed: ok false and why");
        CHECK(!bs_event_parse("{\"event\":\"nonsense\"}", &e) && !bs_event_parse("{\"event\":\"sample\"", &e) && !bs_event_parse("[1,2]", &e) && !bs_event_parse("", &e),
              "unknown, broken or empty lines are not events");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"u1\",\"kind\":\"undervolt\",\"started\":\"2026-11-25T10:00:00\",\"card\":{\"pci\":\"0000:03:00.0\"},"
                              "\"plan\":{\"start\":0,\"stop\":-110,\"step\":10,\"seconds\":60},\"steps_done\":7,\"last_good\":-50,\"suggestion\":-30,\"checked\":true,"
                              "\"ending\":\"failure\",\"failure\":\"compute-errors\",\"summary\":\"s\"}", &r) &&
              r.stop == -110 && r.have_suggestion && r.suggestion == -30 && r.checked && !strcmp(r.card, "0000:03:00.0"), "a run record's summary");
        CHECK(!bs_record_parse("{\"format\":\"srs-burner-result\",\"run\":\"u1\"}", &r), "a result record is not a run record");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"u2\",\"suggestion\":null,\"partial_suggestion\":-30,\"ending\":\"no-verdict\"}", &r) &&
              !r.have_suggestion && r.have_partial && r.partial == -30, "a run record with a partial suggestion only");
    }
    {
        const char *head, *t;
        int i, crash = 0, save = 0;
        for (i = 0; (t = bs_warning_par(i, &head)); i++) {
            if (strstr(head, "crash the PC or the graphics driver")) crash = 1;
            if (strstr(t, "Save your work")) save = 1;
        }
        CHECK(crash && save && i >= 5, "the warning: it can crash the PC or the driver; save your work first");
    }
    puts("== the kernel log: this card's line pushed out by another card's flood (3.0 phase 6 review 3)");
    {
        char dir[] = "/tmp/srs-kw-XXXXXX", path[64], why[200], sum[400];
        FILE *f;
        kw *k;
        int i;
        if (!mkdtemp(dir)) { CHECK(0, "a throw-away folder"); return 1; }
        snprintf(path, sizeof path, "%s/kmsg", dir);
        if (!(f = fopen(path, "w"))) { CHECK(0, "the made-up log"); return 1; }
        fprintf(f, "3,9001,9000000000,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n");
        for (i = 0; i < 40; i++)
            fprintf(f, "3,%d,9000000000,-;amdgpu 0000:0c:00.0: [drm] *ERROR* ring sdma0 timeout, signaled seq=1, emitted seq=3\n", 9002 + i);
        fclose(f);
        setenv("SRS_TEST_KMSG", path, 1);
        k = kw_open(why, sizeof why);
        CHECK(k != NULL, "the made-up kernel log opens");
        if (k) {
            const kw_event *fe;
            kw_poll(k);
            kw_summary(k, "0000:03:00.0", sum, sizeof sum);
            CHECK(kw_count_card(k, "0000:03:00.0") == 1 && kw_kept_card(k, "0000:03:00.0") == 0, "one line of this card, counted; 40 of another card pushed it out of the kept ones");
            CHECK(sum[0] && strstr(sum, "ring timeout") && strstr(sum, "gfx_0.0.0") && strstr(sum, "1 kernel-log line for this card (older lines no longer kept)"),
                  "the reason is not blank: this card's first event (kept apart) and the count");
            fe = kw_first_card(k, "0000:03:00.0");
            CHECK(fe && strstr(fe->text, "0000:03:00.0"), "its first event is kept apart");
            kw_summary(k, "0000:0c:00.0", sum, sizeof sum);
            CHECK(strstr(sum, "sdma0") && !strstr(sum, "no longer kept"), "the other card's kept events give its summary as before");
            kw_summary(k, "0000:05:00.0", sum, sizeof sum);
            CHECK(!sum[0], "a card with no event: no reason");
            kw_close(k);
        }
        unlink(path);
        rmdir(dir);
        unsetenv("SRS_TEST_KMSG");
    }
    printf(fails ? "burner_search_unit: %d FAILED\n" : "burner_search_unit: all ok\n", fails);
    return fails != 0;
}
