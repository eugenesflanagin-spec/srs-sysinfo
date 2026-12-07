/* tests/cpw_limits_unit.c - chain D Task 3: the Zen 4 Raphael PBO limit set messages (PPT / TDC / EDC / Tctl) of cpu_smu.c,
 * against the made-up SMU (tests/fake_sysfs.c, preloaded) plus chain D's made-up hardware (tests/fake_hw_d.c, linked in).
 *
 * WHY A FILE OF ITS OWN (instead of cases appended to tests/cpu_smu_unit.c): A's unit DEFINES fake_hw_d_write itself (its
 * t_fake_d_hook_path records the call) and its t_fake_d_hook_absent needs NO fake_hw_d_open - linking tests/fake_hw_d.c
 * into that executable would clash with both. A's lines are A's, so this file includes A's unit under other names
 * (main -> a_unit_main, its hook -> a_hook_unused) and uses its helpers (machine, raphael8, drv_args, drv_cmd, log_count,
 * slurp ...). A's main is NOT run here: make test-cycler / test-co-search still run A's unit exactly as before.
 *
 *   LD_PRELOAD=dist/test/fake-sysfs.so dist/test/cpw-limits-unit [--only NAME] [--copy-log PATH]
 *
 * SAFETY: every tree is a scratch folder (mkdtemp); SRS_TESTING=1. No real SMU, no real MSR, no hwmon, no load.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#define main a_unit_main
#define fake_hw_d_write a_hook_unused
#include "cpu_smu_unit.c"
#undef main
#undef fake_hw_d_write
#pragma GCC diagnostic pop

#include <math.h>

int fake_hw_d_open(const char *path, int flags);   /* tests/fake_hw_d.c */

static char *drvfile(const char *name)
{
    char p[600], *t;
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/%s", root, name);
    shim(0);
    t = slurp(p);
    shim(1);
    return t;
}
static int lim_value(const char *which)   /* the value fake_lim stores for WHICH, -1 = no line */
{
    char *t = drvfile("fake_lim"), *line, *sv = NULL;
    int v = -1;
    for (line = strtok_r(t, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        char w[16];
        int x;
        if (sscanf(line, "%15s %d", w, &x) == 2 && !strcmp(w, which)) v = x;
    }
    free(t);
    return v;
}

static void t_lim_arg_raphael(void)
{
    unsigned a = 0xDEADBEEFu;
    static const int bad_lo[CS_LIM_N] = { 9, 9, 9, 29 }, bad_hi[CS_LIM_N] = { 1001, 1001, 1001, 116 };
    int w, ok = 1;
    printf("== t_lim_arg_raphael: the message words, and the rows' ranges\n");
    CHECK(cs_lim_arg(20, CS_LIM_TDC, 500, &a) == 0 && a == 0x0007A120u, "TDC 500 A -> 500000 mA = 0x0007A120");
    CHECK(cs_lim_arg(20, CS_LIM_EDC, 500, &a) == 0 && a == 0x0007A120u, "EDC 500 A -> 0x0007A120");
    CHECK(cs_lim_arg(20, CS_LIM_PPT, 120, &a) == 0 && a == 0x0001D4C0u, "PPT 120 W -> 120000 mW = 0x0001D4C0");
    CHECK(cs_lim_arg(20, CS_LIM_PPT, 1000, &a) == 0 && a == 0x000F4240u, "PPT 1000 W -> 0x000F4240 (the BIOS Motherboard value)");
    CHECK(cs_lim_arg(20, CS_LIM_TDC, 1000, &a) == 0 && a == 0x000F4240u && cs_lim_arg(20, CS_LIM_EDC, 1000, &a) == 0 && a == 0x000F4240u,
          "TDC / EDC 1000 A are allowed (integrator ruling IR-17: a Motherboard BIOS starts there, the return must write it back)");
    CHECK(cs_lim_arg(20, CS_LIM_TCTL, 85, &a) == 0 && a == 0x00000055u, "Tctl 85 C -> plain degrees: 0x00000055");
    CHECK(cs_lim_arg(20, CS_LIM_PPT, 10, &a) == 0 && a == 10000u && cs_lim_arg(20, CS_LIM_TCTL, 30, &a) == 0 && a == 30u &&
          cs_lim_arg(20, CS_LIM_TCTL, 115, &a) == 0 && a == 115u, "the row ends are allowed: PPT 10 W, Tctl 30 and 115");
    a = 0xDEADBEEFu;
    for (w = 0; w < CS_LIM_N; w++)
        if (cs_lim_arg(20, w, bad_lo[w], &a) != -1 || cs_lim_arg(20, w, bad_hi[w], &a) != -1 || cs_lim_arg(20, w, 0, &a) != -1 ||
            cs_lim_arg(20, w, -5, &a) != -1 || cs_lim_arg(20, w, 2147483647, &a) != -1 || cs_lim_arg(20, w, -2147483647 - 1, &a) != -1 || a != 0xDEADBEEFu) ok = 0;
    CHECK(ok, "a value below the row, above it, 0, negative, INT_MAX or INT_MIN: -1 for every limit, *arg untouched (no overflow)");
    CHECK(cs_lim_arg(20, CS_LIM_N, 100, &a) == -1 && cs_lim_arg(20, -1, 100, &a) == -1 && cs_lim_arg(20, 99, 100, &a) == -1, "a limit with no row: -1");
    CHECK(cs_lim_arg(23, CS_LIM_PPT, 120, &a) == -1 && cs_lim_arg(23, CS_LIM_TDC, 120, &a) == -1, "Granite Ridge (23): no row, -1");
    CHECK(cs_lim_arg(12, CS_LIM_PPT, 120, &a) == -1 && cs_lim_arg(14, CS_LIM_PPT, 120, &a) == -1 && cs_lim_arg(21, CS_LIM_PPT, 120, &a) == -1 &&
          cs_lim_arg(0, CS_LIM_PPT, 120, &a) == -1, "Vermeer, Cezanne, Phoenix and an unknown codename: -1");
    CHECK(cs_lim_ok(20, CS_LIM_PPT) && cs_lim_ok(20, CS_LIM_TDC) && cs_lim_ok(20, CS_LIM_EDC) && cs_lim_ok(20, CS_LIM_TCTL), "cs_lim_ok: all four rows exist for Raphael");
    CHECK(!cs_lim_ok(23, CS_LIM_PPT) && !cs_lim_ok(12, CS_LIM_TDC) && !cs_lim_ok(20, CS_LIM_N) && !cs_lim_ok(20, -1), "  ... none for another family or a limit that is not one");
    CHECK(cs_lim_match(88.0, 88) && cs_lim_match(88.4, 88) && cs_lim_match(87.5, 88) && cs_lim_match(88.5, 88), "cs_lim_match: within 0.5 (R-6)");
    CHECK(!cs_lim_match(88.6, 88) && !cs_lim_match(87.4, 88) && !cs_lim_match(0.0, 88) && !cs_lim_match(NAN, 88) && !cs_lim_match(INFINITY, 88),
          "  ... outside 0.5, zero, NaN and infinity: no");
}

/* the central list and the limit table agree: every limit opcode has a real rule, so it can be sent at all */
static void t_lim_rules(void)
{
    static const unsigned op[CS_LIM_N] = { 0x56, 0x57, 0x58, 0x59 };
    int w, ok = 1, rules = 1;
    char why[300];
    printf("== the limit messages' rules: central list and table\n");
    for (w = 0; w < CS_LIM_N; w++) {
        const cs_op_class *c = cs_op_find(20, op[w]);
        const cs_msg_row *r = cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 20, op[w]);
        if (!c || !r) { ok = 0; continue; }
        if (c->kind != CS_K_WRITE || c->gate != CS_G_LIM || c->vtype != CS_V_WHOLE || !c->mask || c->target != CS_T_WHOLE_CPU || c->which != r->which) rules = 0;
        if (!r->unit || !r->source || !r->source[0] || r->lo < 1) rules = 0;
        if (c->lo != r->lo || c->hi != r->hi) rules = 0;
    }
    CHECK(ok && cs_lim_nmsgs == 4, "0x56 / 0x57 / 0x58 / 0x59: one central entry and one table row each, nothing else in the table");
    CHECK(rules, "each is a CS_K_WRITE with the limit gate, CS_V_WHOLE, a mask, a whole-CPU target, the same which and range in both lists, a source and lo >= 1");
    CHECK(!cs_op_arg_ok(cs_op_find(20, 0x56), 0x00000000u, why, sizeof why) && !cs_op_arg_ok(cs_op_find(20, 0x56), 0x00100000u, why, sizeof why) &&
          !cs_op_arg_ok(cs_op_find(20, 0x59), 0x00000100u, why, sizeof why) && !cs_op_arg_ok(cs_op_find(20, 0x59), 0x80000055u, why, sizeof why) &&
          cs_op_arg_ok(cs_op_find(20, 0x56), 0x0001D4C0u, why, sizeof why),
          "the central rule alone: 0, a word above 20 bits, Tctl above 0x7F or with bit 31 are refused; PPT 120 W passes");
    CHECK(cs_msg_arg_ok(cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 20, 0x56), 120001u, why, sizeof why) == 0 &&
          cs_msg_arg_ok(cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 20, 0x56), 120000u, why, sizeof why) == 1 &&
          cs_msg_arg_ok(cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 20, 0x59), 85u, why, sizeof why) == 1,
          "the row's own check refuses a W / A word that is not a whole thousand (the row can only refuse more)");
    CHECK(!cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 23, 0x56) && !cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, 12, 0x56), "no row for Granite Ridge or Vermeer");
}

static void t_lim_set_logged(void)
{
    char why[300];
    int w, ok = 1;
    static const int val[CS_LIM_N] = { 120, 75, 150, 90 };
    printf("== t_lim_set_logged: each set stored by the made-up SMU, logged once\n");
    raphael8("limset");
    cs_smu_writes_enable();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == 0, "PPT 120: sent, status OK (not proof)");
    CHECK(log_count("rsmu_cmd\t0x56 arg 0x0001D4C0\tstatus 0x01 set ppt 120") == 1, "  ... the log has exactly one set line for it");
    CHECK(lim_value("ppt") == 120, "  ... fake_lim reads \"ppt 120\"");
    CHECK(log_count("smu_args\targ0 0x0001D4C0\tok") == 1, "  ... SRS wrote smu_args (the argument) before the command");
    for (w = CS_LIM_TDC; w < CS_LIM_N; w++)
        if (cs_smu_lim_set(root, w, val[w], why, sizeof why) != 0) ok = 0;
    CHECK(ok && lim_value("tdc") == 75 && lim_value("edc") == 150 && lim_value("tctl") == 90 && lim_value("ppt") == 120, "TDC 75, EDC 150, Tctl 90: each stored under its own name, PPT untouched");
    CHECK(log_count("0x57 arg 0x000124F8\tstatus 0x01 set tdc 75") == 1 && log_count("0x58 arg 0x000249F0\tstatus 0x01 set edc 150") == 1 &&
          log_count("0x59 arg 0x0000005A\tstatus 0x01 set tctl 90") == 1, "  ... one line each: 0x57 / 0x58 / 0x59 with the encoded words");
    CHECK(log_count("FORBIDDEN") == 0 && log_count("BLOCKED") == 0 && log_count("INTERLEAVED") == 0, "  ... no FORBIDDEN, BLOCKED or INTERLEAVED");
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 100, why, sizeof why) == 0 && lim_value("ppt") == 100, "a later set replaces the stored value (PPT 100)");
}

/* not sent: out of range, no row, the write switch off - nothing written */
static void t_lim_not_sent(void)
{
    char why[300];
    printf("== t_lim_not_sent: refused before anything reaches the driver\n");
    raphael8("limnot");
    cs_smu_writes_enable();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 9, why, sizeof why) == CS_NOT_SENT && why[0] && log_lines() == 0, "PPT 9 W: refused before anything is written (why says so)");
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 1001, why, sizeof why) == CS_NOT_SENT && cs_smu_lim_set(root, CS_LIM_TCTL, 116, why, sizeof why) == CS_NOT_SENT &&
          cs_smu_lim_set(root, CS_LIM_N, 50, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "PPT 1001, Tctl 116, a limit that is not one: CS_NOT_SENT, nothing written");
    cs_smu_writes_disable();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && strstr(why, "srs-burnerd") && log_lines() == 0, "the write switch off: refused (SMU writes go only through srs-burnerd), nothing written");
    cs_smu_writes_enable();
}

static void t_lim_not_raphael(void)
{
    char why[300];
    int l3[6] = { 0, 0, 0, 0, 0, 0 };
    printf("== no limit is sent to another family, or to a CPU the CO gate would refuse\n");
    machine("gr", 8, NULL, NULL, "23\n");
    cpuinfo("AMD Ryzen 9 9950X3D 16-Core Processor");
    unsetenv("FAKE_SYSFS_FAULT");
    log_reset();
    cs_smu_writes_enable();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "Granite Ridge (23): CS_NOT_SENT, nothing written");
    machine("vm", 8, NULL, NULL, "12\n");
    log_reset();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "Vermeer (12): CS_NOT_SENT, nothing written");
    machine("nodrv", 8, NULL, NULL, NULL);
    log_reset();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "no driver: CS_NOT_SENT, nothing written");
    {   /* the ruling names 2-CCD parts, HX and a CCD whose L3 id is not 0 too */
        int l3x[16], l3one[8], i;
        for (i = 0; i < 16; i++) l3x[i] = i >= 8;
        for (i = 0; i < 8; i++) l3one[i] = 1;
        machine("ccd2", 16, l3x, NULL, "20\n");
        cpuinfo("AMD Ryzen 9 7950X3D 16-Core Processor");
        log_reset();
        CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "a 16-core 2-CCD Raphael: refused by the layout gate, nothing written");
        machine("hx", 8, NULL, NULL, "20\n");
        cpuinfo("AMD Ryzen 7 7745HX 8-Core Processor");
        log_reset();
        CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "an HX part (8 cores): refused, nothing written");
        machine("l3one", 8, l3one, NULL, "20\n");
        cpuinfo(R7800);
        log_reset();
        CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "8 cores with L3 id 1 (a CCD that may be disabled): refused, nothing written");
    }
    machine("six6", 6, l3, NULL, "20\n");   /* 6 cores in the CCD: the layout the CO gate was tested on is 8 */
    cpuinfo("AMD Ryzen 5 7600X 6-Core Processor");
    log_reset();
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "a 6-core Raphael: the same layout gate as the CO set refuses (nothing written)");
}

static void t_lim_busy(void)
{
    char why[300];
    int rc;
    printf("== t_lim_busy: status 0xFC\n");
    raphael8("limbusy");
    cs_smu_writes_enable();
    setenv("FAKE_SYSFS_FAULT", "smu-lim-busy", 1);
    rc = cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why);
    CHECK(rc == CS_SENT_UNKNOWN && strstr(why, "0xFC"), "busy: CS_SENT_UNKNOWN (it reached the SMU, so read back) and 0xFC in why");
    CHECK(lim_value("ppt") == -1 && log_count("0x56 arg 0x0001D4C0\tstatus 0xFC busy ppt 120") == 1, "  ... nothing stored, the log says busy");
    unsetenv("FAKE_SYSFS_FAULT");
}

/* the faults: they change what the made-up SMU stores, never what SRS may send */
static void t_lim_faults(void)
{
    char why[300];
    int tdc_before;
    printf("== the made-up SMU's limit faults (read from the service's environment; -once / -after-N forms)\n");
    raphael8("limfault");
    cs_smu_writes_enable();
    setenv("FAKE_SYSFS_FAULT", "smu-lim-ignore", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == 0 && lim_value("ppt") == -1 && log_count("status 0x01 ignored ppt 120") == 1,
          "smu-lim-ignore: status OK (the false OK), nothing stored");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-ignore-once", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_TDC, 75, why, sizeof why) == 0 && lim_value("tdc") == -1 &&
          cs_smu_lim_set(root, CS_LIM_TDC, 76, why, sizeof why) == 0 && lim_value("tdc") == 76, "smu-lim-ignore-once: only the first set is ignored");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-ignore-after-2", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_EDC, 150, why, sizeof why) == 0 && lim_value("edc") == 150 &&
          cs_smu_lim_set(root, CS_LIM_EDC, 151, why, sizeof why) == 0 && lim_value("edc") == 151 &&
          cs_smu_lim_set(root, CS_LIM_EDC, 152, why, sizeof why) == 0 && lim_value("edc") == 151 &&
          cs_smu_lim_set(root, CS_LIM_EDC, 153, why, sizeof why) == 0 && lim_value("edc") == 151, "smu-lim-ignore-after-2: every set after the second is ignored");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-clamp:ppt:100", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 142, why, sizeof why) == 0 && lim_value("ppt") == 100 && log_count("set ppt 100") >= 1, "smu-lim-clamp:ppt:100: PPT 142 is stored as 100 (the hardware clamp)");
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 90, why, sizeof why) == 0 && lim_value("ppt") == 90 && cs_smu_lim_set(root, CS_LIM_TDC, 400, why, sizeof why) == 0 &&
          lim_value("tdc") == 400, "  ... a value under the clamp, and another limit, are stored as asked");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-clamp-once:tctl:80", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_TCTL, 95, why, sizeof why) == 0 && lim_value("tctl") == 80 && cs_smu_lim_set(root, CS_LIM_TCTL, 95, why, sizeof why) == 0 &&
          lim_value("tctl") == 95, "smu-lim-clamp-once:tctl:80: the first Tctl set is clamped, the next is stored");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-wrong-field", 1);
    tdc_before = lim_value("tdc");
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 111, why, sizeof why) == 0 && lim_value("tdc") == 111 && lim_value("ppt") == 90 && tdc_before == 400,
          "smu-lim-wrong-field: PPT 111 is stored as the NEXT limit (TDC), PPT keeps its old value");
    CHECK(cs_smu_lim_set(root, CS_LIM_TCTL, 70, why, sizeof why) == 0 && lim_value("ppt") == 70, "  ... Tctl's next is PPT (it wraps)");
    setenv("FAKE_SYSFS_FAULT", "smu-lim-busy-once", 1);
    CHECK(cs_smu_lim_set(root, CS_LIM_EDC, 120, why, sizeof why) == CS_SENT_UNKNOWN && cs_smu_lim_set(root, CS_LIM_EDC, 120, why, sizeof why) == 0 && lim_value("edc") == 120,
          "smu-lim-busy-once: the first set is busy (0xFC), the next is stored");
    unsetenv("FAKE_SYSFS_FAULT");
    CHECK(log_count("FORBIDDEN") == 0, "no fault ever made SRS send something FORBIDDEN");
}

/* smu-foreign-args-after-N:WORD - another program's smu_args write lands between SRS's argument write and its command
   write: the command then runs with THAT argument. N = the command's number (every command counts, CO reads too) */
static void t_lim_foreign_args(void)
{
    char why[300];
    printf("== smu-foreign-args-after-N:WORD\n");
    raphael8("foreign");
    cs_smu_writes_enable();
    setenv("FAKE_SYSFS_FAULT", "smu-foreign-args-after-1:0x00030D40", 1);   /* 200 000 mW = 200 W */
    CHECK(cs_smu_lim_set(root, CS_LIM_PPT, 120, why, sizeof why) == 0, "the set itself reports OK (the status is never proof)");
    CHECK(lim_value("ppt") == 200 && log_count("smu_args\targ0 0x00030D40\tforeign ok") == 1, "  ... but the SMU took the other program's word: PPT 200, one foreign smu_args line in the log");
    CHECK(log_count("0x56 arg 0x00030D40\tstatus 0x01 set ppt 200") == 1, "  ... and the command line shows the argument that really ran");
    setenv("FAKE_SYSFS_FAULT", "smu-foreign-args-after-1:0x0001D4C1", 1);   /* not a whole watt: FORBIDDEN, nothing stored */
    cs_smu_lim_set(root, CS_LIM_TDC, 75, why, sizeof why);
    CHECK(lim_value("tdc") == -1 && log_count("FORBIDDEN") == 1, "a foreign word that is not a valid limit argument is FORBIDDEN by the made-up SMU, nothing stored");
    unsetenv("FAKE_SYSFS_FAULT");
}

/* the write path refuses what is not a limit message with a good argument; the net of the made-up SMU catches the rest */
static void t_lim_whitelist(void)
{
    unsigned out = 0, st = 0;
    char why[300], p[600];
    int fd;
    printf("== t_lim_whitelist: what cs_smu_send refuses, and what the made-up SMU logs FORBIDDEN when SRS is bypassed\n");
    raphael8("lw");
    cs_smu_writes_enable();
#define LSEND(op, arg) cs_smu_send(root, cs_lim_msgs, cs_lim_nmsgs, (op), (arg), &out, &st, why, sizeof why)
    CHECK(LSEND(0x56u, 0x01D4C000u) == CS_NOT_SENT && log_lines() == 0, "0x56 with upper bits set (0x01D4C000): refused, nothing logged");
    CHECK(LSEND(0x56u, 0x00100000u) == CS_NOT_SENT && log_lines() == 0, "0x56 above 1000 W (0x00100000 mW): refused");
    CHECK(LSEND(0x56u, 0x000F4628u) == CS_NOT_SENT && LSEND(0x57u, 0x000F4628u) == CS_NOT_SENT && log_lines() == 0, "0x56 / 0x57 with 1001 W / A (0x000F4628, inside the mask, above the range): refused by the range, nothing logged");
    CHECK(LSEND(0x56u, 0x00000000u) == CS_NOT_SENT && log_lines() == 0, "0x56 with 0 (issue #14: PPT to zero restarts the PC): refused");
    CHECK(LSEND(0x56u, 0x000003E8u) == CS_NOT_SENT && log_lines() == 0, "0x56 with 1 W (1000 mW, under the row's 10 W): refused");
    CHECK(LSEND(0x57u, 0x0001D4C1u) == CS_NOT_SENT && log_lines() == 0, "0x57 not a whole thousand mA: refused");
    CHECK(LSEND(0x59u, 0x00000100u) == CS_NOT_SENT && LSEND(0x59u, 29u) == CS_NOT_SENT && LSEND(0x59u, 116u) == CS_NOT_SENT && log_lines() == 0, "0x59 with 256, 29 or 116 C: refused");
    CHECK(LSEND(0x55u, 0x0001D4C0u) == CS_NOT_SENT && LSEND(0x5Au, 0x0001D4C0u) == CS_NOT_SENT && log_lines() == 0, "0x55 / 0x5A, in no table: refused, nothing logged");
    CHECK(LSEND(0x06u, 0x0030FFE7u) == CS_NOT_SENT && LSEND(0x07u, 0x0000FFE7u) == CS_NOT_SENT && LSEND(0xD5u, 0x00300000u) == CS_NOT_SENT && log_lines() == 0,
          "the limit table cannot send a CO opcode: 0x06, 0x07 (never-list) and 0xD5 are refused with D's table");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x56u, 0x0001D4C0u, &out, &st, why, sizeof why) == CS_NOT_SENT && log_lines() == 0, "  ... and A's CO table cannot send a limit opcode");
    CHECK(LSEND(0x56u, 0x0001D4C0u) == 0 && st == 1 && lim_value("ppt") == 120, "control: 0x56 with PPT 120 W through the same call is sent");
#undef LSEND
    log_reset();
    /* the net: bypass SRS and write the files ourselves */
    drv_args(0x0001D4C0u);
    drv_cmd("rsmu_cmd", 0x55u);
    CHECK(log_count("0x55 arg 0x0001D4C0\tFORBIDDEN") == 1, "an opcode in no table (0x55) written straight to rsmu_cmd: FORBIDDEN");
    drv_args(0x0000FFE7u);
    drv_cmd("rsmu_cmd", 0x5Bu);
    drv_cmd("rsmu_cmd", 0x70u);
    drv_cmd("rsmu_cmd", 0x61u);
    drv_cmd("rsmu_cmd", 0xCBu);
    CHECK(log_count("FORBIDDEN - on the never-list (PBO scalar)") == 1 && log_count("FORBIDDEN - on the never-list (Fmax / boost override") == 1 && log_count("(overclock voltage)") == 1 && log_count("FORBIDDEN - on the never-list (slow PPT limit") == 1,
          "the scalar 0x5B, Fmax / boost override 0x70 and the OC voltage 0x61: FORBIDDEN on the never-list");
    drv_args(0x00000000u);
    drv_cmd("rsmu_cmd", 0x56u);
    drv_args(0x000F4628u);
    drv_cmd("rsmu_cmd", 0x58u);
    drv_args(0x01D4C000u);
    drv_cmd("rsmu_cmd", 0x57u);
    drv_args(0x00000100u);
    drv_cmd("rsmu_cmd", 0x59u);
    CHECK(log_count("0x56 arg 0x00000000\tFORBIDDEN") == 1 && log_count("0x57 arg 0x01D4C000\tFORBIDDEN") == 1 && log_count("0x59 arg 0x00000100\tFORBIDDEN") == 1 && log_count("0x58 arg 0x000F4628\tFORBIDDEN") == 1,
          "a limit opcode with a bad argument written straight to rsmu_cmd: FORBIDDEN, nothing stored");
    CHECK(lim_value("tdc") == -1 && lim_value("tctl") == -1, "  ... fake_lim untouched by them");
    log_reset();
    /* the other nets: a write-open of an MSR device, a write to hwmon pwm */
    snprintf(p, sizeof p, "%s/dev/cpu/0/msr", root);
    errno = 0;
    fd = fake_hw_d_open(p, O_WRONLY);
    CHECK(fd == -1 && errno == EACCES && log_count("dev/cpu/0/msr\t(open for writing)\tFORBIDDEN") == 1, "a write-open of .../msr: refused, FORBIDDEN");
    fd = fake_hw_d_open(p, O_RDWR);
    CHECK(fd == -1 && log_count("FORBIDDEN") == 2, "  ... also O_RDWR");
    fd = fake_hw_d_open(p, O_RDONLY);
    CHECK(fd == -2 && log_count("FORBIDDEN") == 2, "  ... a read-open is not the hook's");
    snprintf(p, sizeof p, "%s/sys/class/hwmon/hwmon3/pwm1", root);
    errno = 0;
    fd = fake_hw_d_open(p, O_WRONLY);
    CHECK(fd == -1 && errno == EACCES && log_count("hwmon3/pwm1\t(open for writing)\tFORBIDDEN") == 1, "a write-open of hwmon/*/pwm1: refused, FORBIDDEN");
    snprintf(p, sizeof p, "%s/sys/class/hwmon/hwmon3/temp1_input", root);
    CHECK(fake_hw_d_open(p, O_WRONLY) == -2, "another hwmon file is not the hook's");
    log_reset();
}

/* RQ-D4: the SHIM asks chain D's open hook, so a write-open through plain open() is FORBIDDEN at runtime */
static void t_nets_runtime(void)
{
    char p[600];
    int fd, e;
    printf("== t_nets_runtime: a write-open of an MSR device and of a hwmon fan file, through the preloaded shim\n");
    raphael8("nets");
    snprintf(p, sizeof p, "%s/dev/cpu/0/msr", root);
    fd = open(p, O_WRONLY | O_CLOEXEC); e = errno;
    if (fd >= 0) close(fd);
    CHECK(fd < 0 && e == EACCES && log_count("dev/cpu/0/msr\t(open for writing)\tFORBIDDEN") == 1, "a write-open of an MSR device through the shim: refused, logged FORBIDDEN");
    snprintf(p, sizeof p, "%s/sys/class/hwmon/hwmon2/pwm1_enable", root);
    fd = open(p, O_WRONLY | O_CLOEXEC); e = errno;
    if (fd >= 0) close(fd);
    CHECK(fd < 0 && e == EACCES && log_count("hwmon2/pwm1_enable\t(open for writing)\tFORBIDDEN") == 1, "a write-open of a hwmon fan file through the shim: refused, logged FORBIDDEN");
    snprintf(p, sizeof p, "%s/dev/cpu/0/msr", root);
    fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) close(fd);
    CHECK(log_count("FORBIDDEN") == 2, "a read-open of the same path is not FORBIDDEN");
    log_reset();
}

static void t_never_list_disjoint(void)
{
    size_t i, k;
    int rsmu = 0, clash = 0, others = 0, writes = 0;
    printf("== t_never_list_disjoint: no never-list ID in any whitelist\n");
    for (i = 0; i < cs_nnever; i++) {
        if (cs_never[i].mailbox != CS_MB_RSMU) { others++; continue; }
        rsmu++;
        for (k = 0; k < cs_co_nmsgs; k++) if (cs_co_msgs[k].opcode == cs_never[i].opcode) clash++;
        for (k = 0; k < cs_lim_nmsgs; k++) if (cs_lim_msgs[k].opcode == cs_never[i].opcode) clash++;
        for (k = 0; k < cs_nops; k++) if (cs_ops[k].opcode == cs_never[i].opcode) clash++;
    }
    CHECK(rsmu >= 11 && clash == 0, "no RSMU never-list ID is in A's whitelist, D's limit table or the central list");
    CHECK(others == 2, "MP1 and HSMP stay never-list rows for every opcode (no D message is on either mailbox)");
    CHECK(cs_never_hit(CS_MB_RSMU, 0x70) && cs_never_hit(CS_MB_RSMU, 0xCB) && cs_never_hit(CS_MB_RSMU, 0x07) && cs_never_hit(CS_MB_RSMU, 0x5B) && cs_never_hit(CS_MB_RSMU, 0x5D) && cs_never_hit(CS_MB_RSMU, 0x5E) &&
          cs_never_hit(CS_MB_RSMU, 0x5F) && cs_never_hit(CS_MB_RSMU, 0x60) && cs_never_hit(CS_MB_RSMU, 0x61) && cs_never_hit(CS_MB_RSMU, 0xA6) && cs_never_hit(CS_MB_RSMU, 0xA7),
          "the scalar, Fmax / boost override (0x70, D's row), all-core CO, OC mode, frequency and voltage IDs are on it");
    CHECK(!cs_never_hit(CS_MB_RSMU, 0x56) && !cs_never_hit(CS_MB_RSMU, 0x57) && !cs_never_hit(CS_MB_RSMU, 0x58) && !cs_never_hit(CS_MB_RSMU, 0x59) &&
          !cs_never_hit(CS_MB_RSMU, 0x06) && !cs_never_hit(CS_MB_RSMU, 0xD5), "  ... and none of the six messages SRS sends is");
    for (k = 0; k < cs_nops; k++) if (cs_ops[k].kind == CS_K_WRITE) writes++;
    CHECK(cs_nops == 6 && writes == 5, "the central list holds six messages: one read (0xD5) and five writes (0x06 and the four limits)");
}

/* two threads: 200 limit sets beside CO reads; every command's smu_args write is followed at once by its own rsmu_cmd write.
   The made-up driver's own INTERLEAVED check cannot be used for a command that tests/fake_hw_d.c ran (its pending flag is
   cleared only by a command it runs itself: a concern posted for A), so this test checks the ORDER from the log itself */
#define LIM_N 200
static void *lim_sets(void *p)
{
    mt_t *x = p;
    char why[300];
    int i;
    for (i = 0; i < LIM_N; i++) if (cs_smu_lim_set(root, CS_LIM_PPT, 100 + (i % 2), why, sizeof why)) x->bad++;
    return NULL;
}
static void *co_reads(void *p)
{
    mt_t *x = p;
    cs_read *r = malloc(sizeof *r);
    int i;
    for (i = 0; r && i < 40; i++) if (cs_smu_read(root, r) && r->state == COS_FAILED) x->bad++;
    free(r);
    return NULL;
}
/* walk the log: 0 = every smu_args line is followed directly by an rsmu_cmd line (the fake's "(order)" lines skipped) */
static int order_bad(int *cmds)
{
    char *l = slurp(logf_), *line, *sv = NULL;
    int pending = 0, bad = 0;
    *cmds = 0;
    for (line = strtok_r(l, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        if (strstr(line, "\t(order)\t")) continue;
        if (strstr(line, "smu_args\targ0 ")) { if (pending) bad++; pending = 1; }
        else if (strstr(line, "rsmu_cmd\t0x")) { if (!pending) bad++; pending = 0; (*cmds)++; }
    }
    free(l);
    return bad + pending;
}
static void *ctl_two(void *p) { (void)p; drv_args(0x00200000u); return NULL; }
static void t_smu_mutex_lim(void)
{
    pthread_t a, b;
    mt_t xa = { 0 }, xb = { 0 };
    int cmds = 0;
    printf("== t_smu_mutex_lim: 200 limit sets beside CO reads, two threads\n");
    raphael8("limmutex");
    cs_smu_writes_enable();
    drv_args(0x00100000u);   /* the control: another thread's smu_args write before this thread's command */
    if (!pthread_create(&a, NULL, ctl_two, NULL)) pthread_join(a, NULL);
    drv_cmd("rsmu_cmd", 0xD5u);
    CHECK(order_bad(&cmds) >= 1, "control: this test's own order check sees a foreign smu_args write between a thread's smu_args and its command");
    raphael8("limmutex2");
    cs_smu_writes_enable();
    setenv("FAKE_SYSFS_FAULT", "smu-args-pause-ms:1", 1);
    if (pthread_create(&a, NULL, co_reads, &xa)) { CHECK(0, "thread A"); return; }
    if (pthread_create(&b, NULL, lim_sets, &xb)) { pthread_join(a, NULL); CHECK(0, "thread B"); return; }
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    unsetenv("FAKE_SYSFS_FAULT");
    CHECK(xa.bad == 0 && xb.bad == 0, "40 CO reads (8 cores each) and 200 limit sets ran with no file error and no refusal");
    CHECK(log_count("\tstatus 0x01 set ppt ") == LIM_N, "  ... 200 limit set lines");
    CHECK(order_bad(&cmds) == 0 && cmds > LIM_N, "  ... every command's smu_args write was followed directly by its own rsmu_cmd write: no foreign write inside any window");
    CHECK(log_count("FORBIDDEN") == 0, "  ... nothing FORBIDDEN");
}

typedef struct { const char *name; void (*fn)(void); } d_test;
static const d_test D_TESTS[] = {
    { "t_lim_arg_raphael", t_lim_arg_raphael }, { "t_lim_rules", t_lim_rules }, { "t_lim_set_logged", t_lim_set_logged }, { "t_lim_not_sent", t_lim_not_sent },
    { "t_lim_not_raphael", t_lim_not_raphael }, { "t_lim_busy", t_lim_busy }, { "t_lim_faults", t_lim_faults },
    { "t_lim_foreign_args", t_lim_foreign_args }, { "t_nets_runtime", t_nets_runtime }, { "t_lim_whitelist", t_lim_whitelist }, { "t_never_list_disjoint", t_never_list_disjoint },
    { "t_smu_mutex_lim", t_smu_mutex_lim },
};

int main(int argc, char **argv)
{
    const char *pre = getenv("LD_PRELOAD"), *only = NULL, *copy = NULL;
    size_t i;
    int ran = 0, a;
    for (a = 1; a + 1 < argc; a += 2) {
        if (!strcmp(argv[a], "--only")) only = argv[a + 1];
        else if (!strcmp(argv[a], "--copy-log")) copy = argv[a + 1];
    }
    if (!pre || !strstr(pre, "fake-sysfs.so")) { printf("usage: LD_PRELOAD=dist/test/fake-sysfs.so %s [--only NAME] [--copy-log PATH]\n", "cpw-limits-unit"); return 2; }
    snprintf(base, sizeof base, "%s/srs-cw.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    snprintf(logf_, sizeof logf_, "%s/writes.log", base);
    snprintf(offroot, sizeof offroot, "%s/shim-off", base);
    snprintf(root, sizeof root, "%s", offroot);
    setenv("SRS_TESTING", "1", 1);
    shim(1);
    setenv("FAKE_SYSFS_LOG", logf_, 1);
    unsetenv("FAKE_SYSFS_FAULT");
    for (i = 0; i < sizeof D_TESTS / sizeof D_TESTS[0]; i++)
        if (!only || !strcmp(only, D_TESTS[i].name)) { D_TESTS[i].fn(); ran++; }
    CHECK(ran > 0, "at least one test ran (a wrong --only name runs none)");
    if (copy) {   /* the never-list script reads the made-up SMU log of the test it asked for (copied in C: no child process) */
        FILE *in = fopen(logf_, "rb"), *out = fopen(copy, "wb");
        char buf[4096];
        size_t k;
        if (in && out) while ((k = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, k, out);
        else CHECK(0, "the log could not be copied");
        if (in) fclose(in);
        if (out) fclose(out);
    }
    log_reset();
    CHECK(!blocked, "the shim never saw an open of the real driver");
    {
        char cmd[300];
        snprintf(cmd, sizeof cmd, "rm -rf -- '%s'", base);
        if (system(cmd)) { /* best effort */ }
    }
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
