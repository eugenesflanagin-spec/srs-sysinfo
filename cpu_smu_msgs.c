/* cpu_smu_msgs.c - the SMU message tables and the never-list (see cpu_smu_msgs.h). Data and plain checks only: no file is
 * opened here, so the made-up SMU of the tests (tests/fake_sysfs.c) compiles this same file.
 *
 * Facts only, from public sources (no code copied; credited in CREDITS.md):
 *   - RSMU 0xD5 GetDldoPsmMargin (read one core's CO) on Zen 4 Raphael: ZenStates-Core (irusanov/ZenStates-Core, GPL-3.0)
 *     Hardware/Smu/Settings/Zen4Settings.cs; ZenSMU (brauliobo/zensmu, MIT) hw/profiles/mod.rs zen4_desktop. Checked on a
 *     Ryzen 7 7800X3D (2026-12-05): -25 read while -25 was applied, -10 after the BIOS was set to -10 (SRS 3.2).
 *   - RSMU 0x06 SetDldoPsmMargin (set one core's CO) on Zen 4 Raphael: ZenStates-Core Zen4Settings.cs
 *     "Rsmu.SMU_MSG_SetDldoPsmMargin = 0x6" (869b7e8), Cpu.cs MakeCoreMask and Utils.cs MakePsmMarginArg; its commit
 *     1df927e (2022-11-01) "the range is different on Raphael, -40 is successfully set" is the author's one piece of
 *     evidence of an RSMU 0x06 set on Raphael. History, corrected (research-set-co-verify.md Q4): ZenStates-Core sent
 *     RSMU 0x06 on Raphael 2022-09..2022-11 and 2024-03..2026-05, MP1 0x35 in 2022-11..2024-03 (inherited from Zen 3,
 *     then zeroed as "untested") and again since 2c957d7 (2026-05, no reason given). ZenSMU zen4_desktop sends RSMU 0x06
 *     first (rsmu_then_mp1(0x06, 0x35), e5ebbd4) and its log on a Ryzen 7 7800X3D (2026-12-04/05) shows core 3 at -25
 *     as 0x0030FFE7. UXTU (c6fa182) and RyzenAdj (44438e1, Dragon Range) use RSMU 0x06 too. Checked by SRS on a real
 *     CPU (Ryzen 7 7800X3D): one core one step toward 0 and back on 2026-12-08 (Task 16 Stage A), then the 4.0 CPU-write checks.
 *   - The argument: (ccd << 28) | (core_in_ccd << 20) | (co & 0xFFFF), core_in_ccd 0..7, args 1-5 = 0; bits 27:24 (the CCX, 0 on
 *     Zen 4), 23 and 19:16 are 0 (UXTU sets 19:16 for a negative value; ZenStates-Core, ZenSMU and the log do not).
 *   - The never-list: research-set-co-verify.md Q3 (ZenStates-Core Zen4Settings.cs at 869b7e8; ZenStates-Core issue
 *     #14: on a Ryzen 7 7800X3D an unsupported command set PPT to 0 and restarted the PC; "HSMP mailbox is now gone for
 *     the AM5 SKUs").
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_smu_msgs.h"

#include <stdint.h>
#include <stdio.h>

/* 0xD5: a bare mask - the CCD (bit 28: CCD 0 or 1, all a desktop Raphael has) and the core's slot (22:20); every other
   bit 0 */
static int arg_ok_get_co(const void *row, unsigned arg0, char *why, size_t n)
{
    (void)row;
    if (arg0 & 0xEF8FFFFFu) {
        snprintf(why, n, "argument 0x%08X for message 0x%02X is not a bare core mask (bits 31:29, 27:23 and 19:0 must be 0)", arg0, CS_MSG_GET_CO);
        return 0;
    }
    return 1;
}

/* 0x06: the core's slot (22:20) and the CO's low 16 bits; bits 31:23 (a set goes to CCD 0 only: SRS writes on one-CCD
   parts) and 19:16 must be 0; the CO in the row's range */
static int arg_ok_set_co(const void *row, unsigned arg0, char *why, size_t n)
{
    const cs_msg_row *r = row;
    int co = (int)(int16_t)(uint16_t)(arg0 & 0xFFFFu);
    if (arg0 & 0xFF8F0000u) {
        snprintf(why, n, "argument 0x%08X for message 0x%02X has bits 31:23 or 19:16 set (only a CCD 0 core slot and a 16-bit CO may be)", arg0, CS_MSG_SET_CO);
        return 0;
    }
    if (co < r->lo || co > r->hi) {
        snprintf(why, n, "argument 0x%08X for message 0x%02X carries CO %d, outside %d..%d", arg0, CS_MSG_SET_CO, co, r->lo, r->hi);
        return 0;
    }
    return 1;
}

/* the CO range: CS_CO_MIN .. CS_CO_MAX of cpu_smu.h (-50 .. 50, Zen 4); written out so this file needs no other header */
const cs_msg_row cs_co_msgs[] = {
    { 20, CS_W_GET_CO, CS_MSG_GET_CO, "CO", -50, 50, "ZenStates-Core Zen4Settings.cs GetDldoPsmMargin = 0xD5; ZenSMU zen4_desktop", arg_ok_get_co, NULL },
    { 20, CS_W_SET_CO, CS_MSG_SET_CO, "CO", -50, 0, "ZenStates-Core Zen4Settings.cs SetDldoPsmMargin = 0x6 (869b7e8, 1df927e); ZenSMU zen4_desktop (e5ebbd4)", arg_ok_set_co,
      NULL /* no extra gate: the built-in CO gate of cs_ops always runs */ },
    /* (0x06's hi is 0: a CO write is CS_CO_MIN..0, as the central rule below; the read row keeps -50..50) */
};
const size_t cs_co_nmsgs = sizeof cs_co_msgs / sizeof cs_co_msgs[0];

/* the central list (see cpu_smu_msgs.h): A's two messages. Chain D appends its own CS_K_WRITE rows here */
/* (fix round 3) each with its central argument rule:
     0xD5: a bare mask - the CCD in bits 31:28, the core's slot (0..7) in 22:20, nothing else;
     0x06: the same mask plus the CO as an int16 in bits 15:0, CS_CO_MIN (-50) .. 0 - a search and its return never write
           a positive CO (a core whose BIOS value is positive is skipped, never written); every other bit 0.
   (fix round 4) The masks allow only what a supported part can have - this is the second layer; the first is the live
   layout (the CO write gate and cs_smu_send's target rule, both CS_T_CORE_MASK here):
     0xD5: CCD 0 or 1 (bit 28) - a desktop Raphael has at most two CCDs, so bits 31:29 are never valid;
     0x06: CCD 0 only (no CCD bit at all) - SRS writes CO only on a one-CCD part, whose CCD is CCD 0. If two-CCD parts
           are ever written, this mask, A's row check above and the CO write gate change together */
const cs_op_class cs_ops[] = {
    { 20, CS_MSG_GET_CO, CS_W_GET_CO, CS_K_READ, CS_G_NONE, CS_V_MASK_ONLY, 0, 0, 0x10700000u, CS_T_CORE_MASK },
    { 20, CS_MSG_SET_CO, CS_W_SET_CO, CS_K_WRITE, CS_G_CO, CS_V_INT16_LOW, -50, 0, 0x0070FFFFu, CS_T_CORE_MASK },
    /* ==== chain D: the four PBO limit sets (Raphael; ranges as D's table cs_lim_msgs in cpu_smu.c: PPT / TDC / EDC in mW / mA,
       10 W / 10 A up to 1000 W / 1000 A; Tctl in plain degrees C, 30..115). Each has a real rule (mask, value type, whole-CPU
       target), the limit gate, and is a write ==== */
    { 20, CS_MSG_SET_PPT, CS_W_SET_PPT, CS_K_WRITE, CS_G_LIM, CS_V_WHOLE, 10000, 1000000, 0x000FFFFFu, CS_T_WHOLE_CPU },
    { 20, CS_MSG_SET_TDC, CS_W_SET_TDC, CS_K_WRITE, CS_G_LIM, CS_V_WHOLE, 10000, 1000000, 0x000FFFFFu, CS_T_WHOLE_CPU },
    { 20, CS_MSG_SET_EDC, CS_W_SET_EDC, CS_K_WRITE, CS_G_LIM, CS_V_WHOLE, 10000, 1000000, 0x000FFFFFu, CS_T_WHOLE_CPU },
    { 20, CS_MSG_SET_TCTL, CS_W_SET_TCTL, CS_K_WRITE, CS_G_LIM, CS_V_WHOLE, 30, 115, 0x0000007Fu, CS_T_WHOLE_CPU },
};
const size_t cs_nops = sizeof cs_ops / sizeof cs_ops[0];

int cs_op_arg_ok(const cs_op_class *c, unsigned arg0, char *why, size_t n)
{
    int v;
    if (!c || !c->mask || c->vtype == CS_V_NONE) {
        snprintf(why, n, "SMU message 0x%02X has no argument rule in the central list: not sent", c ? c->opcode : 0u);
        return 0;
    }
    if (c->target != CS_T_WHOLE_CPU && c->target != CS_T_CORE_MASK) {   /* (fix round 4) fail closed, as for no mask */
        snprintf(why, n, "SMU message 0x%02X has no target rule in the central list: not sent", c->opcode);
        return 0;
    }
    if (arg0 & ~c->mask) {
        snprintf(why, n, "argument 0x%08X for message 0x%02X has bits set outside 0x%08X (the central rule): not sent", arg0, c->opcode, c->mask);
        return 0;
    }
    if (c->vtype == CS_V_MASK_ONLY) return 1;
    v = c->vtype == CS_V_INT16_LOW ? (int)(int16_t)(uint16_t)(arg0 & 0xFFFFu) : (int)arg0;
    if (c->vtype != CS_V_INT16_LOW && c->vtype != CS_V_WHOLE) {
        snprintf(why, n, "SMU message 0x%02X has an unknown argument rule: not sent", c->opcode);
        return 0;
    }
    if (v < c->lo || v > c->hi) {
        snprintf(why, n, "argument 0x%08X for message 0x%02X carries %d, outside %d..%d (the central rule): not sent", arg0, c->opcode, v, c->lo, c->hi);
        return 0;
    }
    return 1;
}

const cs_op_class *cs_op_find(int codename, unsigned opcode)
{
    size_t i;
    for (i = 0; i < cs_nops; i++) if (cs_ops[i].codename == codename && cs_ops[i].opcode == opcode) return &cs_ops[i];
    return NULL;
}

const cs_never_row cs_never[] = {
    { CS_MB_RSMU, 0x07u, "all-core CO set (SetAllDldoPsmMargin)" },
    { CS_MB_RSMU, 0x5Bu, "PBO scalar" },
    { CS_MB_RSMU, 0x5Du, "overclock mode on" },
    { CS_MB_RSMU, 0x5Eu, "overclock mode off" },
    { CS_MB_RSMU, 0x5Fu, "all-core overclock frequency" },
    { CS_MB_RSMU, 0x60u, "per-core overclock frequency" },
    { CS_MB_RSMU, 0x61u, "overclock voltage" },
    { CS_MB_RSMU, 0xA6u, "Curve Shaper set" },
    { CS_MB_RSMU, 0xA7u, "iGPU CO set" },
    { CS_MB_MP1, CS_ANY, "any MP1 message (0x36 = all-core CO set)" },
    { CS_MB_HSMP, CS_ANY, "any HSMP message (ZenStates-Core issue #14)" },
    /* chain D rows, after A's: */
    { CS_MB_RSMU, 0xCBu, "slow PPT limit (SetSlowLimit; 4.0 CPU writes, ZenStates-Core Zen4Settings.cs:17@869b7e8)" },
    { CS_MB_RSMU, 0x70u, "Fmax / boost override (SetBoostLimitFrequencyAllCores; 4.0 CPU writes, ZenStates-Core Zen4Settings.cs:33@869b7e8)" },
};
const size_t cs_nnever = sizeof cs_never / sizeof cs_never[0];

const char *cs_never_what(int mailbox, unsigned opcode)
{
    size_t i;
    for (i = 0; i < cs_nnever; i++)
        if (cs_never[i].mailbox == mailbox && (cs_never[i].opcode == CS_ANY || cs_never[i].opcode == opcode)) return cs_never[i].what;
    return NULL;
}

int cs_never_hit(int mailbox, unsigned opcode) { return cs_never_what(mailbox, opcode) != NULL; }

const cs_msg_row *cs_msg_find(const cs_msg_row *tab, size_t ntab, int codename, unsigned opcode)
{
    size_t i;
    for (i = 0; tab && i < ntab; i++) if (tab[i].codename == codename && tab[i].opcode == opcode) return &tab[i];
    return NULL;
}

int cs_msg_arg_ok(const cs_msg_row *row, unsigned arg0, char *why, size_t n)
{
    int v = (int)arg0;
    if (!row) { snprintf(why, n, "no message row"); return 0; }
    if (row->arg_ok) return row->arg_ok(row, arg0, why, n);
    if (v < row->lo || v > row->hi) {   /* the generic check: arg0 is the value itself, so no other bit may be set */
        snprintf(why, n, "argument 0x%08X for message 0x%02X is outside %d..%d", arg0, row->opcode, row->lo, row->hi);
        return 0;
    }
    return 1;
}
