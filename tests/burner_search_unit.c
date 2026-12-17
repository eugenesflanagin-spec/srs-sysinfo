/* tests/burner_search_unit.c - the deciding part of SRS Burner's searches (burner_search.c, 3.0 phase 6), alone: the
 * plan and its limits (the service's floor, the suggested floor, the typed confirmation, a step that never finished),
 * the judge of every way a step test can end, the suggestion and its margin, the event lines and the run records.
 * 3.0 phase 9: "Find best VRAM speed" - the plan from the card's present memory clock, the bandwidth rule (a step with no
 * wrong values whose bandwidth stopped rising or fell FAILS), the suggestion one step below the best, the memory error
 * counters' reader and the VRAM load's wrong values.
 * Pure functions: no service, no GPU. Also the kernel-log reader's summary (kmsg_watch.c, used by gpu-burn --watch-kernel
 * and the search) on one made-up log file in a throw-away folder (SRS_TEST_KMSG).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_search.h"
#include "burner_pulse.h"
#include "tjson.h"
#include "kmsg_watch.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok    %s\n", what); else { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static bs_bounds B(int floor, int crash)
{
    bs_bounds b = { -200, 0, floor, -110, crash, 0, BS_NONE };
    return b;
}
/* the clock: the driver's -500 .. hi MHz, the service's ceiling, the suggested cap +500, the card at now */
static bs_bounds BC(int hi, int ceiling, int crash, int now)
{
    bs_bounds b = { -500, hi, ceiling, 500, crash, now, BS_NONE };
    return b;
}
/* the power limit: lo .. hi W, the card at now, its factory limit */
static bs_bounds BP(int lo, int hi, int now, int factory)
{
    bs_bounds b = { lo, hi, lo, lo, BS_NONE, now, now < factory ? now : factory };
    return b;
}
/* a passing step with this speed (0 = none in the JSON) */
static const char *JS(double gflops)
{
    static char b[400];
    if (gflops > 0) snprintf(b, sizeof b, "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"gflops_avg\":%.1f}", gflops);
    else snprintf(b, sizeof b, "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0}");
    return b;
}
static void speed(int rule, double prev, double best, double now, double watts, const char *unconf, const char *want, int verdict, const char *what)
{
    bs_step_in in;
    bs_step_out o;
    memset(&in, 0, sizeof in);
    in.json = JS(now);
    in.speed_rule = rule;
    in.prev_gflops = prev;
    in.best_gflops = best;
    in.drop_pct = 2;
    in.watts = watts;
    in.unconfirmed = unconf;
    bs_judge(&in, &o);
    if (o.verdict == verdict && !strcmp(o.failure, want)) printf("  ok    speed: %s -> %s\n", what, want[0] ? want : "pass");
    else { printf("  FAIL  speed: %s -> %s/%d (want %s/%d)\n", what, o.failure, o.verdict, want, verdict); fails++; }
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
        /* 3.0 Codex review run 3 F8: the runner's kernel-log reader lost lines: a pass has no verdict, a finding still fails */
        memset(&in, 0, sizeof in); in.exit_code = 0; in.json = J("pass", 0, "completed", 0); in.kmsg_gap = "3 kernel-log lines lost";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "kernel-log-gap") && strstr(o.detail, "3 kernel-log lines lost") &&
              strstr(bs_failure_words("kernel-log-gap"), "may have been missed"), "F8: lost kernel-log lines during a step that passed: no verdict (kernel-log-gap)");
        in.kmsg_events = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "kernel-reset"), "  ... a reset the reader did see still fails it");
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
        memset(&in, 0, sizeof in); in.exit_code = 0;   /* 3.0 RTM L57: a step with less than 1 GiB filled on a graphics card */
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"end\":\"completed\",\"errors\":0,\"fill_mb\":700,\"partial_fill\":true}";
        bs_judge(&in, &o);
        CHECK(strstr(o.detail, "only 700 MiB of the video memory was tested"), "a partial fill: the step says only 700 MiB of the video memory was tested");
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"end\":\"completed\",\"errors\":0,\"fill_mb\":7000,\"partial_fill\":false}";
        bs_judge(&in, &o);
        CHECK(!strstr(o.detail, "video memory was tested"), "a full fill: no such note");
        memset(&in, 0, sizeof in); in.exit_code = 15;   /* 3.0 RTM L54: exit 15 for a sensor that stopped answering */
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"ended-early\",\"exit\":15,\"end\":\"temperature-limit\",\"reason\":\"a temperature sensor stopped answering (the GPU was not reported too hot): its edge temperature could not be read 4 times in a row\"}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && strstr(o.detail, "a temperature sensor stopped answering") && !strstr(o.detail, "reached the temperature limit"),
              "exit 15 for a lost sensor: no verdict, and it does not say \"reached the temperature limit\"");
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
    /* 3.0, "follow the moved floor": the service reports the suggested floor -150 with its floor -150 */
    b = B(-150, BS_NONE); b.suggest_floor = -150;
    bs_cfg_default(&c, BS_AX_VOLTAGE);
    CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == -110, "moved floor -150 (suggested floor -150): the default stop is still -110 mV");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.stop = -120;
    CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "typed") && strstr(why, "-110"), "... -120 without the typed value: refused (the edge stays -110)");
    bs_cfg_default(&c, BS_AX_VOLTAGE); c.stop = -150;
    CHECK(!bs_check(&c, &b, 1, why, sizeof why), "... -150 typed: allowed");
    CHECK(bs_suggest(&c, &b, 1, -150, &s, why, sizeof why) && s == -130, "... -150 passed: the suggestion is -130 (margin kept, follows the floor)");
    CHECK(bs_suggest(&c, &b, 1, -140, &s, why, sizeof why) && s == -120, "... -140 passed: -120 (deeper than -110)");
    b.suggest_floor = -110;
    CHECK(bs_suggest(&c, &b, 1, -140, &s, why, sizeof why) && s == -110, "the default suggested floor: -140 passed gives -110, as before");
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
        CHECK(bs_event_parse("{\"event\":\"step_back\",\"t_s\":9,\"run\":\"u1\",\"value\":-40,\"ok\":false,\"skipped\":true,\"detail\":\"x\"}", &e) && e.kind == BSE_BACK && !e.ok &&
              e.skipped, "step_back left out on purpose (RTM review L85): skipped true");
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
        for (i = 0; (t = bs_warning_par(BS_AX_VOLTAGE, i, &head)); i++) {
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
        /* RTM review M27: "Failed to initialize parser" (a program that keeps using the GPU context an earlier reset took
           away; no card address) is shown, but it is no reset: kw_count_card_resets leaves it out */
        if ((f = fopen(path, "w"))) {
            for (i = 0; i < 4; i++) fprintf(f, "3,%d,1,-;[drm:amdgpu_cs_ioctl [amdgpu]] *ERROR* Failed to initialize parser -125!\n", 50 + i);
            fclose(f);
        }
        k = kw_open(why, sizeof why);
        if (k) {
            const kw_event *ev;
            int ne;
            kw_poll(k);
            ne = kw_events(k, &ev);
            CHECK(ne == 4 && !strcmp(ev[0].kind, "parser-error") && kw_count_card(k, "0000:03:00.0") == 4, "four parser lines: kept and counted as lines (shown)");
            CHECK(kw_count_card_resets(k, "0000:03:00.0") == 0 && kw_count_card_resets(k, NULL) == 0, "... but not one of them is a reset (the verdicts count 0)");
            kw_close(k);
        } else CHECK(0, "the parser log opens");
        if ((f = fopen(path, "a"))) {   /* a real reset after them: counted (also its parser line that follows it) */
            fprintf(f, "3,60,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n");
            fprintf(f, "3,61,1,-;[drm:amdgpu_cs_ioctl [amdgpu]] *ERROR* Failed to initialize parser -125!\n");
            fprintf(f, "3,62,1,-;amdgpu 0000:0c:00.0: [drm] *ERROR* ring sdma0 timeout, signaled seq=1, emitted seq=3\n");
            fclose(f);
        }
        k = kw_open(why, sizeof why);
        if (k) {
            kw_poll(k);
            CHECK(kw_count_card_resets(k, "0000:03:00.0") == 1 && kw_count_card(k, "0000:03:00.0") == 6,
                  "a ring timeout after them: 1 reset line of this card (6 lines in all: the parser lines are shown)");
            CHECK(kw_count_card_resets(k, "0000:0c:00.0") == 1 && kw_count_card_resets(k, "") == 2, "another card's ring timeout is that card's; every card: 2");
            kw_close(k);
        } else CHECK(0, "the parser log opens again");
        /* 3.0 Codex review run 3 */
        if ((f = fopen(path, "w"))) {   /* F9: card 0c's ring timeout, then one with NO address (an older kernel's) */
            fprintf(f, "3,70,1,-;amdgpu 0000:0c:00.0: [drm] *ERROR* ring sdma0 timeout, signaled seq=1, emitted seq=3\n");
            fprintf(f, "3,71,1,-;[drm:amdgpu_job_timedout [amdgpu]] *ERROR* ring gfx timeout, signaled seq=5, emitted seq=7\n");
            fprintf(f, "3,72,1,-;[drm:amdgpu_cs_ioctl [amdgpu]] *ERROR* Failed to initialize parser -125!\n");
            fclose(f);
        }
        k = kw_open(why, sizeof why);
        if (k) {
            kw_poll(k);
            CHECK(kw_count_card_resets(k, "0000:03:00.0") == 1, "F9: a ring timeout with no address after another card's line counts for THIS card too");
            CHECK(kw_count_card_resets(k, "0000:0c:00.0") == 2 && kw_count_card(k, "0000:0c:00.0") == 3, "  ... and for 0c (its own + the unknown one; the parser line is 0c's follow-up)");
            CHECK(kw_count_card_resets(k, "0000:03:00.0,0000:0c:00.0") == 2, "F16: the set 03 + 0c: 2 resets (the one with no address counted once)");
            kw_close(k);
        } else CHECK(0, "the F9 log opens");
        {   /* F22: the host name and a UUID in a kept line are masked (the name is this PC's; it is never printed) */
            char host[256] = "";
            if (!gethostname(host, sizeof host) && strlen(host) >= 2 && strcasecmp(host, "localhost") && (f = fopen(path, "w"))) {
                const kw_event *ev;
                const char *const *oth;
                fprintf(f, "3,80,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout on %s, id 12345678-9abc-def0-1234-56789abcdef0\n", host);
                fprintf(f, "3,81,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* Process information: process game-%s pid 77 thread game pid 77\n", host);
                fprintf(f, "3,82,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* something else on %s\n", host);
                fclose(f);
                k = kw_open(why, sizeof why);
                if (k) {
                    int ne, no;
                    kw_poll(k);
                    ne = kw_events(k, &ev);
                    no = kw_others(k, &oth);
                    CHECK(ne == 1 && !strstr(ev[0].text, host) && !strstr(ev[0].text, "12345678-9abc") && strstr(ev[0].text, "ring gfx_0.0.0"),
                          "F22: the event's text keeps the line, without the host name and the UUID");
                    CHECK(ne == 1 && ev[0].process[0] && !strstr(ev[0].process, host) && !strncmp(ev[0].process, "game-", 5), "  ... the program it names: the host name masked");
                    CHECK(no == 1 && !strstr(oth[0], host) && strstr(oth[0], "something else on"), "  ... a driver error line not in the table: the same");
                    kw_close(k);
                } else CHECK(0, "the F22 log opens");
            } else printf("  skip  F22 (this PC's host name is too short or generic to be masked)\n");
        }
        if ((f = fopen(path, "w"))) {   /* F8: a line longer than the reader's buffer is dropped - and counted as lost */
            int j;
            fprintf(f, "3,90,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* ");
            for (j = 0; j < 9000; j++) fputc('x', f);
            fprintf(f, "\n3,91,1,-;amdgpu 0000:03:00.0: [drm] fine\n");
            fclose(f);
        }
        k = kw_open(why, sizeof why);
        if (k) {
            kw_poll(k);
            CHECK(kw_lost(k) == 1, "F8: one line too long for the reader: counted as lost");
            kw_close(k);
        } else CHECK(0, "the F8 log opens");
        /* RTM review L84: the tail after the load is the test's only in a test (SRS_TESTING=1) */
        setenv("SRS_TEST_KWATCH_TAIL_S", "0.3", 1);
        CHECK(kw_tail_s() > 0.29 && kw_tail_s() < 0.31, "SRS_TESTING=1: the test's tail (0.3 s)");
        unsetenv("SRS_TESTING");
        CHECK(kw_tail_s() == 5.0, "without SRS_TESTING=1 the test switch does nothing: 5 s");
        setenv("SRS_TESTING", "1", 1);
        setenv("SRS_TEST_KWATCH_TAIL_S", "x", 1);
        CHECK(kw_tail_s() == 5.0, "a tail that is no number: 5 s");
        unsetenv("SRS_TEST_KWATCH_TAIL_S");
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
    puts("== Find a safe overclock: the plan, the pause axis, the speed-drop rule, the suggestion (3.0 phase 8)");
    {
        int ax = bs_axis_find("overclock");
        char vb[16];
        CHECK(ax == BS_AX_CLOCK && bs_axis_find("efficiency") == BS_AX_POWER && bs_axis_find("undervolt") == BS_AX_VOLTAGE && bs_axis_find("vram") == BS_AX_VRAM && bs_axis_find("memory") < 0, "the four searches by their words");
        CHECK(bs_axes[ax].dir == 1 && bs_axes[ax].pause && bs_axes[ax].judge == BSJ_SPEED_DROP && !strcmp(bs_axes[ax].key, "sclk_offset_mhz"), "the overclock goes up, pauses, and has the speed rule");
        CHECK(!bs_axes[BS_AX_VOLTAGE].pause && bs_axes[BS_AX_VOLTAGE].judge == BSJ_ERRORS, "the undervolt neither pauses nor has a speed rule");
        CHECK(!strcmp(bs_val(BS_AX_CLOCK, 25, vb, sizeof vb), "+25") && !strcmp(bs_val(BS_AX_POWER, 290, vb, sizeof vb), "290") && !strcmp(bs_val(BS_AX_VOLTAGE, -80, vb, sizeof vb), "-80"), "values as text: +25, 290, -80");
        bs_cfg_default(&c, ax);
        b = BC(1000, 1000, BS_NONE, 0);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 0 && c.stop == 1000 && c.step == 25 && c.margin == 50, "defaults: 0 MHz up to the ceiling +1000 in 25 MHz steps, margin 50");
        n = bs_plan(&c, v, BS_MAX_STEPS);
        CHECK(n == 41 && v[0] == 0 && v[1] == 25 && v[20] == 500 && v[40] == 1000, "41 values, every one higher than the one before");
        bs_cfg_default(&c, ax);
        b = BC(1000, 1000, BS_NONE, 300);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 300, "the card at +300 MHz: the search starts there (design 4.6)");
        bs_cfg_default(&c, ax);
        b = BC(1000, 1000, BS_NONE, -100);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 0, "the card at -100 MHz: the search starts at 0");
        bs_cfg_default(&c, ax);
        b = BC(400, 1000, BS_NONE, 0);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == 400, "a driver range that ends at +400: never past it");
        bs_cfg_default(&c, ax);
        b = BC(1000, 600, BS_NONE, 0);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == 600, "the administrator's ceiling at +600: never past it");
        bs_cfg_default(&c, ax); c.stop = 700;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "clock ceiling"), "--to above the ceiling is refused, with the ceiling named");
        bs_cfg_default(&c, ax); c.start = -25;
        b = BC(1000, 1000, BS_NONE, 0);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "0 MHz or higher"), "a start below 0 is refused: the search only raises the clock");
        bs_cfg_default(&c, ax); c.step = 5;
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "a 5 MHz step is refused (10 to 100)");
        bs_cfg_default(&c, ax); c.margin = 10;
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "a 10 MHz margin is refused (25 to 200)");
        bs_cfg_default(&c, ax); c.drop_pct = 0;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "1 to 10"), "a speed drop of 0 % is refused");
        bs_cfg_default(&c, ax); c.step = 10;
        b = BC(5000, 5000, BS_NONE, 0);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "more than"), "more than 128 values is refused, not cut short silently");
        bs_cfg_default(&c, ax);
        b = BC(1000, 1000, 450, 0);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == 425, "a step at +450 never finished: the search stops one step BELOW it");
        bs_cfg_default(&c, ax); c.start = 450;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "never finished"), "... and a search that starts on it is refused");
        /* the suggestion: the margin lower, never below 0, above the cap only with past_ok */
        bs_cfg_default(&c, ax);
        b = BC(1000, 1000, BS_NONE, 0);
        bs_check(&c, &b, 0, why, sizeof why);
        CHECK(bs_suggest(&c, &b, 1, 300, &s, why, sizeof why) && s == 250, "+300 passed: suggested +250 (50 MHz lower)");
        CHECK(!bs_suggest(&c, &b, 1, 50, &s, why, sizeof why) && strstr(why, "overclock"), "+50 passed: nothing left to suggest");
        CHECK(!bs_suggest(&c, &b, 1, 25, &s, why, sizeof why), "+25 passed: never a suggestion below 0");
        CHECK(bs_suggest(&c, &b, 1, 500, &s, why, sizeof why) && s == 450, "+500 passed (the cap): suggested +450");
        CHECK(bs_suggest(&c, &b, 1, 700, &s, why, sizeof why) && s == 500, "+700 as last good WITHOUT the typed number: the suggestion is held at the cap");
        c.past_ok = 1;
        CHECK(bs_suggest(&c, &b, 1, 700, &s, why, sizeof why) && s == 650, "+700 passed after the typed number: suggested +650");
        bs_cfg_default(&c, BS_AX_VOLTAGE); c.past_ok = 1;
        b = B(-150, BS_NONE);
        bs_check(&c, &b, 0, why, sizeof why);
        CHECK(bs_suggest(&c, &b, 1, -140, &s, why, sizeof why) && s == -110, "the undervolt: past_ok never lifts the -110 mV rule");
        /* the speed rule */
        speed(BS_SPEED_DROP, 0, 0, 100, -1, NULL, "", BSV_PASS, "the first step has nothing to compare with");
        speed(BS_SPEED_DROP, 100, 100, 104, -1, NULL, "", BSV_PASS, "faster clock, higher speed");
        speed(BS_SPEED_DROP, 100, 100, 98.5, -1, NULL, "", BSV_PASS, "1.5 % slower: inside the noise");
        speed(BS_SPEED_DROP, 100, 100, 97.9, -1, NULL, "speed-drop", BSV_FAIL, "FASTER CLOCK, LOWER SPEED (2.1 % below the step before)");
        speed(BS_SPEED_DROP, 98.5, 102, 97.5, -1, NULL, "speed-drop", BSV_FAIL, "a slow slide: 1 % below the step before but 4.4 % below the fastest");
        speed(BS_SPEED_DROP, 98.5, 100, 97.5, -1, NULL, "", BSV_PASS, "1 % below the step before, 2.5 % below the fastest: passes");
        speed(BS_SPEED_DROP, 100, 100, 0, -1, NULL, "no-speed", BSV_NOVERDICT, "a pass without a speed: no verdict (the rule cannot be applied)");
        speed(BS_SPEED_DROP, 100, 100, 90, -1, "the session has ended", "session-unconfirmed", BSV_NOVERDICT, "a drop that cannot be confirmed is no verdict, not a failure");
        speed(BS_SPEED_NONE, 100, 100, 50, -1, NULL, "", BSV_PASS, "no speed rule (the undervolt, a final-check load): half the speed still passes");
        speed(BS_SPEED_TABLE, 100, 100, 50, 200, NULL, "", BSV_PASS, "the table: a slower row passes (it is measured, not judged)");
        speed(BS_SPEED_TABLE, 0, 0, 50, -1, NULL, "no-power", BSV_NOVERDICT, "the table: a row without a power draw has no verdict");
        speed(BS_SPEED_TABLE, 0, 0, 0, 200, NULL, "no-speed", BSV_NOVERDICT, "the table: a row without a speed has no verdict");
        {   /* a failure beats the speed rule; a pause is never judged by it */
            bs_step_in in;
            bs_step_out o;
            memset(&in, 0, sizeof in);
            in.exit_code = 11; in.json = J("fail", 11, "completed", 7); in.speed_rule = BS_SPEED_DROP; in.prev_gflops = 1000;
            bs_judge(&in, &o);
            CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "compute-errors"), "wrong results stay wrong results on the clock axis");
            memset(&in, 0, sizeof in);
            in.pause = 1; in.speed_rule = BS_SPEED_DROP; in.prev_gflops = 1000;
            bs_judge(&in, &o);
            CHECK(o.verdict == BSV_PASS, "a pause with no finding passes whatever the speed rule");
            memset(&in, 0, sizeof in);
            in.pause = 1; in.kmsg_events = 1;
            bs_judge(&in, &o);
            CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "kernel-reset"), "a reset while the search waits at the cap is a failure");
        }
        CHECK(strstr(bs_failure_words("speed-drop"), "useful point") && strstr(bs_failure_words("no-speed"), "no verdict"), "the new failure words");
    }
    puts("== 3.1.0: values that crashed the card (never put back automatically)");
    {
        bs_record r;
        CHECK(bs_failure_unstable("kernel-reset") && bs_failure_unstable("compute-errors") && bs_failure_unstable("no-answer") && bs_failure_unstable("card-gone"),
              "a GPU reset, wrong results, a GPU that stopped answering, a lost card: unstable");
        CHECK(!bs_failure_unstable("speed-drop") && !bs_failure_unstable("stopped") && !bs_failure_unstable("temperature-limit") && !bs_failure_unstable("") &&
              !bs_failure_unstable(NULL) && !bs_failure_unstable("bandwidth-flat"), "a speed rule, Stop, the temperature limit, no failure: not unstable");
        CHECK(bs_value_unsafe(BS_AX_VOLTAGE, -150, -150) && bs_value_unsafe(BS_AX_VOLTAGE, -160, -150) && !bs_value_unsafe(BS_AX_VOLTAGE, -140, -150),
              "the voltage offset: -150 and -160 mV are as deep as a crash at -150 mV, -140 mV is not");
        CHECK(bs_value_unsafe(BS_AX_CLOCK, 400, 400) && bs_value_unsafe(BS_AX_CLOCK, 425, 400) && !bs_value_unsafe(BS_AX_CLOCK, 375, 400) &&
              bs_value_unsafe(BS_AX_VRAM, 1400, 1375) && !bs_value_unsafe(BS_AX_VRAM, 1350, 1375), "the clocks: as high or higher is unsafe");
        CHECK(!bs_value_unsafe(BS_AX_POWER, 300, 300) && !bs_value_unsafe(BS_AX_VOLTAGE, BS_NONE, -150) && !bs_value_unsafe(BS_AX_VOLTAGE, -150, BS_NONE),
              "the power limit, or a value not known: never");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"undervolt-plan-x\",\"kind\":\"undervolt\",\"first_fail\":-150,\"failure\":\"kernel-reset\"}", &r) &&
              r.first_fail == -150 && !strcmp(r.failure, "kernel-reset"), "a run record's first failing value is read back");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"x\",\"kind\":\"undervolt\",\"first_fail\":null}", &r) && r.first_fail == BS_NONE,
              "  ... and none when it is null");
    }
    puts("== Find best efficiency: only lower power limits, the table's suggestion (3.0 phase 8)");
    {
        bs_row r[6] = { { 290, 100, 290 }, { 274, 99, 272 }, { 258, 97, 250 }, { 242, 93, 230 }, { 226, 88, 214 }, { 212, 80, 200 } };
        int idx;
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(212, 374, 290, 304);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 290 && c.stop == 212 && c.step == 15, "the card at 290 W (factory 304): from 290 W down to the lowest 212 W, a fifth of the way each");
        n = bs_plan(&c, v, BS_MAX_STEPS);
        CHECK(n == 6 && v[0] == 290 && v[5] == 215, "6 rows, every one lower than the one before");
        { int k, up = 0; for (k = 0; k < n; k++) if (v[k] > 290) up = 1; CHECK(!up, "no row above the limit the card has"); }
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(212, 374, 374, 304);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 304, "the card at 374 W, ABOVE factory: the table starts at the factory limit 304 W, never above");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 300;
        b = BP(212, 374, 290, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "never raises"), "--start above the limit the card has is REFUSED (never more power)");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 330;
        b = BP(212, 374, 374, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "304"), "--start above the factory limit is REFUSED even when the card has more");
        /* 3.1.0 (the owner's hands-on test): the typed start above factory - never above the present limit, never above the maximum */
        bs_cfg_default(&c, BS_AX_POWER); c.start = 374;
        b = BP(212, 374, 374, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "--confirm start=374"), "3.1.0: --start 374 without the typed number: refused, and it says how to confirm it");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 374; c.above_ok = 1;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 374 && c.stop == 212 && c.step == 32, "3.1.0: --start 374 typed: from 374 W down to 212 W");
        n = bs_plan(&c, v, BS_MAX_STEPS);
        CHECK(n == 6 && v[0] == 374 && v[1] == 342 && v[5] == 214, "  ... 374, 342, ... 214 W: only down from the typed start");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 340; c.above_ok = 1;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 340, "3.1.0: a typed start between factory and the present limit (340 W) is allowed");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 375; c.above_ok = 1;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "374"), "3.1.0: --start 375 typed: refused (above the present limit and the maximum)");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 340; c.above_ok = 1;
        b = BP(212, 374, 330, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "330"), "3.1.0: typed, but above the card's present limit (330 W): refused (a search never raises it)");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 310; c.above_ok = 1;
        b = BP(212, 374, 304, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "never raises"), "3.1.0: a card AT factory: a typed start above it is refused");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 340; c.stop = 340; c.one_row = 1;
        b = BP(212, 374, 374, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "3.1.0: one row at 340 W without the typed number: refused");
        c.above_ok = 1;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && bs_plan(&c, v, BS_MAX_STEPS) == 1 && v[0] == 340, "3.1.0: a Quick tune Test of one power limit (typed): one row");
        bs_cfg_default(&c, BS_AX_POWER); c.start = 290; c.stop = 290;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "no lower power limit"), "3.1.0: one row without one_row (a search): still refused");
        bs_cfg_default(&c, BS_AX_POWER); c.stop = 200;
        b = BP(212, 374, 290, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "lowest"), "--to below the card's lowest power limit is refused");
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(212, 374, 214, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "no lower power limit"), "a card already at its lowest limit: nothing to compare");
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(212, 374, 290, 304); b.origin = BS_NONE;
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "no factory limit known: no search");
        bs_cfg_default(&c, BS_AX_POWER); c.margin = 20;
        b = BP(212, 374, 290, 304);
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "the table has no margin");
        bs_cfg_default(&c, BS_AX_POWER); c.share_pct = 40;
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "a share below 50 % is refused");
        bs_cfg_default(&c, BS_AX_POWER);
        bs_check(&c, &b, 0, why, sizeof why);
        CHECK(!bs_suggest(&c, &b, 1, 258, &s, why, sizeof why), "bs_suggest gives nothing for the table (no margin search)");
        /* work per watt: 0.345, 0.364, 0.388, 0.404, 0.411, 0.400; 90 % of 100 keeps rows down to 242 W (93) */
        CHECK(bs_table_suggest(r, 6, 90, &idx, why, sizeof why) && idx == 3 && r[idx].value == 242, "keeps 90 %: 242 W (the best work per watt among the rows that are fast enough)");
        CHECK(bs_table_suggest(r, 6, 85, &idx, why, sizeof why) && r[idx].value == 226, "keeps 85 %: 226 W");
        CHECK(bs_table_suggest(r, 6, 50, &idx, why, sizeof why) && r[idx].value == 226, "keeps 50 %: still 226 W (212 W does less work per watt)");
        CHECK(!bs_table_suggest(r, 6, 100, &idx, why, sizeof why) && strstr(why, "kept 100 %"), "keeps 100 %: no lower limit is as fast");
        CHECK(!bs_table_suggest(r, 1, 90, &idx, why, sizeof why), "one row: nothing to compare");
        { bs_row f2[3] = { { 290, 100, 250 }, { 270, 99, 250 }, { 250, 98, 250 } };   /* the card never drew less: nothing gained */
          CHECK(!bs_table_suggest(f2, 3, 90, &idx, why, sizeof why) && strstr(why, "more work per watt"), "no row does more work per watt: no suggestion"); }
        { bs_row f3[3] = { { 290, 100, 290 }, { 300, 110, 200 }, { 270, 99, 260 } };   /* a row ABOVE the first can never win */
          CHECK(bs_table_suggest(f3, 3, 90, &idx, why, sizeof why) && f3[idx].value == 270, "a row above the first row's limit is never suggested, however good"); }
        { bs_row f4[2] = { { 290, 100, 0 }, { 270, 99, 250 } };
          CHECK(!bs_table_suggest(f4, 2, 90, &idx, why, sizeof why), "a first row without a power draw: no suggestion"); }
    }
    puts("== the new event fields and warnings (3.0 phase 8)");
    {
        bs_event e;
        bs_record r;
        const char *head, *t;
        int i, cap = 0, never = 0, lower = 0;
        CHECK(bs_event_parse("{\"event\":\"pause\",\"t_s\":900.0,\"run\":\"o1\",\"value\":525,\"to\":1000,\"cap\":500,\"wait_s\":600,\"text\":\"x\"}", &e) &&
              e.kind == BSE_PAUSE && e.value == 525 && e.to == 1000 && e.cap == 500 && e.wait_s == 600, "the pause event");
        CHECK(bs_event_parse("{\"event\":\"pause_end\",\"run\":\"o1\",\"confirmed\":true}", &e) && e.kind == BSE_PAUSE_END && e.confirmed, "pause_end, confirmed");
        CHECK(bs_event_parse("{\"event\":\"pause_end\",\"run\":\"o1\",\"confirmed\":false}", &e) && !e.confirmed, "pause_end, not confirmed");
        CHECK(bs_event_parse("{\"event\":\"pause_end\",\"run\":\"o1\",\"confirmed\":\"true\"}", &e) && !e.confirmed, "a confirmed that is not the JSON true is not confirmed");
        CHECK(bs_event_parse("{\"event\":\"search_start\",\"run\":\"o1\",\"kind\":\"overclock\",\"total\":41}", &e) && !strcmp(e.search, "overclock"), "search_start names the search");
        CHECK(bs_event_parse("{\"event\":\"step_result\",\"run\":\"e1\",\"value\":258,\"verdict\":\"pass\",\"gflops\":97.0,\"watts\":250.4}", &e) && e.watts > 250 && e.watts < 251, "a row's mean power draw");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"run\":\"o1\",\"ending\":\"cap\",\"suggestion\":450,\"checked\":true}", &e) && !strcmp(e.ending, "cap") && !e.past_cap, "the ending at the cap");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"o1\",\"kind\":\"overclock\",\"suggestion\":650,\"past_cap_confirmed\":true}", &r) && r.past_cap && !strcmp(r.kind, "overclock"), "a run record that went past the cap");
        {   /* the typed number and the answer file of the pause */
            char ty[40];
            CHECK(bs_typed_is("600", 600) && bs_typed_is(" +600 \n", 600) && bs_typed_is("\t600", 600), "typed: 600, +600 and spaces around it");
            CHECK(!bs_typed_is("", 600) && !bs_typed_is(NULL, 600) && !bs_typed_is("6000", 600) && !bs_typed_is("60", 600) && !bs_typed_is("600 MHz", 600) &&
                  !bs_typed_is("-600", 600) && !bs_typed_is("yes", 600) && !bs_typed_is("++600", 600) && !bs_typed_is("0600", 600) && !bs_typed_is("600.0", 600),
                  "typed: nothing else is the number (empty, 6000, 60, \"600 MHz\", -600, yes, 0600, 600.0)");
            CHECK(bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"o1\",\"typed\":\"600\"}", "o1", ty, sizeof ty) == BS_ANSWER_TYPED && !strcmp(ty, "600"), "an answer for this run");
            CHECK(bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"o2\",\"typed\":\"600\"}", "o1", ty, sizeof ty) == BS_ANSWER_NONE && !ty[0], "another run's answer does not count");
            CHECK(bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"o1\",\"decline\":true}", "o1", ty, sizeof ty) == BS_ANSWER_DECLINE, "a decline");
            CHECK(bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"o1\",\"typed\":600}", "o1", ty, sizeof ty) == BS_ANSWER_NONE, "a number that was not typed as text does not count");
            CHECK(bs_answer_parse("{\"format\":\"something\",\"run\":\"o1\",\"typed\":\"600\"}", "o1", ty, sizeof ty) == BS_ANSWER_NONE &&
                  bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"o1\",\"typed\":\"600\"", "o1", ty, sizeof ty) == BS_ANSWER_NONE &&
                  bs_answer_parse("yes", "o1", ty, sizeof ty) == BS_ANSWER_NONE && bs_answer_parse(NULL, "o1", ty, sizeof ty) == BS_ANSWER_NONE &&
                  bs_answer_parse("{\"format\":\"srs-burner-answer\",\"run\":\"\",\"typed\":\"600\"}", "", ty, sizeof ty) == BS_ANSWER_NONE, "another format, a cut file, plain text, nothing, no run: no answer");
        }
        for (i = 0; (t = bs_warning_par(BS_AX_CLOCK, i, &head)); i++) {
            if (strstr(head, "suggested cap") && strstr(t, "type")) cap = 1;
            if (strstr(t, "never raises the power limit") && strstr(t, "never raises the voltage") && strstr(t, "never suggests more power")) never = 1;
        }
        CHECK(cap && never && i >= 6, "the overclock warning: the pause at the cap; never more power, never more voltage");
        for (i = 0; (t = bs_warning_par(BS_AX_POWER, i, &head)); i++) if (strstr(head, "only LOWERS") && strstr(t, "never suggests more power")) lower = 1;
        CHECK(lower && i >= 5, "the efficiency warning: it only lowers the power limit");
    }
    puts("== 3.0 phase 8 triple check: numbers that cannot be measurements, the table's limits, the history range");
    {
        double d = 7;
        bs_step_in in;
        bs_step_out o;
        bs_record r;
        int vv[BS_MAX_STEPS], nn;
        { const char *t = "1e309"; d = 7; CHECK(tj_decimal(t, &d) == t && d == 7, "tj_decimal: 1e309 leaves the number alone and reads nothing"); }
        { char big[420]; memset(big, '9', 400); big[400] = 0; d = 7; CHECK(tj_decimal(big, &d) == big && d == 7, "tj_decimal: 400 digits (past a double) is no number"); }
        { const char *t = "1e300"; CHECK(tj_decimal(t, &d) != t && isfinite(d) && d > 1e299, "tj_decimal: 1e300 is still read"); }
        { const char *t = "2.5e-3,"; CHECK(tj_decimal(t, &d) == t + 6 && d > 0.0024 && d < 0.0026, "tj_decimal: 2.5e-3"); }
        memset(&in, 0, sizeof in);
        in.speed_rule = BS_SPEED_DROP;
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"gflops_avg\":1e400}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-speed") && o.gflops == -1, "a speed of 1e400 (infinity) is no speed: no verdict, never the fastest step");
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"gflops_avg\":99999999999}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-speed"), "a speed of 99999999999 GFLOPS (above 10^8) is no speed");
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"gflops_avg\":1e8}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS && o.gflops == 1e8, "10^8 GFLOPS itself is still a speed");
        /* the table's power readings */
#define ROW(w, lim, ns, nw, lt, secs) (memset(&in, 0, sizeof in), in.speed_rule = BS_SPEED_TABLE, in.json = JS(100), in.watts = (w), in.watts_limit = (lim), \
                                       in.samples = (ns), in.watts_samples = (nw), in.watts_last_t = (lt), in.seconds_planned = (secs), bs_judge(&in, &o))
        ROW(250, 275, 119, 119, 59.5, 60);
        CHECK(o.verdict == BSV_PASS, "a row drawing 250 W at a 275 W limit, readings all through the step: measured");
        ROW(1, 275, 119, 119, 59.5, 60);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "power-implausible") && strstr(o.detail, "1 W drawn"), "1 W drawn at a 275 W limit: no verdict (power-implausible)");
        ROW(400, 275, 119, 119, 59.5, 60);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "power-implausible"), "400 W drawn at a 275 W limit (145 %): no verdict");
        ROW(302, 275, 119, 119, 59.5, 60);
        CHECK(o.verdict == BSV_PASS, "302 W at 275 W (110 %): still believable");
        ROW(82, 275, 119, 119, 59.5, 60);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "power-implausible"), "82 W at 275 W (below 30 %): no verdict");
        ROW(250, 275, 119, 50, 59.5, 60);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "power-implausible") && strstr(o.detail, "50 of 119"), "readings in fewer than half of the samples: no verdict");
        ROW(250, 275, 119, 60, 59.5, 60);
        CHECK(o.verdict == BSV_PASS, "readings in half of the samples or more: measured");
        ROW(250, 275, 119, 119, 20.0, 60);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "power-implausible") && strstr(o.detail, "stopped early"), "readings that stopped 20 s into a 60 s step: no verdict");
        ROW(250, 275, 1, 1, 1.0, 1);
        CHECK(o.verdict == BSV_PASS, "a 1 s step with its one sample (at 1.0 s): measured");
#undef ROW
        CHECK(strlen("power-implausible") < sizeof o.detail && strcmp(bs_failure_words("power-implausible"), "power-implausible"), "power-implausible has its own words");
        /* the default last row: half of the factory limit, at least the card's lowest, never below 1 W */
        CHECK(bs_eff_floor(212, 304) == 212 && bs_eff_floor(0, 304) == 152 && bs_eff_floor(0, BS_NONE) == 1 && bs_eff_floor(100, 305) == 153, "bs_eff_floor: max(lowest, half of factory), never below 1 W");
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(0, 374, 290, 304); b.suggest_floor = bs_eff_floor(0, 304);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == 152 && c.step == 27, "a driver whose lowest limit is 0 W: the table stops at half of factory (152 W), a fifth of that way each");
        nn = bs_plan(&c, vv, BS_MAX_STEPS);
        CHECK(nn == 6 && vv[5] >= 152, "  ... six rows, none below 152 W");
        bs_cfg_default(&c, BS_AX_POWER); c.stop = 100;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.stop == 100, "  ... --to 100 W (below half of factory) is still allowed, with no typed number (a lower limit is the safe way)");
        bs_cfg_default(&c, BS_AX_POWER); c.stop = 0;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "1 W or more"), "  ... --to 0 W: refused (never a row below 1 W)");
        bs_cfg_default(&c, BS_AX_POWER);
        b = BP(100, 374, 140, 304); b.suggest_floor = bs_eff_floor(100, 304);
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 140 && c.stop == 100, "a card already below half of factory (140 W): the table goes down to its lowest limit");
        /* the history range: the plan's last value, not its stop */
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"e1\",\"kind\":\"efficiency\",\"plan\":{\"start\":290,\"stop\":212,\"step\":15,\"values\":[290,275,260,245,230,215]}}", &r) &&
              r.start == 290 && r.stop == 212 && r.last_value == 215, "a run record: its last planned value (215 W), beside the plan's stop (212 W)");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"e2\",\"plan\":{\"start\":0,\"stop\":-30}}", &r) && r.last_value == BS_NONE, "  ... none when the record has no values");
        {   /* a whole summary reaches the readers (the efficiency numbers were cut at 100 and 300 characters) */
            char line[1500], txt[1100];
            bs_event e;
            memset(txt, 'a', 900); txt[900] = 0;
            snprintf(line, sizeof line, "{\"event\":\"search_end\",\"run\":\"e1\",\"text\":\"%s\"}", txt);
            CHECK(bs_event_parse(line, &e) && strlen(e.text) == 900, "search_end: a 900-character summary is read whole");
            snprintf(line, sizeof line, "{\"format\":\"srs-burner-run\",\"run\":\"e1\",\"summary\":\"%s\"}", txt);
            CHECK(bs_record_parse(line, &r) && strlen(r.summary) == 900, "a run record's 900-character summary is read whole");
        }
    }

    puts("== Find best VRAM speed: the plan, the bandwidth rule, the suggestion one step below the best (3.0 phase 9)");
    {
        bs_cfg c;
        bs_bounds b = { 97, 1500, 1500, 1500, BS_NONE, 1375, BS_NONE };   /* the made-up card: 97 .. 1500 MHz, now 1375 */
        bs_step_in in;
        bs_step_out o;
        int vv[BS_MAX_STEPS], nn, sug;
        char why[600], vb[16];
        long long sum;
        const char *head, *t;
        int i, oc = 0;
        CHECK(!strcmp(bs_axes[BS_AX_VRAM].key, "mclk_max_mhz") && bs_axes[BS_AX_VRAM].dir == 1 && bs_axes[BS_AX_VRAM].judge == BSJ_BANDWIDTH &&
              !bs_axes[BS_AX_VRAM].pause, "the VRAM axis: the highest memory clock, up, the bandwidth rule, no pause");
        CHECK(!strcmp(bs_val(BS_AX_VRAM, 1375, vb, sizeof vb), "1375"), "a memory clock as text without a sign: 1375");
        bs_cfg_default(&c, BS_AX_VRAM);
        CHECK(c.start == BS_NONE && c.step == 0 && c.margin == 0, "defaults: the start from the card, the step worked out from it (0 = the default), no margin of its own");
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 1375 && c.stop == 1500 && c.step == 25,
              "the start is the card's present memory clock (1375 MHz), the end the driver's highest (1500), 25 MHz steps");
        nn = bs_plan(&c, vv, BS_MAX_STEPS);
        CHECK(nn == 6 && vv[0] == 1375 && vv[1] == 1400 && vv[5] == 1500, "  ... 1375, 1400, ... 1500 MHz: six values, up");
        bs_cfg_default(&c, BS_AX_VRAM); c.margin = 25;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "one step below"), "a margin is refused (it suggests one step below the best)");
        bs_cfg_default(&c, BS_AX_VRAM); c.start = 1475;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "above the memory clock the card has now"),
              "3.0 phase 9 triple check: a start ABOVE the card's present memory clock (1475 > 1375 MHz): refused");
        bs_cfg_default(&c, BS_AX_VRAM); c.start = 1400;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "above the memory clock"), "  ... also one step above it (1400 MHz)");
        bs_cfg_default(&c, BS_AX_VRAM); c.start = 1375;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why) && c.start == 1375, "  ... the present value itself as the start: allowed");
        {
            bs_bounds b2 = b;
            b2.now = 1475;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(bs_check(&c, &b2, 0, why, sizeof why) && strstr(why, "fewer than 3 values"), "a card at 1475 MHz: 1475 .. 1500 MHz in 25 MHz steps are fewer than three values, refused");
            b2.now = BS_NONE;
            bs_cfg_default(&c, BS_AX_VRAM); c.start = 1300;
            CHECK(bs_check(&c, &b2, 0, why, sizeof why) && strstr(why, "cannot check a start"), "a start given while the card shows no memory clock now: refused (it cannot be checked)");
        }
        bs_cfg_default(&c, BS_AX_VRAM); c.step = 5;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "at least 14 MHz") && strstr(why, "noise"),
              "a 5 MHz step at 1375 MHz (0.36 %: it could never beat the best by 0.5 %): refused, with the smallest step that can (14 MHz)");
        bs_cfg_default(&c, BS_AX_VRAM); c.step = 13;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "at least 14 MHz"), "  ... 13 MHz too");
        bs_cfg_default(&c, BS_AX_VRAM); c.step = 14; c.stop = 1417;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why), "  ... 14 MHz (1.02 %) is allowed");
        CHECK(fabs(bs_bw_need_pct(1375, 1400) - 0.5) < 1e-9 && fabs(bs_bw_need_pct(1375, 1475) - 2500.0 / 1375) < 1e-9 && fabs(bs_bw_need_pct(0, 1400) - 0.5) < 1e-9,
              "the rise a faster step needs: 0.5 % for 25 MHz at 1375; a quarter of the clock's rise for 100 MHz (1.82 %); 0.5 % with no clocks");
        /* 3.0: the default step is the smallest that can show a rise - a card above 2500 MHz (the made-up card at 2518 MHz, as
           an RX 9070 XT reports) could not start a VRAM search with 25 MHz steps */
        CHECK(bs_vram_def_step(1375) == 25 && bs_vram_def_step(2500) == 25 && bs_vram_def_step(2501) == 30 && bs_vram_def_step(2518) == 30 &&
              bs_vram_def_step(3001) == 35 && bs_vram_def_step(5000) == 50 && bs_vram_def_step(0) == 25 && bs_vram_def_step(BS_NONE) == 25 &&
              bs_vram_def_step(20000) == 100,
              "the default VRAM step: 25 MHz up to 2500 MHz, then 1 % of the start rounded up to 5 MHz (30 at 2518, 35 at 3001, 50 at 5000); never above 100");
        CHECK(bs_vram_min_step(1375) == 14 && bs_vram_min_step(2500) == 25 && bs_vram_min_step(2518) == 26 && bs_vram_min_step(0) == 5,
              "the smallest step bs_check takes: 1 % of the start (14 at 1375, 25 at 2500, 26 at 2518)");
        {
            bs_bounds b3 = { 97, 2800, 2800, 2800, BS_NONE, 2518, BS_NONE };   /* the made-up card at 2518 MHz (97 .. 2800) */
            int v3[BS_MAX_STEPS], n3;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(!bs_check(&c, &b3, 0, why, sizeof why) && c.start == 2518 && c.step == 30 && c.stop == 2800,
                  "a card at 2518 MHz: the search starts with the default step of 30 MHz (25 MHz would be 0.99 %, refused)");
            n3 = bs_plan(&c, v3, BS_MAX_STEPS);
            CHECK(n3 == 10 && v3[0] == 2518 && v3[1] == 2548 && v3[9] == 2788, "  ... 2518, 2548, ... 2788 MHz: ten values");
            bs_cfg_default(&c, BS_AX_VRAM); c.step = 25;
            CHECK(bs_check(&c, &b3, 0, why, sizeof why) && strstr(why, "at least 26 MHz"), "  ... a 25 MHz step typed (--step 25): refused, naming 26 MHz");
            bs_cfg_default(&c, BS_AX_VRAM); c.step = 26;
            CHECK(!bs_check(&c, &b3, 0, why, sizeof why) && c.step == 26, "  ... 26 MHz typed (1.03 %): allowed (--step keeps working)");
            bs_cfg_default(&c, BS_AX_VRAM); c.start = 2400;
            CHECK(bs_check(&c, &b3, 0, why, sizeof why) && strstr(why, "below the memory clock the card has now (2518 MHz)"),
                  "  ... a start of 2400 MHz on that card (below its 2518 MHz): refused (3.1.0: the search only goes up from the card's value)");
        }
        bs_cfg_default(&c, BS_AX_VRAM); c.stop = 1600;
        CHECK(bs_check(&c, &b, 0, why, sizeof why), "a last value above the driver's highest (1600 MHz): refused");
        bs_cfg_default(&c, BS_AX_VRAM); c.start = 90;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "lowest memory clock"), "a start below the card's lowest memory clock: refused");
        bs_cfg_default(&c, BS_AX_VRAM); c.start = 1300;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "below the memory clock the card has now (1375 MHz)") && strstr(why, "only goes up"),
              "3.1.0: a start below the present value (1300 MHz, within the range) is refused - 3.0 allowed it and sent it as its first step");
        {   /* 3.1.0, the owner's hands-on test (2026-12-01): the owner's RX 9070 XT - OD_MCLK 0: 500 / 1: 1375 MHz, OD_RANGE MCLK
               97 .. 1500 MHz (pp_dpm_mclk's top level 1258 MHz is never a bound). 3.0.99 started at 1259 MHz; its first write
               lowered the memory clock and the PC froze */
            bs_bounds bo = { 500, 1500, 1500, 1500, BS_NONE, 1375, BS_NONE };
            int vo[BS_MAX_STEPS], no;
            bs_cfg_default(&c, BS_AX_VRAM); c.start = 1259;
            CHECK(bs_check(&c, &bo, 0, why, sizeof why) && strstr(why, "the start (1259 MHz) is below the memory clock the card has now (1375 MHz)"),
                  "the owner's card: a start of 1259 MHz (the run that froze the PC) is refused");
            bs_cfg_default(&c, BS_AX_VRAM); c.step = 50;
            CHECK(!bs_check(&c, &bo, 0, why, sizeof why) && c.start == 1375 && c.stop == 1500, "  ... with a 50 MHz step it starts at the card's 1375 MHz");
            no = bs_plan(&c, vo, BS_MAX_STEPS);
            CHECK(no == 3 && vo[0] == 1375 && vo[1] == 1425 && vo[2] == 1475, "  ... 1375 (the card as it is), 1425, 1475 MHz: nothing below 1375");
            bo.crash = 1259;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(bs_check(&c, &bo, 0, why, sizeof why) && strstr(why, "below the memory clock the card has now") && strstr(why, "Forget that step first"),
                  "  ... the frozen step's note (1259 MHz, below the card's 1375): refused with its own words - forget it first");
        }
        {
            bs_bounds bn = b;
            bn.now = BS_NONE;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(bs_check(&c, &bn, 0, why, sizeof why) && strstr(why, "highest memory clock"), "a card that does not show its memory clock: not searched");
            bn = b; bn.crash = 1450;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(!bs_check(&c, &bn, 0, why, sizeof why) && c.stop == 1425, "a step at 1450 MHz that never finished: the search stops one step below it (1425)");
            bn.crash = 1425;
            bs_cfg_default(&c, BS_AX_VRAM);
            CHECK(bs_check(&c, &bn, 0, why, sizeof why) && strstr(why, "Forget that step first") && strstr(why, "fewer than 3"),
                  "  ... one at 1425 MHz leaves only 1375 and 1400: refused (forget the step first) rather than a search that cannot suggest");
        }
        /* the judge: the VRAM load's numbers. FULL = a run that read every part back (passes, closing check) */
#define FULL ",\"fill_parts\":22,\"iterations\":50,\"passes\":2,\"closing_check\":true"
#define VJ(js_, best_, probe_) do { memset(&in, 0, sizeof in); in.json = js_; in.speed_rule = BS_SPEED_BANDWIDTH; in.vram_load = 1; in.best_bw = best_; in.probe_mb = probe_; \
                                    in.probe_reps = (probe_) ? 64 : 0; in.value = 1400; in.best_value = (best_) > 0 ? 1375 : 0; bs_judge(&in, &o); } while (0)
#define PJ(bw_) "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":" bw_ ",\"probe_mb\":256,\"probe_reps\":64" FULL "}"
        VJ(PJ("612.5"), 0, 0);
        CHECK(o.verdict == BSV_PASS && fabs(o.bw - 612.5) < 1e-9 && o.probe_mb == 256 && o.probe_reps == 64 && o.passes == 2 && o.closing,
              "the first step: passes with its bandwidth (612.5 GB/s, 256 MiB probe in runs of 64 copies, 2 whole passes, the closing check)");
        /* the REAL gpu-burn --load vram result line (lavapipe, the step test's own flags, the ASan build, 2026-11-26), from the
           build BEFORE the triple check: it has no passes, closing_check and probe_reps, so it is no pass any more */
        VJ("{\"tool\":\"srs gpu-burn\",\"version\":\"2.99.0\",\"result\":\"pass\",\"exit\":0,\"reason\":\"\",\"end\":\"completed\",\"backend\":\"vulkan\",\"device\":\"llvmpipe (LLVM 23.1.5, 256 bits)\",\"pci\":null,\"load\":\"vram\",\"seconds\":4.3,\"planned_seconds\":5,\"limit_c\":95,\"iterations\":730,\"errors\":0,\"gflops_avg\":0.0,\"pattern_gbs_avg\":12.6,\"fill_mb\":32,\"fill_parts\":1,\"bandwidth_gbs\":15.30,\"probe_mb\":4,\"probe_runs\":7,\"max\":{\"edge_c\":null,\"junction_c\":null,\"power_w\":null,\"clock_mhz\":null},\"devices\":[{\"device\":\"llvmpipe (LLVM 23.1.5, 256 bits)\",\"state\":\"done\",\"iterations\":730,\"errors\":0,\"gflops_avg\":12.6,\"matrix\":0,\"temperature_limit_active\":true,\"max\":{\"edge_c\":null,\"junction_c\":null,\"power_w\":null,\"clock_mhz\":null},\"bandwidth_gbs\":15.30,\"note\":\"\"}],\"kernel_watch\":\"on\",\"kernel_events\":[],\"kernel_events_other_cards\":0,\"kernel_other\":[]}", 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete") && fabs(o.bw - 15.30) < 1e-9 && o.probe_mb == 4,
              "GPU Burnin's own --load vram result of the build before (lavapipe): its bandwidth is read (15.30 GB/s, 4 MiB), but without passes and the closing check it is no pass (vram-incomplete)");
        /* the same line as this build writes it (the fields added) */
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"end\":\"completed\",\"load\":\"vram\",\"iterations\":731,\"errors\":0,\"fill_mb\":32,\"fill_parts\":1,\"passes\":730,\"closing_check\":true,\"bandwidth_gbs\":15.30,\"probe_mb\":4,\"probe_runs\":7,\"probe_reps\":21}", 0, 0);
        CHECK(o.verdict == BSV_PASS && o.probe_reps == 21, "  ... with passes, the closing check and the probe's copies: a pass");
        VJ(PJ("625.0"), 612.5, 256);
        CHECK(o.verdict == BSV_PASS, "a higher bandwidth than the best before (625 > 612.5, +2.0 %): passes");
        VJ(PJ("600.0"), 625, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-fell") && strstr(o.detail, "no wrong values"),
              "NO ERRORS BUT FALLING BANDWIDTH (600 after 625 GB/s): a FAILURE (bandwidth-fell)");
        VJ(PJ("624.0"), 625, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-flat"), "a plateau (624 after 625 GB/s, within 1 %): a FAILURE too (bandwidth-flat: it stopped rising)");
        VJ(PJ("625.0"), 625, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-flat"), "  ... exactly the same bandwidth: bandwidth-flat");
        /* 3.0 phase 9 triple check, recipe 1: a rise inside the noise is not "faster" */
        VJ(PJ("600.3"), 600, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-flat") && strstr(o.detail, "+0.05 %") && strstr(o.detail, "+0.50 %"),
              "a rise of 0.05 % (600.3 after 600 GB/s): bandwidth-flat, and the detail names the rise and the +0.50 % needed");
        VJ(PJ("603.0"), 600, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-flat"), "  ... exactly +0.5 % (603.0): not MORE than the noise - flat");
        VJ(PJ("603.1"), 600, 256);
        CHECK(o.verdict == BSV_PASS, "  ... +0.52 % (603.1): faster, passes");
        memset(&in, 0, sizeof in); in.json = PJ("609.0"); in.speed_rule = BS_SPEED_BANDWIDTH; in.vram_load = 1; in.best_bw = 600; in.probe_mb = 256; in.probe_reps = 64;
        in.value = 1475; in.best_value = 1375; bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "bandwidth-flat") && fabs(o.need_pct - 2500.0 / 1375) < 1e-9,
              "a 100 MHz step (1375 -> 1475) that gains only 1.5 % (it needs a quarter of the 7.3 % clock rise, 1.82 %): flat");
        in.json = PJ("611.0"); bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS, "  ... 1.83 % passes");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"probe_mb\":256,\"probe_reps\":64" FULL "}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "a pass with no bandwidth: no verdict (no-bandwidth)");
        VJ(PJ("1e309"), 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth") && o.bw < 0, "  ... 1e309 (not finite) is no bandwidth");
        VJ(PJ("200000"), 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "  ... 200000 GB/s (beyond 100 TB/s) is no bandwidth");
        VJ(PJ("-5"), 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "  ... a negative bandwidth is no bandwidth");
        /* 3.0 phase 9 triple check: lenient numbers */
        VJ(PJ("612.5abc"), 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth") && o.bw < 0, "  ... \"612.5abc\" is not 612.5: no bandwidth");
        VJ(PJ("1e-320"), 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "  ... 1e-320 as a first step is no bandwidth (below 10 MB/s)");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":612.5,\"probe_reps\":64" FULL "}", 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth") && strstr(o.detail, "buffer size"), "a first step without its probe size: no verdict (later steps could not be compared)");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":612.5,\"probe_mb\":256" FULL "}", 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "  ... nor without its copies per run");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":612.5,\"probe_mb\":256.5,\"probe_reps\":64" FULL "}", 0, 0);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "no-bandwidth"), "  ... a probe size of 256.5 MiB is not a size");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":700.0,\"probe_mb\":128,\"probe_reps\":64" FULL "}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "probe-changed"), "a probe of another size (128 MiB after 256): no verdict (probe-changed), even when faster");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":700.0,\"probe_mb\":256,\"probe_reps\":32" FULL "}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "probe-changed") && strstr(o.detail, "runs of 32"), "  ... another count of copies per run (32 after 64): probe-changed too");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"fail\",\"exit\":11,\"errors\":3,\"bandwidth_gbs\":700.0,\"probe_mb\":256}", 625, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "vram-errors") && strstr(o.detail, "3 wrong values read back"), "WRONG VALUES READ BACK (3, exit 11): a failure (vram-errors), whatever the bandwidth");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":2,\"bandwidth_gbs\":700.0,\"probe_mb\":256}", 625, 256);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "vram-errors"), "  ... 2 wrong values with exit 0: still a failure");
        /* 3.0 phase 9 triple check, recipe 3: a run that did not read every part back */
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":700.0,\"probe_mb\":256,\"probe_reps\":64,\"fill_parts\":22,\"iterations\":9,\"passes\":0,\"closing_check\":false}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete") && strstr(o.detail, "9 parts checked of 22"), "9 of 22 parts read back: no verdict (vram-incomplete), never a pass");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":700.0,\"probe_mb\":256,\"probe_reps\":64,\"fill_parts\":22,\"iterations\":44,\"passes\":2,\"closing_check\":false}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete") && strstr(o.detail, "no closing check"), "  ... two whole passes without the closing check: no verdict either");
        VJ("{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"bandwidth_gbs\":700.0,\"probe_mb\":256,\"probe_reps\":64,\"fill_parts\":22,\"iterations\":21,\"passes\":1,\"closing_check\":true}", 625, 256);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete"), "  ... fewer parts checked than filled (21 of 22), whatever its passes say: no verdict");
        memset(&in, 0, sizeof in); in.exit_code = 13; in.vram_load = 1;
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"ended-early\",\"exit\":13,\"end\":\"incomplete\",\"reason\":\"the run was too short\",\"errors\":0,\"fill_parts\":22,\"iterations\":9,\"passes\":0}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete"), "  ... gpu-burn's own early end for it (exit 13, end incomplete): no verdict, not a runtime error");
        /* 3.0 RTM final fixes: GPU Burnin's other no-verdict endings (exit 13, end incomplete) - never a runtime error */
        memset(&in, 0, sizeof in); in.exit_code = 13;
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"ended-early\",\"exit\":13,\"end\":\"incomplete\",\"reason\":\"kernel log lines were lost - a GPU fault could have been missed (2 lines)\",\"errors\":0,\"kernel_watch\":\"on\",\"kernel_records_lost\":2}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "kernel-log-gap") && strstr(o.detail, "GPU Burnin's own kernel-log watch"), "F8: GPU Burnin's own watch lost lines (exit 13, end incomplete): no verdict (kernel-log-gap)");
        in.vram_load = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "kernel-log-gap"), "  ... also in a VRAM step (not vram-incomplete)");
        memset(&in, 0, sizeof in); in.exit_code = 13;
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"ended-early\",\"exit\":13,\"end\":\"incomplete\",\"reason\":\"the set-up (opening the GPU, sizing the work) took most of the run: only 0.4 s of the 60 s were sustained load, under half - run it longer\",\"errors\":0}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "load-too-short") && strstr(o.detail, "0.4 s of the 60 s") && strstr(bs_failure_words("load-too-short"), "no verdict"),
              "F15: a compute step whose set-up took more than half of it (exit 13, end incomplete): no verdict (load-too-short), not vram-incomplete");
        memset(&in, 0, sizeof in); in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0,\"fill_parts\":22,\"iterations\":9,\"passes\":0,\"closing_check\":false}"; in.vram_load = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "vram-incomplete"), "  ... also in a final-check load (no bandwidth rule there)");
        memset(&in, 0, sizeof in); in.json = PJ("700.0");
        in.speed_rule = BS_SPEED_BANDWIDTH; in.vram_load = 1; in.best_bw = 625; in.probe_mb = 256; in.probe_reps = 64; in.mem_errors = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "memory-errors") && strstr(o.detail, "during the step"), "the card's memory error counters rose: a failure (memory-errors), even when faster");
        in.mem_errors = 2; bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "memory-errors") && strstr(o.detail, "between the step before and this one"), "  ... a rise between two steps fails the step too, said so");
        in.mem_errors = 0; in.mem_unclear = "the counters went down"; bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "memory-counters-unclear") && strstr(o.detail, "went down"), "counters that cannot be compared: no verdict (memory-counters-unclear)");
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"fail\",\"exit\":11,\"errors\":3}"; in.exit_code = 11; bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "vram-errors"), "  ... they never hide a wrong value read back (vram-errors first)");
        in.json = PJ("700.0"); in.exit_code = 0; in.mem_unclear = NULL;
        in.unconfirmed = "the session has ended";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_NOVERDICT && !strcmp(o.failure, "session-unconfirmed"), "a pass that cannot be confirmed: no verdict");
        in.unconfirmed = NULL; in.json = PJ("500.0"); in.pause = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS, "the bandwidth rule is never applied to a pause");
        memset(&in, 0, sizeof in); in.json = PJ("500.0"); in.vram_load = 1;
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS, "  ... nor to a final-check load (no rule given): a slower final check still passes");
        in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"pass\",\"exit\":0,\"errors\":0" FULL "}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_PASS, "  ... and a final-check load needs no bandwidth");
        /* 3.0 phase 9 triple check, recipe 2: the memory error counters across the whole search */
        {
            bs_ras t;
            const char *w;
            bs_ras_start(&t, 1, 5);
            CHECK(bs_ras_next(&t, 1, 5, &w) == BS_RAS_SAME && !w, "ras across the search: 5 at the start, 5 again: nothing");
            CHECK(bs_ras_next(&t, 1, 7, &w) == BS_RAS_ROSE, "  ... 7: rose (a failure)");
            CHECK(bs_ras_next(&t, 1, 7, &w) == BS_RAS_SAME, "  ... 7 again (the last good sum is kept): nothing");
            CHECK(bs_ras_next(&t, 0, 0, &w) == BS_RAS_UNCLEAR && strstr(w, "now they cannot"), "  ... the file removed or garbage after a good read: unclear (no verdict)");
            bs_ras_start(&t, 1, 9);
            CHECK(bs_ras_next(&t, 1, 4, &w) == BS_RAS_UNCLEAR && strstr(w, "went down"), "  ... counts that go down (9 -> 4): unclear");
            bs_ras_start(&t, 0, 0);
            CHECK(bs_ras_next(&t, 0, 0, &w) == BS_RAS_SAME && bs_ras_next(&t, 0, 0, &w) == BS_RAS_SAME, "no counters (or 'Query currently inaccessible') the whole search: not judged");
            CHECK(bs_ras_next(&t, 1, 43, &w) == BS_RAS_UNCLEAR && strstr(w, "middle of the search"), "  ... then 43 errors readable from one step on: unclear (what came before is not known)");
            CHECK(bs_ras_next(&t, 1, 43, &w) == BS_RAS_SAME && bs_ras_next(&t, 1, 44, &w) == BS_RAS_ROSE, "  ... and from there on judged against 43");
            CHECK(!bs_ras_parse("garbage\n", &sum), "  ... a garbage file is not counts (so it is an unreadable read)");
        }
        memset(&in, 0, sizeof in); in.exit_code = 11; in.json = "{\"tool\":\"srs gpu-burn\",\"result\":\"fail\",\"exit\":11,\"errors\":4}";
        bs_judge(&in, &o);
        CHECK(o.verdict == BSV_FAIL && !strcmp(o.failure, "compute-errors"), "the compute load's wrong results keep their word (compute-errors)");
        /* the suggestion: one step below the best, never the start */
        bs_cfg_default(&c, BS_AX_VRAM);
        bs_check(&c, &b, 0, why, sizeof why);
        CHECK(bs_suggest(&c, &b, 1, 1450, &sug, why, sizeof why) && sug == 1425, "best bandwidth at 1450 MHz: the suggestion is one step below it, 1425 MHz");
        CHECK(bs_suggest(&c, &b, 1, 1500, &sug, why, sizeof why) && sug == 1475, "every value rose up to the driver's highest (1500): 1475 MHz");
        CHECK(!bs_suggest(&c, &b, 1, 1400, &sug, why, sizeof why) && sug == BS_NONE && strstr(why, "not above the start"), "best at 1400: one step below is the start (1375): nothing suggested");
        CHECK(!bs_suggest(&c, &b, 1, 1375, &sug, why, sizeof why), "best at the start itself: nothing suggested");
        CHECK(!bs_suggest(&c, &b, 0, BS_NONE, &sug, why, sizeof why), "no step passed: nothing suggested");
        /* the memory error counters' reader */
        CHECK(bs_ras_parse("ue: 0\nce: 0\n", &sum) && sum == 0, "ras: 'ue: 0 / ce: 0' is read (sum 0)");
        CHECK(bs_ras_parse("ue: 2\nce: 5\nde: 1\n", &sum) && sum == 8, "ras: ue, ce and de (UMC on newer kernels) add up (8)");
        CHECK(!bs_ras_parse("Query currently inaccessible\n", &sum), "ras: 'Query currently inaccessible' is not a count");
        CHECK(!bs_ras_parse("ue: 1\n", &sum) && !bs_ras_parse("ue: x\nce: 1\n", &sum) && !bs_ras_parse("ue: 1\nue: 2\nce: 3\n", &sum) && !bs_ras_parse(NULL, &sum),
              "ras: a missing ce, a word, a line twice, nothing: not read");
        CHECK(!bs_ras_parse("ue: 99999999999999999\nce: 0\n", &sum), "ras: a 17-digit count is not read");
        /* the event line's bandwidth */
        {
            bs_event e;
            CHECK(bs_event_parse("{\"event\":\"step_result\",\"value\":1400,\"verdict\":\"fail\",\"failure\":\"bandwidth-fell\",\"bandwidth_gbs\":600.5}", &e) &&
                  e.value == 1400 && fabs(e.bw - 600.5) < 1e-9 && !strcmp(e.failure, "bandwidth-fell"), "a step_result's bandwidth is read back");
            CHECK(bs_event_parse("{\"event\":\"step_result\",\"value\":1400,\"bandwidth_gbs\":1e400}", &e) && e.bw < 0, "  ... 1e400 is none");
        }
        CHECK(strstr(bs_failure_words("bandwidth-fell"), "no wrong values") && strstr(bs_failure_words("vram-errors"), "video memory") &&
              strstr(bs_failure_words("no-bandwidth"), "no verdict"), "the new failure words");
        for (i = 0; (t = bs_warning_par(BS_AX_VRAM, i, &head)); i++) if (strstr(t, "ONLY the memory clock") && strstr(t, "never raises the power limit")) oc = 1;
        CHECK(i >= 6 && oc, "the warning before the search: its own paragraphs, \"ONLY the memory clock\", never the power limit");
        for (oc = 0, i = 0; (t = bs_warning_par(BS_AX_VRAM, i, &head)); i++)
            if (strstr(t, "Changing the VRAM speed can freeze the whole PC on some cards") && strstr(t, "only goes up") && strstr(t, "Save your work")) oc = 1;
        CHECK(oc, "3.1.0: the VRAM warning says plainly that changing the VRAM speed can freeze the whole PC, that it only goes up, and to save work first");
#undef VJ
#undef PJ
#undef FULL
    }
    {   /* 3.1.0 (the owner stopped a final check twice, thinking it ran forever): its whole progress, the new event fields */
        char b[400];
        bs_event e;
        bs_final_progress(b, sizeof b, "-130 mV", 4, 10, 3, 60, 15, 20, 0);
        CHECK(!strcmp(b, "Final check at -130 mV: load 4 of 10 - 3 passed - about 9 min left."), "final check, load 4 of 10 running at 20 s: 3 passed, about 9 min left (45 + 6 x 80 s)");
        bs_final_progress(b, sizeof b, "-130 mV", 1, 10, 0, 60, 15, 0, 0);
        CHECK(!strcmp(b, "Final check at -130 mV: load 1 of 10 - about 13 min left."), "  ... load 1 of 10 just begun: no \"passed\", about 13 min (65 + 9 x 80 = 785 s, the nearest minute)");
        bs_final_progress(b, sizeof b, "-130 mV", 3, 10, 3, 60, 15, -1, 1);
        CHECK(!strcmp(b, "Final check at -130 mV: load 3 of 10 passed (3 passed so far) - pause 15 s, load 4 of 10 next - about 9 min left."),
              "  ... the pause after load 3: what passed, the pause, the next load, about 9 min (15 + 7 x 65 + 6 x 15 = 560 s, the nearest minute)");
        bs_final_progress(b, sizeof b, "-130 mV", 10, 10, 10, 60, 15, -1, 1);
        CHECK(!strcmp(b, "Final check at -130 mV: all 10 loads passed."), "  ... after the last load: all passed, never \"next\"");
        bs_final_progress(b, sizeof b, "-130 mV", 10, 10, 9, 60, 15, 50, 0);
        CHECK(!strcmp(b, "Final check at -130 mV: load 10 of 10 - 9 passed - less than a minute left."), "  ... the last load near its end: less than a minute");
        bs_final_progress(b, sizeof b, "-130 mV", 4, 10, 3, 0, 0, 20, 0);
        CHECK(!strcmp(b, "Final check at -130 mV: load 4 of 10 - 3 passed."), "  ... an older runner's log (no load length): no time left is said");
        CHECK(bs_event_parse("{\"event\":\"search_start\",\"run\":\"u1\",\"now\":-110,\"final_s\":600,\"final_load_s\":60,\"final_pause_s\":15}", &e) &&
              e.start_value == -110 && e.final_load_s == 60 && e.final_pause_s == 15, "search_start: the card's value at the start (\"now\") and the final check's load / pause are read");
        CHECK(bs_event_parse("{\"event\":\"search_start\",\"run\":\"u1\",\"final_s\":600}", &e) && e.start_value == BS_NONE && e.final_load_s == 0 && e.final_pause_s == 0,
              "  ... an older runner's search_start: none of them (not 0 mV)");
        CHECK(bs_event_parse("{\"event\":\"step_start\",\"run\":\"u1\",\"now\":-110,\"value\":-120}", &e) && e.start_value == BS_NONE,
              "  ... \"now\" is read only from search_start");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"run\":\"u1\",\"ending\":\"no-verdict\",\"failure\":\"stopped\",\"partial_suggestion\":-130,\"final_passed\":5,\"final_total\":10}", &e) &&
              e.final_passed == 5 && e.final_total == 10 && e.have_partial && e.partial == -130, "search_end: the final check's passed / planned loads are read");
        /* 3.1.0 (review of 0031b1d): Stop during the final check after the steps ended on a failing value - ending and
           failure stay the step's ("failure", "compute-errors"); why the final check ended is its own field */
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"run\":\"u1\",\"ending\":\"failure\",\"failure\":\"compute-errors\",\"final_check_end\":\"stopped\",\"partial_suggestion\":-20,\"final_passed\":3,\"final_total\":10}", &e) &&
              !strcmp(e.final_end, "stopped") && !strcmp(e.ending, "failure") && !strcmp(e.failure, "compute-errors"),
              "search_end: final_check_end (why the final check ended) is read, apart from ending / failure");
        CHECK(bs_event_parse("{\"event\":\"search_end\",\"run\":\"u1\",\"ending\":\"no-verdict\",\"failure\":\"stopped\",\"final_passed\":5,\"final_total\":10}", &e) &&
              e.final_end[0] == 0, "  ... an older runner's search_end: none (the window then reads failure)");
    }
    puts("== 4.2.1: the pulsed load (burner_pulse.h) and its plan line");
    {
        char t[400];
        int on = 0, off = 0;
        bs_record r;
        bs_event e;
        CHECK(bpl_idle_left(0, 2, 2) == 0 && bpl_idle_left(1.99, 2, 2) == 0, "2:2 - the first 2 s are full load");
        CHECK(fabs(bpl_idle_left(2.0, 2, 2) - 2.0) < 1e-9 && fabs(bpl_idle_left(3.5, 2, 2) - 0.5) < 1e-9, "  ... then 2 s idle (at 3.5 s: 0.5 s left)");
        CHECK(bpl_idle_left(4.0, 2, 2) == 0 && bpl_idle_left(57.9, 2, 2) == 0 && bpl_idle_left(58.5, 2, 2) > 0, "  ... and again and again (load at 4 s and 57.9 s, idle at 58.5 s)");
        CHECK(bpl_idle_left(10, 0, 0) == 0 && bpl_idle_left(10, 2, 0) == 0 && bpl_idle_left(-1, 2, 2) == 0, "no pulse (0) or a time before the start: always load");
        CHECK(fabs(bpl_idle_left(4.5, 3, 5) - 3.5) < 1e-9, "3:5 - at 4.5 s 3.5 s of the idle part are left");
        CHECK(bpl_changes(60, 2, 2) == 14 && bpl_changes(4, 2, 2) == 0 && bpl_changes(5, 2, 2) == 1 && bpl_changes(60, 0, 2) == 0,
              "the changes from idle to load in a step: 14 more in 60 s at 2:2, none in one whole pulse");
        CHECK(bpl_parse("2:2", &on, &off) && on == 2 && off == 2 && bpl_parse("30:1", &on, &off) && on == 30 && off == 1, "--pulse 2:2 and 30:1 are read");
        on = off = 7;
        CHECK(!bpl_parse("0:2", &on, &off) && !bpl_parse("2:31", &on, &off) && !bpl_parse("2", &on, &off) && !bpl_parse("2:2x", &on, &off) &&
              !bpl_parse(":2", &on, &off) && !bpl_parse("-1:2", &on, &off) && !bpl_parse(NULL, &on, &off) && !bpl_parse("99999:2", &on, &off) && on == 7 && off == 7,
              "  ... 0, 31, one number, trailing text, a missing or negative part: refused, nothing set");
        bs_cfg_default(&c, BS_AX_VOLTAGE);
        b = B(-110, BS_NONE);
        CHECK(c.pulse_on_s == 0 && c.pulse_off_s == 0, "the default: a steady load");
        bs_load_text(&c, t, sizeof t);
        CHECK(!strcmp(t, "load: steady - full load for the whole step"), "  ... the plan says so");
        c.pulse_on_s = 2; c.pulse_off_s = 2;
        CHECK(!bs_check(&c, &b, 0, why, sizeof why), "the undervolt search takes a 2:2 pulse");
        bs_load_text(&c, t, sizeof t);
        CHECK(!strcmp(t, "load: pulsed - 2 s of full load, then 2 s idle, again and again: about 15 sudden changes from idle to full load in each "
                         "60 s step (the step's time includes the idle parts); each load of the final check is pulsed the same way"), "  ... and the plan line names it");
        c.final_s = 0;
        bs_load_text(&c, t, sizeof t);
        CHECK(strstr(t, "15 sudden changes") && !strstr(t, "final check"), "  ... without a final check it says nothing about one");
        c.final_s = BS_DEF_FINAL_S;
        c.seconds = 3;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "at least one whole pulse (4 s)"), "a step shorter than one whole pulse: refused");
        c.seconds = 60; c.pulse_off_s = 31;
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "1 to 30 seconds"), "an idle part of 31 s: refused");
        bs_cfg_default(&c, BS_AX_CLOCK);
        c.pulse_on_s = c.pulse_off_s = 2;
        b = BC(1000, 1000, BS_NONE, 0);
        CHECK(bs_check(&c, &b, 0, why, sizeof why) && strstr(why, "belongs to the undervolt search"), "the overclock search: refused (the pulse is the undervolt's)");
        CHECK(bs_event_parse("{\"event\":\"search_start\",\"run\":\"u1\",\"pulse_on_s\":2,\"pulse_off_s\":2}", &e) && e.pulse_on_s == 2 && e.pulse_off_s == 2,
              "search_start: the pulse is read");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"r1\",\"plan\":{\"start\":0,\"pulse_on_s\":2,\"pulse_off_s\":3}}", &r) &&
              r.pulse_on_s == 2 && r.pulse_off_s == 3, "a run record's pulse is read");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"r1\",\"plan\":{\"start\":0}}", &r) && r.pulse_on_s == 0 && r.pulse_off_s == 0,
              "  ... a record from before 4.2.1: steady");
        CHECK(bs_record_parse("{\"format\":\"srs-burner-run\",\"run\":\"r1\",\"plan\":{\"start\":0,\"pulse_on_s\":2,\"pulse_off_s\":99}}", &r) &&
              r.pulse_on_s == 0 && r.pulse_off_s == 0, "  ... a pulse outside 1..30: read as steady");
    }

    puts("== 4.2.1: did the undervolt take effect (the core voltage at the same clock, against the first step at 0 mV)");
    {
        static bs_vf base, step;
        char t[700];
        double dd;
        int k;
        memset(&base, 0, sizeof base); memset(&step, 0, sizeof step);
        for (k = 0; k < 20; k++) { bs_vf_add(&base, 2900 + (k % 2) * 30, 1000); bs_vf_add(&step, 2900 + (k % 2) * 30, 940); }
        CHECK(bs_vf_compare(&base, &step, -60, &dd, t, sizeof t) == BS_VF_LOWER && fabs(dd + 60) < 0.01 && strstr(t, "took effect") && strstr(t, "60 mV less"),
              "-60 mV that shows as 60 mV less at the same clock: took effect");
        memset(&step, 0, sizeof step);
        for (k = 0; k < 20; k++) bs_vf_add(&step, 2900 + (k % 2) * 30, 998);
        CHECK(bs_vf_compare(&base, &step, -60, &dd, t, sizeof t) == BS_VF_NOT_LOWER && strstr(t, "may NOT be active") && strstr(t, "7.3.9"),
              "-60 mV in the file, but the same voltage at the same clock: may not be active (the kernel named)");
        memset(&step, 0, sizeof step);
        for (k = 0; k < 20; k++) bs_vf_add(&step, 2900 + (k % 2) * 30, 980);
        CHECK(bs_vf_compare(&base, &step, -60, &dd, t, sizeof t) == BS_VF_UNCLEAR, "20 mV less for -60 mV: unclear");
        CHECK(bs_vf_compare(&base, &step, -10, &dd, t, sizeof t) == BS_VF_CANNOT && strstr(t, "smaller than the voltage reading varies"), "an offset of -10 mV: too small to tell");
        memset(&step, 0, sizeof step);
        for (k = 0; k < 20; k++) bs_vf_add(&step, 3100, 900);   /* (a power-limited card: a higher clock with the undervolt) */
        CHECK(bs_vf_compare(&base, &step, -60, &dd, t, sizeof t) == BS_VF_CANNOT && strstr(t, "not the same"), "no samples at the same clock: never compared across clocks");
        CHECK(bs_vf_compare(NULL, &step, -60, &dd, t, sizeof t) == BS_VF_CANNOT && strstr(t, "did not begin at 0 mV"), "no step at 0 mV: said why it cannot be told");
        memset(&base, 0, sizeof base);
        CHECK(bs_vf_compare(&base, &step, -60, &dd, t, sizeof t) == BS_VF_CANNOT && strstr(t, "no core voltage"), "a card without the voltage reading: said");
        memset(&step, 0, sizeof step);
        bs_vf_add(&step, 300, 900); bs_vf_add(&step, 2900, 50); bs_vf_add(&step, NAN, 900); bs_vf_add(&step, 99999, 900);
        CHECK(step.total == 0, "an idle clock, a nonsense voltage or clock: not counted");
        CHECK(!strcmp(bs_vf_word(BS_VF_LOWER), "lower") && !strcmp(bs_vf_word(BS_VF_NOT_LOWER), "not-lower") && !strcmp(bs_vf_word(BS_VF_CANNOT), "cannot-compare"),
              "the record's words");
    }
    printf(fails ? "burner_search_unit: %d FAILED\n" : "burner_search_unit: all ok\n", fails);
    return fails != 0;
}
