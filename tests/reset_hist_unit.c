/* tests/reset_hist_unit.c - 4.2.1: Reset history (reset_hist.c), its pure parts on made-up journal text: the boot list (JSON and
 * the plain table, old and new), the shutdown lines (logind, systemd's targets, journald's stop with and without a start after
 * it, a soft reboot), each start-up's kernel lines (the AMD reset reason, machine checks), pstore records, how each start-up
 * ended (clean, abrupt, a shutdown that ran on, not known, running), and the page: the reset reason on the row of the start-up
 * BEFORE the one that logged it. Every boot ID and line here is made up; nothing is read from this PC.
 * Build and run: make test-reports (or the target this file's own build line names in the Makefile)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../reset_hist.h"
#include "../sec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* the page goes through sec_core.c's text output; its section registry is not part of this test */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* made-up boot IDs (32 hex digits) */
#define B1 "11111111111111111111111111111111"
#define B2 "22222222222222222222222222222222"
#define B3 "33333333333333333333333333333333"
#define B4 "44444444444444444444444444444444"
#define B5 "55555555555555555555555555555555"
#define B6 "66666666666666666666666666666666"
#define B7 "77777777777777777777777777777777"

/* 2026-01-10 00:00:00 UTC = 1768003200 s; each start-up an hour long, the next one a minute later */
#define T0 1768003200LL
#define US(s) ((long long)(s) * 1000000LL)
#define START(i) (T0 + (long long)(i) * 3720)
#define END(i) (START(i) + 3600)

static char *json_boots(int n)
{
    static const char *ids[] = { B1, B2, B3, B4, B5, B6, B7 };
    char *b = malloc(8192);
    size_t u = 0;
    int i;
    u += (size_t)snprintf(b + u, 8192 - u, "[");
    for (i = 0; i < n; i++)
        u += (size_t)snprintf(b + u, 8192 - u, "%s{\"index\":%d,\"boot_id\":\"%s\",\"first_entry\":%lld,\"last_entry\":%lld}",
                              i ? "," : "", i - (n - 1), ids[i], US(START(i)) + 123456, US(END(i)) + 654321);
    snprintf(b + u, 8192 - u, "]\n");
    return b;
}

static void marker(rh_report *r, const char *id, const char *mid, const char *unit, const char *msg, long long t_s)
{
    char j[600];
    snprintf(j, sizeof j, "{\"_BOOT_ID\":\"%s\",\"__REALTIME_TIMESTAMP\":\"%lld\",\"MESSAGE_ID\":\"%s\"%s%s%s,\"MESSAGE\":\"%s\"}",
             id, US(t_s), mid, unit ? ",\"UNIT\":\"" : "", unit ? unit : "", unit ? "\"" : "", msg);
    rh_marker(r, j);
}

static rh_boot *by_id(rh_report *r, const char *id)
{
    int i;
    for (i = 0; i < r->nboot; i++) if (!strcmp(r->boot[i].id, id)) return &r->boot[i];
    return NULL;
}

/* the page as text */
static char *page(const rh_report *r)
{
    char *buf = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&buf, &n);
    srs_out o;
    memset(&o, 0, sizeof o);
    so_text_init(&o, f);
    rh_render(&o, r);
    fclose(f);
    return buf;
}

#define LOGIND "98268866d1d54a499c4e98921d93bc40"
#define UNITSTART "39f53479d3a045ac8e11786248231fbf"
#define JSTOP "d93fb3c9c24d451a97cea615ce59c00b"
#define JSTART "f77379a8490b408bbe5f6940505a777b"

static const char *KERNEL_PLAIN = "Linux version 6.99.0 (made-up)\nCommand line: quiet\nACPI: made-up line\n";

/* ---- 4.3 (Task 11): a finished shutdown or one that hung ---- */
#define UNITSTOP "9d1aaa27d60140bd96365438aad20286"     /* systemd: a unit stopped ("Unmounted /home.", "Failed unmounting /home.") */
#define UNITRESULT "d9b373ed55a64feb8242e02dbe79a49c"   /* systemd: "X: Failed with result 'timeout'." */

/* a marker line with JOB_TYPE / UNIT_RESULT (NULL = left out) */
static void marker2(rh_report *r, const char *id, const char *mid, const char *unit, const char *job_type, const char *unit_result,
                    const char *msg, long long t_s)
{
    char j[900];
    size_t u = 0;
    u += (size_t)snprintf(j + u, sizeof j - u, "{\"_BOOT_ID\":\"%s\",\"__REALTIME_TIMESTAMP\":\"%lld\",\"MESSAGE_ID\":\"%s\"", id, US(t_s), mid);
    if (unit) u += (size_t)snprintf(j + u, sizeof j - u, ",\"UNIT\":\"%s\"", unit);
    if (job_type) u += (size_t)snprintf(j + u, sizeof j - u, ",\"JOB_TYPE\":\"%s\",\"JOB_RESULT\":\"done\"", job_type);
    if (unit_result) u += (size_t)snprintf(j + u, sizeof j - u, ",\"UNIT_RESULT\":\"%s\"", unit_result);
    snprintf(j + u, sizeof j - u, ",\"MESSAGE\":\"%s\"}", msg);
    rh_marker(r, j);
}

/* three start-ups (B1, B2 ended; B3 running), every one with kernel lines; the shutdown lines are read. B2 is the one judged:
   it runs START(1) .. END(1) (+0.65 s) */
static void three(rh_report *r, int habit)
{
    char *j = json_boots(3);
    memset(r, 0, sizeof *r);
    rh_parse_boots(r, j, 20);
    free(j);
    r->ok = 1; r->wanted = 20; r->markers_read = 1;
    r->habit_completion = habit;
    rh_kernel_text(&r->boot[0], KERNEL_PLAIN); rh_kernel_text(&r->boot[1], KERNEL_PLAIN); rh_kernel_text(&r->boot[2], KERNEL_PLAIN);
}

/* B2's row on the page (from its start time to the line's end) */
static int row_has(const char *p, const char *s)
{
    const char *row = p ? strstr(p, "2026-01-10 01:02") : NULL, *nl;
    if (!row) return 0;
    nl = strchr(row, '\n');
    row = strstr(row, s);
    return row && (!nl || row < nl);
}

static void t_rh_timeout_then_unmount_is_clean(rh_report *r)
{
    /* the author's 12-19 shape: power off, a stop job that timed out (scx_loader), then "Failed unmounting /home." (a stop job) */
    rh_boot *b;
    char *p;
    three(r, 0);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 60);
    marker2(r, B2, UNITRESULT, "scx_loader.service", NULL, "timeout", "scx_loader.service: Failed with result 'timeout'.", END(1) - 30);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Failed unmounting /home.", END(1) - 1);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 1, "t_rh_timeout_then_unmount_is_clean: power off, certain (got %d, certain %d)", b->end, b->certain);
    CHECK(b->done_us == US(END(1) - 1), "  ... done_us is the unmount line (got %lld)", b->done_us);
    p = page(r);
    CHECK(row_has(p, "Clean power off") && !row_has(p, "no 'finished' line"), "  ... the row: Clean power off, no doubt in it");
    free(p);
}

static void t_rh_clean_notice_level(rh_report *r)
{
    rh_boot *b;
    char *p;
    three(r, 0);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 0 && b->done_us == 0, "t_rh_clean_notice_level: power off, less certain (got %d, certain %d)", b->end, b->certain);
    p = page(r);
    CHECK(row_has(p, "Clean power off (no 'finished' line logged)"), "  ... the row says no 'finished' line was logged");
    CHECK(p && strstr(p, "How they ended  1 clean, 1 ended abruptly\n"), "  ... it still counts as clean");
    free(p);
}

static void t_rh_unfinished(rh_report *r)
{
    rh_boot *b;
    char *p;
    three(r, 1);   /* (ruling T11-f: a timeout means "did not finish" only on a PC whose shutdowns log completion lines) */
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 85);
    marker2(r, B2, UNITRESULT, "bootvine.service", NULL, "timeout", "bootvine.service: Failed with result 'timeout'.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && !strcmp(b->hang_unit, "bootvine.service") && b->hang_us == US(END(1) - 5),
          "t_rh_unfinished: did not finish, waiting for bootvine.service (got %d '%s')", b->end, b->hang_unit);
    CHECK(!strcmp(rh_end_words(RH_UNFINISHED), "Shutdown started but did not finish"), "  ... rh_end_words (got '%s')", rh_end_words(RH_UNFINISHED));
    p = page(r);
    CHECK(row_has(p, "Shutdown started but did not finish (waiting for bootvine.service)"), "  ... the row names the unit");
    CHECK(p && strstr(p, "How they ended  0 clean, 1 ended abruptly, 1 where a shutdown did not finish"), "  ... and the summary counts it");
    CHECK(p && strstr(p, "Shutdown started but did not finish: "), "  ... and the footer explains it");
    free(p);
    /* the same on a PC that never logs completion lines (notice level: the timeout is logged, a good unmount after it is not) */
    three(r, 0);
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 85);
    marker2(r, B2, UNITRESULT, "bootvine.service", NULL, "timeout", "bootvine.service: Failed with result 'timeout'.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_RESTART && b->certain == 0 && !strcmp(b->hang_unit, "bootvine.service") && b->hang_us == US(END(1) - 5),
          "t_rh_unfinished, habit 0: clean restart, less certain, the timeout kept (got %d, certain %d, '%s')", b->end, b->certain, b->hang_unit);
    p = page(r);
    CHECK(row_has(p, "Clean restart (no 'finished' line logged; a stop job timed out: bootvine.service)"), "  ... the row shows the timeout");
    CHECK(p && strstr(p, "How they ended  1 clean, 1 ended abruptly\n"), "  ... and counts it as clean");
    free(p);
}

static void t_rh_frozen_pid1_habit(rh_report *r)
{
    rh_boot *b;
    char *p;
    three(r, 1);   /* this PC's earlier shutdowns logged completion lines */
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 85);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->hang_unit[0] == 0, "t_rh_frozen_pid1_habit: habit 1 -> did not finish, no unit (got %d '%s')", b->end, b->hang_unit);
    CHECK(r->habit_completion == 1, "  ... rh_classify leaves habit_completion as it was");
    p = page(r);
    CHECK(row_has(p, "Shutdown started but did not finish") && !row_has(p, "waiting for"), "  ... the row names no unit");
    free(p);
    three(r, 0);
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 85);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_RESTART && b->certain == 0, "t_rh_frozen_pid1_habit: habit 0 -> clean restart, less certain (got %d, certain %d)", b->end, b->certain);
    CHECK(r->habit_completion == 0, "  ... habit_completion stays 0");
}

static void t_rh_timeout_before_shutdown_ignored(rh_report *r)
{
    rh_boot *b;
    three(r, 0);
    marker2(r, B2, UNITRESULT, "foo.service", NULL, "timeout", "foo.service: Failed with result 'timeout'.", START(1) + 600);
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 20);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_RESTART && b->certain == 0 && b->hang_us == 0 && b->hang_unit[0] == 0,
          "t_rh_timeout_before_shutdown_ignored: a timeout before the request does not count (got %d '%s')", b->end, b->hang_unit);
    three(r, 1);   /* (with the habit it is unfinished, but still names no unit: the early timeout is not what it waited for) */
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 20);
    marker2(r, B2, UNITRESULT, "foo.service", NULL, "timeout", "foo.service: Failed with result 'timeout'.", START(1) + 600);   /* (lines in any order) */
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->hang_unit[0] == 0, "  ... habit 1: unfinished, no unit named (got %d '%s')", b->end, b->hang_unit);
    three(r, 0);   /* a timeout that is not a timeout: another UNIT_RESULT, or none */
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 20);
    marker2(r, B2, UNITRESULT, "bar.service", NULL, "exit-code", "bar.service: Failed with result 'exit-code'.", END(1) - 10);
    marker2(r, B2, UNITRESULT, "baz.service", NULL, NULL, "baz.service: Failed.", END(1) - 9);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_RESTART && b->hang_unit[0] == 0, "  ... UNIT_RESULT other than timeout is no hang line (got %d '%s')", b->end, b->hang_unit);
}

static void t_rh_journal_stopped_still_clean(rh_report *r)
{
    rh_boot *b;
    /* journald's last stop alone (no shutdown line): clean shutdown, and a completion */
    three(r, 1);
    marker(r, B2, JSTART, NULL, "Journal started", START(1) + 4);
    marker(r, B2, JSTOP, NULL, "Journal stopped", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_CLEAN && b->certain == 1 && b->done_us == US(END(1) - 5), "t_rh_journal_stopped_still_clean: stop alone -> clean shutdown, certain (got %d %d)", b->end, b->certain);
    /* a power off, a timeout, then the journal stopped: the shutdown finished */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 60);
    marker2(r, B2, UNITRESULT, "slow.service", NULL, "timeout", "slow.service: Failed with result 'timeout'.", END(1) - 30);
    marker(r, B2, JSTOP, NULL, "Journal stopped", END(1) - 2);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 1, "  ... power off, timeout, Journal stopped -> clean power off, certain (got %d %d)", b->end, b->certain);
    /* the initrd's stop (a start after it) is no completion: with the habit, a request alone did not finish */
    three(r, 1);
    marker(r, B2, JSTOP, NULL, "Journal stopped", START(1) + 2);
    marker(r, B2, JSTART, NULL, "Journal started", START(1) + 3);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->done_us == 0, "  ... the initrd's stop is not a completion (got %d, done %lld)", b->end, b->done_us);
}

static void t_rh_unmount_then_timeout_unfinished(rh_report *r)
{
    /* controller ruling 4: a hang line later than the last completion line -> did not finish */
    rh_boot *b;
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 60);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 50);
    marker2(r, B2, UNITRESULT, "late.service", NULL, "timeout", "late.service: Failed with result 'timeout'.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && !strcmp(b->hang_unit, "late.service"), "t_rh_unmount_then_timeout_unfinished: unmount, then a later timeout -> did not finish (got %d '%s')", b->end, b->hang_unit);
    three(r, 0);   /* habit 0 (ruling T11-f): clean, less certain, the timeout kept */
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 60);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 50);
    marker2(r, B2, UNITRESULT, "late.service", NULL, "timeout", "late.service: Failed with result 'timeout'.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 0 && !strcmp(b->hang_unit, "late.service"), "  ... habit 0: clean power off, less certain, unit kept (got %d %d '%s')", b->end, b->certain, b->hang_unit);
    three(r, 0);   /* the same second: the completion is at (not before) the timeout -> clean */
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 60);
    marker2(r, B2, UNITRESULT, "late.service", NULL, "timeout", "late.service: Failed with result 'timeout'.", END(1) - 5);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 1, "  ... a completion at the same time as the timeout: clean (got %d %d)", b->end, b->certain);
}

static void t_rh_user_manager_timeout_ignored(rh_report *r)
{
    /* ruling T11-e (the author's 10:09 Plasma restart): after the unmount lines the USER manager logged a scope's timeout
       (d9b373ed, UNIT_RESULT=timeout, USER_UNIT= and no UNIT). Not the system's shutdown waiting: clean restart, certain */
    rh_boot *b;
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 40);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Failed unmounting /home.", END(1) - 20);
    {
        char j[400];
        snprintf(j, sizeof j, "{\"_BOOT_ID\":\"%s\",\"__REALTIME_TIMESTAMP\":\"%lld\",\"MESSAGE_ID\":\"%s\",\"_PID\":\"1234\","
                 "\"USER_UNIT\":\"libpod-0123456789abcdef.scope\",\"UNIT_RESULT\":\"timeout\","
                 "\"MESSAGE\":\"libpod-0123456789abcdef.scope: Failed with result 'timeout'.\"}", B2, US(END(1) - 5), UNITRESULT);
        rh_marker(r, j);
    }
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_RESTART && b->certain == 1 && b->hang_us == 0 && b->hang_unit[0] == 0,
          "t_rh_user_manager_timeout_ignored: a user manager's timeout (no UNIT) after the unmount -> clean restart, certain (got %d %d '%s')",
          b->end, b->certain, b->hang_unit);
    /* and with no completion at all, habit 1: unfinished (the habit), but no unit from the user manager's line */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is rebooting.", END(1) - 40);
    marker2(r, B2, UNITRESULT, NULL, NULL, "timeout", "x.scope: Failed with result 'timeout'.", END(1) - 10);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->hang_us == 0 && b->hang_unit[0] == 0, "  ... no completion, habit 1: unfinished, no unit, no hang line kept (got %d '%s')", b->end, b->hang_unit);
}

static void t_rh_completion_lines(rh_report *r)
{
    rh_boot *b;
    char longunit[200];
    /* a USB stick unmounted during the session is no completion: only lines at or after the request count */
    three(r, 1);
    marker2(r, B2, UNITSTOP, "run-media-made\\x2dup-STICK.mount", "stop", NULL, "Unmounted /run/media/made-up/STICK.", START(1) + 600);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->done_us == 0, "completion: an unmount before the request does not count (got %d, done %lld)", b->end, b->done_us);
    /* not a completion: a stop job of a service, a mount's restart job, a mount line with no JOB_TYPE */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    marker2(r, B2, UNITSTOP, "sshd.service", "stop", NULL, "Stopped OpenSSH Daemon.", END(1) - 10);
    marker2(r, B2, UNITSTOP, "data.mount", "restart", NULL, "Unmounted /data.", END(1) - 9);
    marker2(r, B2, UNITSTOP, "data2.mount", NULL, NULL, "Unmounted /data2.", END(1) - 8);
    marker2(r, B2, UNITSTOP, "x.mountpoint.service", "stop", NULL, "Stopped x.", END(1) - 7);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && b->done_us == 0, "completion: a service stop, a restart job, no JOB_TYPE, a '.mount' inside a name: none count (got %d)", b->end);
    /* completions: a swapoff, "Reached target" umount.target, and a long escaped mount name */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    marker2(r, B2, UNITSTOP, "dev-disk-by\\x2duuid-0000.swap", "stop", NULL, "Deactivated swap /dev/disk/by-uuid/0000.", END(1) - 10);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_POWEROFF && by_id(r, B2)->certain == 1, "completion: a swapoff stop job");
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    marker2(r, B2, UNITSTART, "umount.target", NULL, NULL, "Reached target Unmount All Filesystems.", END(1) - 10);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_POWEROFF && by_id(r, B2)->certain == 1, "completion: Reached target umount.target (not a shutdown line of its own; the kind stays power off)");
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    memset(longunit, 'a', 150); snprintf(longunit + 150, sizeof longunit - 150, ".mount");
    marker2(r, B2, UNITSTOP, longunit, "stop", NULL, "Unmounted /aaa.", END(1) - 10);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_POWEROFF && by_id(r, B2)->certain == 1, "completion: a 156-character mount unit name still ends in .mount");
    /* 4.3 final review (the unit buffers): a hang unit name is kept whole (a unit name is 255 characters at most), so the UUID
       in an escaped one is never left as a fragment the redaction cannot know; a longer text is no unit name and is not shown */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    memset(longunit, 'b', 150); snprintf(longunit + 150, sizeof longunit - 150, ".service");
    marker2(r, B2, UNITRESULT, longunit, NULL, "timeout", "Failed with result 'timeout'.", END(1) - 10);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && !strcmp(b->hang_unit, longunit), "a 158-character hang unit: kept whole (got %zu characters)", strlen(b->hang_unit));
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
    marker2(r, B2, UNITRESULT, "systemd-hibernate-resume@dev-disk-by\\\\x2duuid-1a2b3c4d\\\\x2d5e6f\\\\x2d4a1b\\\\x2d8c9d\\\\x2d0123456789ab.service", NULL, "timeout",
            "Failed with result 'timeout'.", END(1) - 10);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_UNFINISHED && !strcmp(b->hang_unit, "systemd-hibernate-resume@dev-disk-by\\x2duuid-1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service"),
          "an escaped unit name with a UUID (100 characters): whole (got '%s')", b->hang_unit);
    {
        char *pg = page(r);
        CHECK(row_has(pg, "(waiting for systemd-hibernate-resume@dev-disk-by\\x2duuid-1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service)"),
              "  ... and whole in its row on the page");
        free(pg);
        three(r, 0);
        marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
        marker2(r, B2, UNITRESULT, "systemd-hibernate-resume@dev-disk-by\\\\x2duuid-1a2b3c4d\\\\x2d5e6f\\\\x2d4a1b\\\\x2d8c9d\\\\x2d0123456789ab.service", NULL, "timeout",
                "Failed with result 'timeout'.", END(1) - 10);
        rh_classify(r);
        pg = page(r);
        CHECK(row_has(pg, "a stop job timed out: systemd-hibernate-resume@dev-disk-by\\x2duuid-1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service)"),
              "  ... habit 0: whole in the 'a stop job timed out' form too");
        free(pg);
    }
    {
        char huge[400];
        three(r, 1);
        marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 20);
        memset(huge, 'c', 300); snprintf(huge + 300, sizeof huge - 300, ".service");
        marker2(r, B2, UNITRESULT, huge, NULL, "timeout", "Failed with result 'timeout'.", END(1) - 10);
        rh_classify(r);
        b = by_id(r, B2);
        CHECK(b->end == RH_UNFINISHED && b->hang_us == US(END(1) - 10) && !strstr(b->hang_unit, "ccc") && b->hang_unit[0] == '(',
              "a 308-character 'unit' (no unit name is that long): the timeout counts, no part of the text is kept (got '%s')", b->hang_unit);
    }
    /* "Reached target reboot.target" is the shutdown line and the completion at once */
    three(r, 1);
    marker2(r, B2, UNITSTART, "reboot.target", NULL, NULL, "Reached target System Reboot.", END(1) - 2);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_RESTART && by_id(r, B2)->certain == 1, "Reached target reboot.target: clean restart, certain");
    /* a shutdown that ran on stays "began" (unchanged), even with a timeout after it */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 1200);
    marker2(r, B2, UNITRESULT, "slow.service", NULL, "timeout", "slow.service: Failed with result 'timeout'.", END(1) - 1100);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_BEGAN, "a request 20 minutes before the log ends: still 'began' (got %d)", by_id(r, B2)->end);
    /* 4.3 final review (B13): ... but a long shutdown that then finished (several stop jobs at 90 s each, then the unmounts) is a
       finished shutdown, as Boot Check says for the same start-up */
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 1200);
    marker2(r, B2, UNITRESULT, "slow.service", NULL, "timeout", "slow.service: Failed with result 'timeout'.", END(1) - 1100);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 2);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_POWEROFF && b->certain == 1, "B13: a 20-minute shutdown that finished (an unmount after the last timeout): clean power off, certain (got %d, %d)", b->end, b->certain);
    three(r, 1);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 1200);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 1150);
    marker2(r, B2, UNITRESULT, "slow.service", NULL, "timeout", "slow.service: Failed with result 'timeout'.", END(1) - 1100);
    rh_classify(r);
    CHECK(by_id(r, B2)->end == RH_BEGAN, "B13: ... the completion before the last timeout does not finish it: still 'began' (got %d)", by_id(r, B2)->end);
    /* no shutdown line at all, a timeout and an unmount: still abrupt (only a shutdown line starts a shutdown) */
    three(r, 1);
    marker2(r, B2, UNITRESULT, "x.service", NULL, "timeout", "x.service: Failed with result 'timeout'.", END(1) - 10);
    marker2(r, B2, UNITSTOP, "home.mount", "stop", NULL, "Unmounted /home.", END(1) - 5);
    rh_classify(r);
    b = by_id(r, B2);
    CHECK(b->end == RH_ABRUPT && b->hang_us == 0 && b->hang_unit[0] == 0 && b->done_us == 0, "no shutdown line: abrupt, no hang or completion kept (got %d)", b->end);
}

static void t_rh_journal_lines(void)
{
    char dir[300], path[400], out[64];
    const char *td = getenv("TMPDIR");
    const char *argv[] = { "journalctl", "-b", "-1", "-o", "cat", NULL };
    FILE *f;
    int k;
    snprintf(dir, sizeof dir, "%s/rhjl.XXXXXX", td && td[0] == '/' ? td : "/tmp");
    if (!mkdtemp(dir)) { CHECK(0, "t_rh_journal_lines: mkdtemp"); return; }
    snprintf(path, sizeof path, "%s/journalctl", dir);
    if (!(f = fopen(path, "w"))) { CHECK(0, "t_rh_journal_lines: the stand-in could not be written"); rmdir(dir); return; }
    fprintf(f, "#!/bin/sh\nprintf 'one %%s\\n' \"$*\"\nprintf 'two\\nthree\\n'\nprintf 'a line that will not fit in the rest of the buffer at all\\n'\n");
    fclose(f);
    chmod(path, 0700);
    setenv("SRS_TESTING", "1", 1);
    unsetenv("SRS_TEST_RESETS_JOURNALCTL");
    CHECK(rh_journal_lines(argv, out, sizeof out) == -1, "rh_journal_lines: test mode without the stand-in: -1 (the real journal is never read)");
    setenv("SRS_TEST_RESETS_JOURNALCTL", path, 1);
    k = rh_journal_lines(argv, out, sizeof out);
    CHECK(k == 3 && !strcmp(out, "one -b -1 -o cat\ntwo\nthree\n"), "rh_journal_lines: the lines that fit, whole, with the fixed argv (got %d '%s')", k, out);
    CHECK(rh_journal_lines(argv, NULL, 10) == -1 && rh_journal_lines(argv, out, 0) == -1, "rh_journal_lines: no buffer: -1");
    /* 4.3 final review (B8): more than run_journal's 64 MB. A query without -n (this start-up's kernel lines: the oldest are the
       ones wanted) keeps the first lines that fit; a query with -n (the newest lines of an earlier start-up) is missing its
       end and stays a failure */
    if ((f = fopen(path, "w"))) {
        const char *first[] = { "journalctl", "-b", "0", "-k", "-o", "cat", NULL };
        const char *newest[] = { "journalctl", "-b", "-1", "-k", "-o", "json", "-n", "20000", NULL };
        char big[200];
        fprintf(f, "#!/bin/sh\nprintf 'x86/amd: Previous system reset reason [0x08000800]: made-up\\n'\nyes 'made-up-firewall: a chatty kernel line, repeated' | head -c 70000000\n");
        fclose(f);
        chmod(path, 0700);
        k = rh_journal_lines(first, big, sizeof big);
        CHECK(k >= 1 && !strncmp(big, "x86/amd: Previous system reset reason [0x08000800]: made-up\n", 60),
              "B8: past 64 MB without -n: the first lines that fit are kept (got %d '%.70s')", k, k > 0 ? big : "");
        k = rh_journal_lines(newest, big, sizeof big);
        CHECK(k == -1 && big[0] == 0, "B8: past 64 MB with -n (the newest lines were wanted): still -1, nothing kept (got %d)", k);
    }
    unsetenv("SRS_TEST_RESETS_JOURNALCTL");
    unsetenv("SRS_TESTING");
    unlink(path);
    rmdir(dir);
}

int main(void)
{
    rh_report *r = calloc(1, sizeof *r);
    char *j, *p;
    rh_boot *b;
    setenv("TZ", "UTC", 1);
    tzset();

    /* ---- the boot list ---- */
    j = json_boots(7);
    CHECK(rh_parse_boots(r, j, 20) == 7, "JSON: all 7 kept");
    CHECK(r->nall == 7 && r->nboot == 7 && !strcmp(r->boot[0].id, B1) && r->boot[6].index == 0, "JSON: oldest first, index 0 last");
    CHECK(r->boot[2].first_us == US(START(2)) + 123456 && r->boot[2].last_us == US(END(2)) + 654321, "JSON: times to the microsecond");
    memset(r, 0, sizeof *r);
    CHECK(rh_parse_boots(r, j, 3) == 3 && r->nall == 7 && !strcmp(r->boot[0].id, B5) && !strcmp(r->boot[2].id, B7), "JSON: the newest 3 of 7");
    free(j);
    memset(r, 0, sizeof *r);
    CHECK(rh_parse_boots(r, "IDX BOOT ID                          FIRST ENTRY                 LAST ENTRY\n"
                            " -1 " B1 " Sat 2026-01-10 00:00:00 UTC Sat 2026-01-10 01:00:00 UTC\n"
                            "  0 " B2 " Sat 2026-01-10 01:02:00 UTC Sat 2026-01-10 02:03:04 UTC\n", 20) == 2, "table with header");
    CHECK(r->boot[0].first_us == US(T0) && r->boot[1].last_us == US(T0 + 7384) && r->boot[1].index == 0, "table: UTC times, index");
    memset(r, 0, sizeof *r);
    CHECK(rh_parse_boots(r, " -1 " B3 " Sat 2026-01-10 00:00:00 UTC\xe2\x80\x94Sat 2026-01-10 01:00:00 UTC\n", 20) == 1
          && r->boot[0].last_us == US(T0 + 3600), "older systemd's table (an em dash between the times)");
    memset(r, 0, sizeof *r);
    CHECK(rh_parse_boots(r, "No journal files were found.\n", 20) == -1, "not a boot list: -1");
    CHECK(rh_parse_boots(r, "[]", 20) == -1, "an empty JSON list: -1");
    CHECK(rh_parse_boots(r, "[{\"index\":0,\"boot_id\":\"not-an-id\"}]", 20) == -1, "a bad boot ID is skipped");

    /* ---- seven start-ups, each ending a different way ----
       B1 clean restart (logind), the next start-up (B2) logs CF9 + ACPI
       B2 clean shutdown from journald's stop alone (no start after it), B3 logs ACPI power state
       B3 the initrd's journal stop and start at its beginning, then nothing: ended abruptly; B4 logs a sync flood
       B4 logind "powering down", then the log goes on 20 minutes: began; B5 logs nothing (an Intel PC, an older kernel)
       B5 no kernel lines, no shutdown line: not known; B6 has no kernel lines either, so B5's reason is not known
       B6 systemd's reboot.target (no logind line) and a soft reboot earlier: clean restart; B7 logs the watchdog
       B7 running */
    memset(r, 0, sizeof *r);
    j = json_boots(7);
    rh_parse_boots(r, j, 20);
    free(j);
    r->ok = 1;   /* as rh_collect sets it once the boot list is in */
    r->wanted = 20;
    r->markers_read = 1;
    marker(r, B1, LOGIND, NULL, "System is rebooting.", END(1 - 1) - 20);
    marker(r, B1, JSTART, NULL, "Journal started", START(0) + 3);
    marker(r, B1, JSTOP, NULL, "Journal stopped", START(0) + 2);          /* the initrd's stop, BEFORE its start: never counts */
    marker(r, B2, JSTART, NULL, "Journal started", START(1) + 4);
    marker(r, B2, JSTOP, NULL, "Journal stopped", END(1) - 5);
    marker(r, B3, JSTOP, NULL, "Journal stopped", START(2) + 3);
    marker(r, B3, JSTART, NULL, "Journal started", START(2) + 4);
    marker(r, B4, LOGIND, NULL, "System is powering down.", END(3) - 1200);
    marker(r, B6, LOGIND, NULL, "System is soft-rebooting.", START(5) + 600);   /* a soft reboot keeps the boot ID: not an end */
    marker(r, B6, UNITSTART, "graphical.target", "Reached target Graphical Interface.", START(5) + 30);
    marker(r, B6, UNITSTART, "reboot.target", "Reached target System Reboot.", END(5) - 2);
    marker(r, "99999999999999999999999999999999", LOGIND, NULL, "System is rebooting.", END(2));   /* a boot not in the list */
    rh_kernel_text(&r->boot[0], KERNEL_PLAIN);
    rh_kernel_text(&r->boot[1], "x86/amd: Previous system reset reason [0x00300800]: software wrote 0xE to reset control register 0xCF9\n"
                                "x86/amd: Previous system reset reason [0x00300800]: ACPI power state transition occurred\n"
                                "mce: [Hardware Error]: Machine check events logged\n"
                                "[Hardware Error]: Corrected error, no action required.\n"
                                "[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n"
                                "[Hardware Error]: IPID: 0x000300b020049600\n"
                                "[Hardware Error]: Decode Unit Ext. Error Code: 1\n"
                                "mce: [Hardware Error]: Machine check events logged\n"
                                "[Hardware Error]: Corrected error, no action required.\n"
                                "[Hardware Error]: CPU:2 (19:61:2) MC0_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9c20000000000001\n"
                                "[Hardware Error]: IPID: 0x000300b020049600\n"
                                "[Hardware Error]: Load Store Unit Ext. Error Code: 2\n");
    rh_kernel_text(&r->boot[2], "x86/amd: Previous system reset reason [0x00200800]: ACPI power state transition occurred\n");
    rh_kernel_text(&r->boot[3], "x86/amd: Previous system reset reason [0x08000800]: an uncorrected error caused a data fabric sync flood event\n"
                                "x86/amd: Previous system reset reason [0x01000800]: a second value, kept out\n"
                                "mce: [Hardware Error]: Machine check events logged\n"
                                "[Hardware Error]: Uncorrected, software restartable error.\n"
                                "[Hardware Error]: CPU:4 (19:61:2) MC3_STATUS[-|UE|MiscV|-|PCC|-|-|-|-|-]: 0xbe20000000010150\n"
                                "[Hardware Error]: IPID: 0x000300b020049600\n"
                                "[Hardware Error]: Decode Unit Ext. Error Code: 1\n");
    rh_kernel_text(&r->boot[4], KERNEL_PLAIN);
    rh_kernel_text(&r->boot[5], "");
    rh_kernel_text(&r->boot[6], "x86/amd: Previous system reset reason [0x02000800]: hardware watchdog timer expired\n");
    b = &r->boot[1];
    CHECK(b->fch_have && b->fch == 0x00300800 && !b->fch_other
          && !strcmp(b->fch_text, "software wrote 0xE to reset control register 0xCF9; ACPI power state transition occurred"),
          "the reset reason: one value, both of the kernel's lines, once each (got %08x '%s')", b->fch, b->fch_text);
    CHECK(b->mce_corr == 2 && b->mce_other == 0 && b->kernel_lines == 12, "B2: 2 corrected machine checks, 12 kernel lines (got %d %d %d)", b->mce_corr, b->mce_other, b->kernel_lines);
    CHECK(r->boot[3].fch == 0x08000800 && r->boot[3].fch_other && !strstr(r->boot[3].fch_text, "kept out"), "a second, different value: flagged, not mixed in");
    CHECK(r->boot[3].mce_other == 1 && r->boot[3].mce_corr == 0, "B4: 1 not-corrected machine check (got %d %d)", r->boot[3].mce_corr, r->boot[3].mce_other);
    CHECK(!r->boot[4].fch_have && r->boot[4].kernel_lines == 3, "B5: kernel lines, no reset reason");
    CHECK(r->boot[5].kernel_lines == 0 && r->boot[5].kernel_read, "B6: read, but no kernel lines");
    CHECK(rh_fch_fault(0x08000800) && rh_fch_fault(0x02000800) && rh_fch_fault(0x00000001) && rh_fch_fault(0x80000000)
          && !rh_fch_fault(0x00300800) && !rh_fch_fault(0x01000800) && !rh_fch_fault(0x00010000) && !rh_fch_fault(0x00000002),
          "fault bits: thermal, sync flood, watchdog, software sync flood yes; CF9, ACPI, boot timer, reset pin, power button no");
    /* pstore: a firmware record written during B3, a systemd-pstore copy saved during B5 (so B4's) and one before the list */
    rh_pstore_add(r, "dmesg-efi-176800000000001", START(2) + 1800, 1234, 0);
    rh_pstore_add(r, "1768017000/dmesg-efi-176801700000001", START(4) + 40, 4321, 1);
    rh_pstore_add(r, "dmesg-efi-100000000000001", T0 - 86400, 99, 0);
    r->pstore_sys = 1; r->pstore_var = 1;
    rh_classify(r);
    CHECK(!strcmp(r->boot[0].id, B7) && !strcmp(r->boot[6].id, B1), "newest first after rh_classify");
    CHECK(by_id(r, B7)->end == RH_RUNNING, "B7 running (got %d)", by_id(r, B7)->end);
    CHECK(by_id(r, B1)->end == RH_RESTART, "B1 clean restart from logind (got %d)", by_id(r, B1)->end);
    CHECK(by_id(r, B2)->end == RH_CLEAN, "B2 clean shutdown from journald's last stop (got %d)", by_id(r, B2)->end);
    CHECK(by_id(r, B3)->end == RH_ABRUPT, "B3 abrupt: the initrd's stop has a start after it (got %d)", by_id(r, B3)->end);
    CHECK(by_id(r, B4)->end == RH_BEGAN, "B4 a shutdown that ran on 20 minutes (got %d)", by_id(r, B4)->end);
    CHECK(by_id(r, B5)->end == RH_ABRUPT, "B5 abrupt: kernel lines, no shutdown line (got %d)", by_id(r, B5)->end);
    CHECK(by_id(r, B6)->end == RH_RESTART, "B6 clean restart from reboot.target; the soft reboot did not count (got %d)", by_id(r, B6)->end);
    CHECK(by_id(r, B3)->pstore == 1 && by_id(r, B4)->pstore == 1 && by_id(r, B5)->pstore == 0, "pstore: the firmware's record to B3, systemd-pstore's copy to B4");

    p = page(r);
    if (getenv("RH_UNIT_SHOW")) fputs(p ? p : "", stdout);
    CHECK(p && strstr(p, "Reset history - why did my PC restart?"), "the page's title");
    CHECK(p && strstr(p, "the newest") == NULL && strstr(p, "7, all the journal keeps"), "all 7 shown");
    CHECK(p && strstr(p, "3 clean, 2 ended abruptly, 1 where the log ran on after a shutdown began"), "the summary: B1, B2, B6 clean; B3, B5 abrupt; B4 ran on");
    CHECK(p && strstr(p, "2 point at a fault"), "two reasons point at a fault (sync flood, watchdog)");
    /* attribution: B3's row carries B4's sync flood, B6's row B7's watchdog; B7 (running) none; B4's row "none logged" (B5 logged none);
       B5's row "not known" (B6 has no kernel lines) */
    {
        const char *r3 = p ? strstr(p, "1970") : NULL, *row;
        (void)r3;
        row = p ? strstr(p, "Ended abruptly") : NULL;   /* the first abrupt row, newest first = B5 */
        CHECK(row && strstr(row, "not known") && strstr(row, "not known") < strstr(row, "\n"), "B5's row: reset reason not known (B6 has no kernel lines)");
        row = p ? strstr(p, "Shutdown began, log ran on") : NULL;
        CHECK(row && strstr(row, "none logged") && strstr(row, "none logged") < strstr(row, "\n"), "B4's row: none logged by B5");
        CHECK(row && strstr(row, "A shutdown began at 2026-01-10 03:46, but the log goes on for 20 more minutes"), "B4: when the shutdown began and how long the log went on");
        row = row ? strstr(row + 1, "Ended abruptly") : NULL;   /* B3 */
        CHECK(row && strstr(row, "0x08000800") && strstr(row, "0x08000800") < strstr(row, "\n"), "B3's row: B4's sync flood value");
        CHECK(row && strstr(row, "Reset reason 0x08000800, logged at the next start-up: an uncorrected error caused a data fabric sync flood event "
                                 "(a second, different value was logged too)"), "  ... and the kernel's words under it");
        row = p ? strstr(p, "Still running") : NULL;
        CHECK(row && strstr(row, " -  ") && strstr(row, " -  ") < strstr(row, "\n"), "B7 running: no reason yet");
        row = p ? strstr(p, "2026-01-10 05:10") : NULL;   /* B6 started at START(5) = 05:10 */
        CHECK(row && strstr(row, "0x02000800") && strstr(row, "hardware watchdog timer expired"), "B6's row: B7's watchdog");
        row = p ? strstr(p, "2026-01-10 00:00") : NULL;   /* B1 */
        CHECK(row && strstr(row, "Clean restart") && strstr(row, "ACPI power state transition occurred"), "B1's row: clean restart, B2's CF9 + ACPI");
        CHECK(p && strstr(p, "2 corrected"), "B2's machine checks: 2 corrected");
        CHECK(p && strstr(p, "1 not corrected"), "B4's machine checks: 1 not corrected");
        CHECK(p && strstr(p, "/sys/fs/pstore/dmesg-efi-176800000000001  (1234 bytes)") && strstr(p, "/var/lib/systemd/pstore/1768017000/dmesg-efi-176801700000001"),
              "the pstore list");
        CHECK(p && strstr(p, "How to read this") && strstr(p, "a tripped breaker"), "the plain-words footer");
    }
    free(p);

    /* the shutdown lines could not be read: every start-up but the running one is not known */
    memset(r, 0, sizeof *r);
    j = json_boots(3);
    rh_parse_boots(r, j, 20);
    free(j);
    rh_kernel_text(&r->boot[0], KERNEL_PLAIN);
    rh_classify(r);
    CHECK(r->boot[0].end == RH_RUNNING && r->boot[1].end == RH_UNKNOWN && r->boot[2].end == RH_UNKNOWN, "no shutdown lines read: not known, never abrupt");

    /* ---- Fable review of 4.2.1, findings 4 and 8 ---- */
    /* (4) a 20,000-character machine-check line: the buffer grows by as many doublings as the line needs (ASan: no overflow;
       before the fix the first 16 KB buffer was written past) */
    memset(r, 0, sizeof *r);
    j = json_boots(2);
    rh_parse_boots(r, j, 20);
    free(j);
    {
        size_t L = 20000, o = 0;
        char *t = malloc(L + 400);
        /* (the long line first: the buffer's first size, 16 KB, doubled once is still too small for it) */
        o += (size_t)snprintf(t + o, L + 400 - o, "[Hardware Error]: ");
        memset(t + o, 'x', L); o += L;
        o += (size_t)snprintf(t + o, L + 400 - o, "\nmce: [Hardware Error]: Machine check events logged\n[Hardware Error]: Corrected error, no action required.\n"
                                                  "[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n");
        rh_kernel_text(&r->boot[0], t);
        CHECK(r->boot[0].mce_corr == 1 && r->boot[0].kernel_lines == 4, "a 20,000-character machine-check line: read, counted (corr %d, lines %d)",
              r->boot[0].mce_corr, r->boot[0].kernel_lines);
        free(t);
    }
    /* (8) logind's "System userspace is rebooting." is a soft reboot (the boot ID stays): not an end */
    memset(r, 0, sizeof *r);
    j = json_boots(3);
    rh_parse_boots(r, j, 20);
    free(j);
    r->ok = 1; r->wanted = 20; r->markers_read = 1;
    marker(r, B1, LOGIND, NULL, "System userspace is rebooting.", START(0) + 600);
    marker(r, B2, LOGIND, NULL, "System userspace is rebooting.", START(1) + 600);
    marker(r, B2, LOGIND, NULL, "System is powering down.", END(1) - 10);
    rh_kernel_text(&r->boot[0], KERNEL_PLAIN); rh_kernel_text(&r->boot[1], KERNEL_PLAIN); rh_kernel_text(&r->boot[2], KERNEL_PLAIN);
    rh_classify(r);
    CHECK(by_id(r, B1)->end == RH_ABRUPT, "a soft reboot (\"System userspace is rebooting.\") is not a clean restart: B1 ended abruptly (got %d)", by_id(r, B1)->end);
    CHECK(by_id(r, B2)->end == RH_POWEROFF, "... and does not hide a later power off (got %d)", by_id(r, B2)->end);
    /* (8) more than 4096 start-ups: the NEWEST are kept, never the oldest 4096 */
    {
        int N = 5000, i, k;
        size_t cap = (size_t)N * 160 + 16, u = 0;
        char *big = malloc(cap), want[40];
        u += (size_t)snprintf(big + u, cap - u, "[");
        for (i = 0; i < N; i++)
            u += (size_t)snprintf(big + u, cap - u, "%s{\"index\":%d,\"boot_id\":\"%032x\",\"first_entry\":%lld,\"last_entry\":%lld}",
                                  i ? "," : "", i - (N - 1), i + 1, US(START(i)), US(END(i)));
        snprintf(big + u, cap - u, "]");
        memset(r, 0, sizeof *r);
        k = rh_parse_boots(r, big, 20);
        snprintf(want, sizeof want, "%032x", N);
        CHECK(k == 20 && r->nall == N && !strcmp(r->boot[19].id, want) && r->boot[19].index == 0,
              "5000 start-ups: the newest 20 kept (the last one %s, index %d; nall %d)", r->boot[19].id, r->boot[19].index, r->nall);
        snprintf(want, sizeof want, "%032x", N - 19);
        CHECK(!strcmp(r->boot[0].id, want), "  ... in order, oldest of them first (%s)", r->boot[0].id);
        free(big);
    }
    /* (7b) 4.3 re-review (N1): the table keeps the NEWEST RH_MAX_PSTORE records, whatever order they are met in */
    memset(r, 0, sizeof *r);
    for (int i = 0; i < RH_MAX_PSTORE; i++) {
        char nm[64];
        snprintf(nm, sizeof nm, "17650000%02d/dmesg.txt", i);
        rh_pstore_add(r, nm, T0 - 86400 * 30 + i, 100, 1);
    }
    CHECK(r->npstore == RH_MAX_PSTORE && r->pstore_more == 0 && !strcmp(r->ps[0].name, "1765000000/dmesg.txt")
          && !strcmp(r->ps[RH_MAX_PSTORE - 1].name, "1765000031/dmesg.txt"), "N1: exactly %d records: all kept, in the order met, none counted as more (got %d, %d more)",
          RH_MAX_PSTORE, r->npstore, r->pstore_more);
    for (int i = RH_MAX_PSTORE; i < 40; i++) {
        char nm[64];
        snprintf(nm, sizeof nm, "17650000%02d/dmesg.txt", i);
        rh_pstore_add(r, nm, T0 - 86400 * 30 + i, 100, 1);
    }
    rh_pstore_add(r, "1768099999/dmesg.txt", T0 + 77, 4321, 1);   /* the new crash record, met last */
    rh_pstore_add(r, "1760000000/dmesg.txt", T0 - 86400 * 90, 5, 1);   /* and one older than all that are kept */
    rh_pstore_add(r, "dmesg-efi-0", 0, 5, 0);   /* (a time not known never pushes a dated record out) */
    {
        int have_new = 0, have_old0 = 0, have_oldest = 0, have_unknown = 0, newest_old = 0;
        for (int i = 0; i < r->npstore; i++) {
            if (!strcmp(r->ps[i].name, "1768099999/dmesg.txt") && r->ps[i].t == T0 + 77 && r->ps[i].size == 4321 && r->ps[i].var == 1) have_new = 1;
            if (!strcmp(r->ps[i].name, "1765000000/dmesg.txt")) have_old0 = 1;
            if (!strcmp(r->ps[i].name, "1760000000/dmesg.txt")) have_oldest = 1;
            if (!strcmp(r->ps[i].name, "dmesg-efi-0")) have_unknown = 1;
            if (!strcmp(r->ps[i].name, "1765000039/dmesg.txt")) newest_old = 1;
        }
        CHECK(have_new, "N1: 40 older records met first, then a new one: the new one is kept");
        CHECK(r->npstore == RH_MAX_PSTORE && r->pstore_more == 11, "N1: still %d kept, the other 11 counted (got %d, %d more)", RH_MAX_PSTORE, r->npstore, r->pstore_more);
        CHECK(!have_old0 && newest_old && !have_oldest && !have_unknown, "N1: the oldest went, the newest of the old stayed; an older or undated record met when full is not kept");
    }
    /* (8) absurd numbers are not cast: a time of 1e300 us is "not known" (0), a pstore time past the year 9999 too, and a
       marker time with 30 digits does not overflow (UBSan) */
    memset(r, 0, sizeof *r);
    CHECK(rh_parse_boots(r, "[{\"index\":0,\"boot_id\":\"" B1 "\",\"first_entry\":1e300,\"last_entry\":-5}]", 20) == 1
          && r->boot[0].first_us == 0 && r->boot[0].last_us == 0, "JSON times 1e300 and -5: not known (got %lld %lld)", r->boot[0].first_us, r->boot[0].last_us);
    rh_pstore_add(r, "dmesg-efi-1", 99999999999999LL, 10, 0);
    rh_pstore_add(r, "dmesg-efi-2", -7, 10, 0);
    CHECK(r->npstore == 2 && r->ps[0].t == 0 && r->ps[1].t == 0, "pstore times past 9999 or before 1970: not known");
    marker(r, B1, LOGIND, NULL, "System is rebooting.", 0);
    rh_marker(r, "{\"_BOOT_ID\":\"" B1 "\",\"__REALTIME_TIMESTAMP\":\"999999999999999999999999999999\",\"MESSAGE_ID\":\"" JSTOP "\",\"MESSAGE\":\"Journal stopped\"}");
    CHECK(r->boot[0].jstop_us > 0, "a 30-digit marker time: read without overflow (saturated)");
    p = page(r);
    CHECK(p != NULL, "the page with absurd times is drawn");
    free(p);

    /* no boot list: the page says why and shows no table */
    memset(r, 0, sizeof *r);
    snprintf(r->why, sizeof r->why, "there is no journalctl on this PC (not a systemd system?)");
    p = page(r);
    CHECK(p && strstr(p, "Not read: there is no journalctl on this PC") && !strstr(p, "How it ended"), "no boot list: the reason, no table");
    free(p);

    /* ---- 4.3 (Task 11) ---- */
    t_rh_timeout_then_unmount_is_clean(r);
    t_rh_clean_notice_level(r);
    t_rh_unfinished(r);
    t_rh_frozen_pid1_habit(r);
    t_rh_timeout_before_shutdown_ignored(r);
    t_rh_journal_stopped_still_clean(r);
    t_rh_unmount_then_timeout_unfinished(r);
    t_rh_user_manager_timeout_ignored(r);
    t_rh_completion_lines(r);
    t_rh_journal_lines();

    free(r);
    printf("reset-hist-unit: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
