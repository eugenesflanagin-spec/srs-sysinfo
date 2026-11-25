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

    puts("== the judge: a pass needs the session and the value confirmed after the test (3.0 triple check)");
    {
        bs_step_in in;
        bs_step_out o;
        memset(&in, 0, sizeof in);
        in.json = J("pass", 0, "completed", 0);
        in.unconfirmed = "SRS's GPU service did not answer the search's heartbeat with \"open\" after the step (busy)";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "session-unconfirmed") && strstr(o.detail, "busy"), "a pass that is not confirmed: no verdict (session-unconfirmed)");
        in.json = J("fail", 11, "compute-errors", 4);
        in.exit_code = 11;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "compute-errors"), "... a failure stays a failure");
        memset(&in, 0, sizeof in);
        in.json = J("pass", 0, "completed", 0);
        in.card_unknown = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "card-unreadable"), "the card's folder could not be read: no verdict (card-unreadable), not card-gone");
        in.card_gone = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "card-gone"), "... a card that is gone is still a failure");
        CHECK(strstr(bs_failure_words("session-unconfirmed"), "no verdict") && strstr(bs_failure_words("card-unreadable"), "no verdict") &&
              strstr(bs_failure_words("files-unwritable"), "no verdict"), "the three new words read as no verdict");
    }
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
        unsetenv("SRS_TESTING");
        k = kw_open(why, sizeof why);
        CHECK(!k || kw_count_all((kw_poll(k), k)) == 0, "without SRS_TESTING=1 the made-up log is NOT read (3.0 triple check: the real /dev/kmsg is, or none)");
        kw_close(k);
        setenv("SRS_TESTING", "1", 1);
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
            {   /* gpu-burn --watch-kernel's print of this card's lines (3.0 triple check: moved into kmsg_watch.c) */
                char *pb = NULL;
                size_t pl = 0;
                FILE *pf = open_memstream(&pb, &pl);
                int np = pf ? kw_print_card(pf, k, "0000:03:00.0") : -1;
                if (pf) fclose(pf);
                CHECK(np == 1 && pb && strstr(pb, "0000:03:00.0") && strstr(pb, "(1 kernel-log line for this card in all; older lines no longer kept)"),
                      "the print: this card's first line, then '1 kernel-log line for this card in all; older lines no longer kept'");
                free(pb);
                pb = NULL;
                pf = open_memstream(&pb, &pl);
                np = pf ? kw_print_card(pf, k, "0000:05:00.0") : -1;
                if (pf) fclose(pf);
                CHECK(np == 0 && pb && !pb[0], "... and nothing for a card with no line");
                free(pb);
            }
            kw_close(k);
        }
        /* 3.0 triple check: a second reset within 10 s is one event, but its lines are counted (the quiet wait follows
           the last one); a 5-digit PCI domain is not read as another card's 4-digit one */
        if ((f = fopen(path, "w"))) {
            fprintf(f, "3,1,1,-;amdgpu 0000:03:00.0: amdgpu: GPU reset begin!\n");
            fprintf(f, "3,2,1,-;amdgpu 0000:03:00.0: amdgpu: MODE1 reset\n");
            fprintf(f, "3,3,1,-;amdgpu 0000:03:00.0: amdgpu: GPU reset begin!\n");
            fprintf(f, "3,4,1,-;amdgpu 10000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n");
            fclose(f);
        }
        k = kw_open(why, sizeof why);
        if (k) {
            const kw_event *ev;
            int ne;
            kw_poll(k);
            ne = kw_events(k, &ev);
            CHECK(kw_count_card(k, "0000:03:00.0") == 3, "three reset lines of this card within 10 s: one event, three lines counted");
            CHECK(ne == 2 && !strcmp(ev[1].pci, "10000:03:00.0") && kw_count_card(k, "10000:03:00.0") == 1,
                  "a ring timeout of 10000:03:00.0 is that card's (5-digit domain), not 0000:03:00.0's");
            kw_close(k);
        } else CHECK(0, "the second made-up log opens");
        {
            char pci[20], det[48];
            const char *kd = kw_classify("amdgpu 10000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout", pci, sizeof pci, det, sizeof det);
            CHECK(kd && !strcmp(pci, "10000:03:00.0"), "kw_classify: a 5-digit PCI domain is taken whole");
            kd = kw_classify("NVRM: Xid (PCI:0000:01:00): 79, GPU has fallen off the bus", pci, sizeof pci, det, sizeof det);
            CHECK(kd && !strcmp(pci, "0000:01:00"), "kw_classify: NVIDIA's address without a function number still works");
        }
        unlink(path);
        rmdir(dir);
        unsetenv("SRS_TEST_KMSG");
        unsetenv("SRS_TESTING");
    }
    puts("== the reset watch's decisions (3.0 triple check)");
    {
        int m, o, k2, u, pin;
        CHECK(!bs_svc_restarted(-1, -1, "", 5, 10, "aa"), "no earlier read: a baseline, not a restart");
        CHECK(bs_svc_restarted(2, 10, "", 2, 7, ""), "an older service without a start id: events_seen went down with equal resets = restarted");
        CHECK(!bs_svc_restarted(2, 10, "", 3, 12, ""), "... counts that go up: not restarted");
        CHECK(bs_svc_restarted(0, 3, "ab12", 0, 9, "cd34"), "another start id with the counts 0 -> 0: restarted");
        CHECK(!bs_svc_restarted(0, 3, "ab12", 0, 9, ""), "one read without a start id: the ids are not compared");
        CHECK(bs_svc_restarted(3, -1, "", 1, -1, ""), "the reset count went down: restarted");
        CHECK(!bs_reset_events("{\"ok\":true,\"result\":{\"events\":[{\"kind\":\"wedged\",\"pci\":\"0000:03:00.0\",\"boot_s\":99.5},"
                                "{\"kind\":\"wedged\",\"pci\":\"0000:03:00.0\",\"boot_s\":101.0},{\"kind\":\"wedged\",\"pci\":\"0000:0c:00.0\",\"boot_s\":102},"
                                "{\"kind\":\"events-lost\",\"pci\":\"0000:0c:00.0\",\"boot_s\":103},{\"kind\":\"wedged\",\"boot_s\":104}]}}",
                                "0000:03:00.0", 100.0, &m, &o, &k2) && m == 3 && o == 1 && k2 == 5,
              "the events from the step's start on: one before it is not counted; lost events and a reset with no card count for this card");
        CHECK(bs_reset_events("{\"ok\":false,\"error\":\"x\"}", "0000:03:00.0", 0, &m, &o, &k2) == -1, "a refusal is not an answer");
        bs_svc_pin(1, 0, 1, 0, 1, 64, 0, &m, &o, &u, &pin);
        CHECK(m == 1 && !o && !u && !pin, "a reset of this card: this card's");
        bs_svc_pin(2, 0, 0, 2, 2, 64, 0, &m, &o, &u, &pin);
        CHECK(!m && o == 2 && !u, "only another card's resets: another card's (no verdict)");
        bs_svc_pin(70, 0, 0, 64, 64, 64, 0, &m, &o, &u, &pin);
        CHECK(!m && u == 70, "a full list of 64 on two cards: SRS cannot tell (no verdict)");
        bs_svc_pin(70, 0, 0, 64, 64, 64, 1, &m, &o, &u, &pin);
        CHECK(m == 70 && pin && !u, "... on a PC with one graphics card: this card's (a failure)");
        bs_svc_pin(3, 0, 0, 1, 1, 64, 0, &m, &o, &u, &pin);
        CHECK(u == 3, "fewer events of another card than were counted: SRS cannot tell");
        bs_svc_pin(1, 1, 0, 0, 0, 64, 0, &m, &o, &u, &pin);
        CHECK(u == 1, "the events could not be asked: SRS cannot tell");
    }
    printf(fails ? "burner_search_unit: %d FAILED\n" : "burner_search_unit: all ok\n", fails);
    return fails != 0;
}
