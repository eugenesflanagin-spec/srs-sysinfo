/* cpu_hwread.c - the allow-lists of the CPU hardware reads (SRS 4.0 "see everything", chain C, tasks 9 and 10). See cpu_hwread.h.
 *
 * Linked into srs-burnerd (the service enforces them: it reads ONLY these offsets) and into SRS (the client shows them). No
 * I/O, no allocation. Sources (facts only, no code copied): the research note's section 7 table, which lists ZenStates-Core
 * Dictionaries/DDR5Dictionary.cs@869b7e8 (irusanov/ZenStates-Core, GPL-3.0) field names per register, and Linux
 * drivers/edac/amd64_edac.h:255-265 (UMCCH_* offsets relative to the UMC base 0x50000). The family gate is srs-root.sh's
 * (family 19h models 60h-7Fh, 1Ah models 40h-4Fh: the register map SRS checked).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_hwread.h"

#include <stddef.h>

/* C1-5: the only UMC offsets SRS ever reads. Sorted, each once. name: the Linux EDAC name where it has one (UMCCH_*), else a
   plain label; fields: ZenStates-Core's field names ("" = it names none) */
static const chr_umc_reg umc_named[] = {
    { 0x50000, "UMCCH_BASE_ADDR",            "" },   /* address map (chip select 0 base): not an error address */
    { 0x50010, "UMCCH_BASE_ADDR_SEC",        "" },
    { 0x50020, "UMCCH_ADDR_MASK",            "" },
    { 0x50028, "UMCCH_ADDR_MASK_SEC",        "" },
    { 0x50030, "UMCCH_ADDR_MASK_SEC_DDR5",   "" },
    { 0x50050, "Bank group swap 0",          "BGS0" },
    { 0x50058, "Bank group swap 1",          "BGS1" },
    { 0x50080, "UMCCH_DIMM_CFG",             "" },
    { 0x50090, "UMCCH_DIMM_CFG_DDR5",        "" },
    { 0x500D0, "Bank group swap (alternate) 0", "BGSAlt0" },
    { 0x500D4, "Bank group swap (alternate) 1", "BGSAlt1" },
    { 0x50100, "UMCCH_UMC_CFG",              "DimmEccEn BurstCtrl BurstLength" },
    { 0x50104, "UMCCH_SDP_CTRL",             "" },
    { 0x5012C, "Power down",                 "AggrPwrDownEn PowerDownMode PowerDown" },
    { 0x50130, "Thermal throttle (ODTS)",    "OdtsIncRefEn OdtsEn ForcePwrDownThrotEn OdtsCmdThrotEn I2CThermEvent OdtsCmdThrotCyc RollWindowDepth" },
    { 0x5014C, "UMCCH_ECC_CTRL",             "" },
    { 0x50198, "Burst gaps",                 "WrBrstGap WrPhChk RdBrstGap" },
    { 0x50200, "Memory clock ratio and mode", "UclkGtFclk WckRatioMode GDM Cmd2T BankGroupEn Ratio" },
    { 0x50204, "Timings: CL, RAS, RCD",      "RCDWR RCDRD RAS CL" },
    { 0x50208, "Timings: RC, RP",            "RPpb RP RCpb RC" },
    { 0x5020C, "Timings: RRD, RTP",          "RTP RRDL RRDS" },
    { 0x50210, "Timing: FAW",                "FAW" },
    { 0x50214, "Timings: WTR, CWL",          "WTRL WTRS CWL" },
    { 0x50218, "Timing: WR",                 "WR" },
    { 0x5021C, "Timings: TRCPAGE, PPD",      "TRCPAGE PPD" },
    { 0x50220, "Turnarounds: read to read",  "RDRDBan RDRDSCL RDRDSC RDRDSD RDRDDD" },
    { 0x50224, "Turnarounds: write to write", "WRWRBan WRWRSCL WRWRSC WRWRSD WRWRDD" },
    { 0x50228, "Turnarounds: read and write", "MW RDWR WRRD" },
    { 0x5022C, "ZQ calibration",             "ShortInit ZqcsInterval TzqOperCal Tzqcs" },
    { 0x50230, "Refresh interval",           "OdtsReadInterval REFI" },
    { 0x50234, "Mode register timings",      "MODPDA MRDPDA MOD MRD" },
    { 0x50238, "DLL lock, self-refresh exit", "DLLK XS" },
    { 0x5023C, "Rank busy and alert delays", "RankBusyDly CmdParLatency AlertParDly AlertCrcDly" },
    { 0x50240, "Mode register read / write", "MRRI MRR MRW CtrlSwitchClks" },
    { 0x50244, "Power-down delays",          "AggrPwrDownDly CSH PwrDownDly PD" },
    { 0x50248, "Self-refresh timings",       "SRX2SRX STAB" },
    { 0x5024C, "Alert pulses",               "AlertCrcPulse AlertParPulse" },
    { 0x50250, "Refresh stagger",            "STAG STAGsb" },
    { 0x50254, "Clock enable, power-down exit", "CKE CPDED CACSH XP" },
    { 0x50258, "PHY latencies",              "PARINL PHYWRD PHYRDL PHYWRL RDDATAEN" },
    { 0x5025C, "Low-power delays",           "LpExitDly LpDly" },
    { 0x50260, "Refresh cycle time",         "RFC RFC2" },
    { 0x50278, "Data path bypass and sync (master)", "CombinationalBypass ReadLookAhead ReadSync WriteLookAhead WriteSync" },
    { 0x5027C, "Data path bypass and sync (slave)",  "CombinationalBypass ReadLookAhead ReadSync WriteLookAhead WriteSync" },
    { 0x50284, "Channel delays",             "RxDatChnDlyMode TxDatChnDlyMode TxCtrlChnDlyMode RxData TxData CtrlLine" },
    { 0x50288, "PHY update delays",          "PHYUPD_CmdDly PHYUPD_WrDatDly PHYUPD_resp" },
    { 0x5028C, "Write MPR, command stage",   "WRMPR CmdStgCnt RcvrWait" },
    { 0x50294, "WCK enable",                 "WCK_en_fs WCK_en_rd WCK_en_wr" },
    { 0x50298, "WCK disable and toggle",     "WCK_dis WCK_toggle_post WCK_toggle" },
    { 0x5029C, "WCK toggle read / write",    "WCK_toggle_rd WCK_toggle_wr" },
    { 0x502A0, "DRAM clock enable / disable", "DRAM_clk_enable DRAM_clk_disable" },
    { 0x502A4, "Pre- and postambles",        "WRPOST WRPRE RDPOST RDPRE" },
    { 0x502A8, "ECS",                        "ECSc" },
    { 0x502C0, "Same-bank refresh",          "REFSBRD RFCsb" },
    { 0x502E0, "Write to read, same bank group", "CcdlWr2RawReg CcdlWr2Raw" },
    { 0x50DF0, "Highest memory rate",        "DdrMaxRate" },
    { 0x50DF4, "UMCCH_UMC_CAP_HI",           "DdrMaxRateEnf" },
};
#define NUMC ((int)(sizeof umc_named / sizeof umc_named[0]))
typedef char chr_umc_fits[NUMC <= CHR_UMC_MAX ? 1 : -1];   /* the list fits the answer's arrays */

const chr_umc_reg *chr_umc_named(int *n)
{
    if (n) *n = NUMC;
    return umc_named;
}

const chr_umc_reg *chr_umc_reg_of(unsigned off)
{
    int i;
    for (i = 0; i < NUMC; i++) if (umc_named[i].off == off) return &umc_named[i];
    return NULL;
}

int chr_umc_off_ok(unsigned off) { return chr_umc_reg_of(off) != NULL; }

int chr_umc_family_ok(int family, int model, int *nch)
{
    int ok = (family == 0x19 && model >= 0x60 && model <= 0x7F) || (family == 0x1A && model >= 0x40 && model <= 0x4F);
    if (nch) *nch = ok ? 2 : 0;
    return ok;
}

unsigned chr_umc_addr(int ch, unsigned off) { return ((unsigned)ch << 20) | off; }

/* ------------------------------------------------------------------ task 10: the MSR allow-list (ruling C1-3: named MSRs only)
   Names from Linux v7.4-rc5 arch/x86/include/asm/msr-index.h and mce.h (research note section 4; facts only, no code). Two rows
   have no kernel name and keep the names SRS's srs-root.sh already uses: 0xC0010061 (PStateCurLim in AMD's PPR 56713) and
   0xC0010293 (HW_PSTATE_STATUS). The SMCA register names follow mce.h's MSR_AMD64_SMCA_MCx_* (bank number after "MCA"). */
static const chr_msr_range msr_list[] = {
    { 0x00000010, 0x00000010, "TSC",                  "time-stamp counter (counts at the base clock since start-up)" },
    { 0x0000008B, 0x0000008B, "PATCH_LEVEL",          "the microcode revision loaded" },
    { 0x000000E7, 0x000000E7, "MPERF",                "clock counter at the nominal clock" },
    { 0x000000E8, 0x000000E8, "APERF",                "clock counter at the real clock (APERF / MPERF = average clock against nominal)" },
    { 0x00000179, 0x00000179, "MCG_CAP",              "machine-check capabilities: how many banks" },
    { 0x0000017A, 0x0000017A, "MCG_STATUS",           "machine-check state right now" },
    { 0xC0000080, 0xC0000080, "EFER",                 "extended features in use: long mode, no-execute, AMD-V (SVM)" },
    { 0xC0010010, 0xC0010010, "SYSCFG",               "system configuration switches (memory encryption, top-of-memory use)" },
    { 0xC0010015, 0xC0010015, "HWCR",                 "hardware configuration: boost (CPB) disable bit and other switches" },
    { 0xC0010061, 0xC0010061, "PSTATE_CURRENT_LIMIT", "the highest and lowest P-state the CPU may use right now" },
    { 0xC0010062, 0xC0010062, "PSTATE_CONTROL",       "the P-state asked for (legacy P-states)" },
    { 0xC0010063, 0xC0010063, "PSTATE_STATUS",        "the P-state in effect (legacy P-states)" },
    { 0xC0010064, 0xC0010064, "PSTATE_DEF_0",         "P-state 0 definition: frequency and voltage ID" },
    { 0xC0010065, 0xC0010065, "PSTATE_DEF_1",         "P-state 1 definition" },
    { 0xC0010066, 0xC0010066, "PSTATE_DEF_2",         "P-state 2 definition" },
    { 0xC0010067, 0xC0010067, "PSTATE_DEF_3",         "P-state 3 definition" },
    { 0xC0010068, 0xC0010068, "PSTATE_DEF_4",         "P-state 4 definition" },
    { 0xC0010069, 0xC0010069, "PSTATE_DEF_5",         "P-state 5 definition" },
    { 0xC001006A, 0xC001006A, "PSTATE_DEF_6",         "P-state 6 definition" },
    { 0xC001006B, 0xC001006B, "PSTATE_DEF_7",         "P-state 7 definition" },
    { 0xC0010293, 0xC0010293, "HW_PSTATE_STATUS",     "the hardware P-state in effect" },
    { 0xC00102B0, 0xC00102B0, "CPPC_CAP1",            "CPPC performance levels: highest, nominal, lowest non-linear, lowest" },
    { 0xC00102B1, 0xC00102B1, "CPPC_ENABLE",          "CPPC switched on" },
    { 0xC00102B2, 0xC00102B2, "CPPC_CAP2",            "CPPC capabilities, second register" },
    { 0xC00102B3, 0xC00102B3, "CPPC_REQUEST",         "the performance range the OS asks for (max, min, desired, EPP)" },
    { 0xC0011020, 0xC0011020, "LS_CFG",               "core configuration: load / store unit" },
    { 0xC0011021, 0xC0011021, "IC_CFG",               "core configuration: instruction cache" },
    { 0xC0011022, 0xC0011022, "DC_CFG",               "core configuration: data cache" },
    { 0xC0011023, 0xC0011023, "TW_CFG",               "core configuration: table walker" },
    { 0xC0011027, 0xC0011027, "DR0_ADDR_MASK",        "breakpoint 0 address mask (a bit mask, not an address)" },
    { 0xC0011028, 0xC0011028, "FP_CFG",               "core configuration: floating point" },
    { 0xC0011029, 0xC0011029, "DE_CFG",               "core configuration: decode (LFENCE serializing and other switches)" },
    { 0xC001102A, 0xC001102A, "BU_CFG2",              "core configuration: bus unit" },
    { 0xC001102C, 0xC001102C, "EX_CFG",               "core configuration: execution unit" },
    { 0xC001102E, 0xC001102E, "BP_CFG",               "core configuration: branch prediction" },
    /* the range: only its named registers (smca_reg below) */
    { 0xC0002000, 0xC00021FF, "MCAn_*",               "SMCA machine-check banks 0 .. 31 (CTL, STATUS, MISC0-4, CONFIG, IPID, SYND, SYND1-2, DESTAT; never ADDR or DEADDR)" },
};
#define NMSR ((int)(sizeof msr_list / sizeof msr_list[0]))
typedef char chr_msr_named_fits[NMSR == CHR_MSR_NAMED + 1 ? 1 : -1];   /* the named rows, then one range */

/* SMCA register names, bank n = 0 .. 31: "MCA<n>_<reg>" (NULL = +2 ADDR, +7 unnamed, +9 DEADDR: never read). A compile-time
   table (no buffer filled at run time: the service answers from several threads) */
#define SMCA_BANK(n) { "MCA" #n "_CTL", "MCA" #n "_STATUS", NULL, "MCA" #n "_MISC0", "MCA" #n "_CONFIG", "MCA" #n "_IPID", "MCA" #n "_SYND", NULL, \
                       "MCA" #n "_DESTAT", NULL, "MCA" #n "_MISC1", "MCA" #n "_MISC2", "MCA" #n "_MISC3", "MCA" #n "_MISC4", "MCA" #n "_SYND1", "MCA" #n "_SYND2" }
static const char *const smca_reg[32][16] = {
    SMCA_BANK(0), SMCA_BANK(1), SMCA_BANK(2), SMCA_BANK(3), SMCA_BANK(4), SMCA_BANK(5), SMCA_BANK(6), SMCA_BANK(7),
    SMCA_BANK(8), SMCA_BANK(9), SMCA_BANK(10), SMCA_BANK(11), SMCA_BANK(12), SMCA_BANK(13), SMCA_BANK(14), SMCA_BANK(15),
    SMCA_BANK(16), SMCA_BANK(17), SMCA_BANK(18), SMCA_BANK(19), SMCA_BANK(20), SMCA_BANK(21), SMCA_BANK(22), SMCA_BANK(23),
    SMCA_BANK(24), SMCA_BANK(25), SMCA_BANK(26), SMCA_BANK(27), SMCA_BANK(28), SMCA_BANK(29), SMCA_BANK(30), SMCA_BANK(31),
};
#undef SMCA_BANK

/* denied by name: never read, even if a row or range ever grew over them */
static const struct { unsigned lo, hi; } msr_denied[] = {
    { 0xC0010299, 0xC001029B },   /* RAPL: POWER_UNIT, CORE_ENERGY_STATUS, PKG_ENERGY_STATUS (PLATYPUS, contract AM-5, binding) */
    { 0x0000001B, 0x0000001B },   /* APIC_BASE: the local APIC's physical base address */
    { 0x00000174, 0x00000176 },   /* SYSENTER_CS / ESP / EIP: kernel addresses */
    { 0x000001D9, 0x000001D9 },   /* DEBUGCTL */
    { 0x000001DB, 0x000001DE },   /* LBR from / to IP: kernel addresses */
    { 0x000006A0, 0x000006A8 },   /* CET: U_CET, S_CET, PL0-3_SSP, INT_SSP_TAB */
    { 0xC0000081, 0xC0000084 },   /* STAR, LSTAR, CSTAR, SF_MASK: kernel entry points */
    { 0xC0000100, 0xC0000103 },   /* FS_BASE, GS_BASE, KERNEL_GS_BASE, TSC_AUX */
    { 0xC0010000, 0xC0010007 },   /* K7 performance counters */
    { 0xC001001A, 0xC001001A },   /* TOP_MEM: a physical address */
    { 0xC001001D, 0xC001001D },   /* TOP_MEM2 */
    { 0xC0010058, 0xC0010058 },   /* MMIO_CONF_BASE */
    { 0xC0010112, 0xC0010113 },   /* TSEG address and mask */
    { 0xC0010117, 0xC0010117 },   /* VM_HSAVE_PA */
    { 0xC0010130, 0xC0010130 },   /* SEV_ES_GHCB */
    { 0xC0010132, 0xC0010133 },   /* RMP base and end */
    { 0xC0010200, 0xC001020F },   /* F15h performance counters (the block) */
    { 0xC0010300, 0xC00103FF },   /* LBRv2 (SAMP_BR_FROM ...): kernel addresses */
    { 0xC0011030, 0xC001103F },   /* IBS: linear and physical addresses (right after the core-configuration MSRs) */
};

int chr_msr_denied(unsigned msr)
{
    size_t i;
    if (msr >= 0xC0002000u && msr <= 0xC00021FFu && ((msr & 0xF) == 0x2 || (msr & 0xF) == 0x9)) return 1;   /* MCA_ADDR, MCA_DEADDR */
    for (i = 0; i < sizeof msr_denied / sizeof msr_denied[0]; i++) if (msr >= msr_denied[i].lo && msr <= msr_denied[i].hi) return 1;
    return 0;
}

const chr_msr_range *chr_msr_list(int *n)
{
    if (n) *n = NMSR;
    return msr_list;
}

const char *chr_msr_name(unsigned msr)
{
    int i;
    if (msr >= 0xC0002000u && msr <= 0xC00021FFu) return smca_reg[(msr - 0xC0002000u) >> 4][msr & 0xF];
    for (i = 0; i < CHR_MSR_NAMED; i++) if (msr_list[i].lo == msr) return msr_list[i].name;
    return NULL;
}

int chr_msr_allowed(unsigned msr) { return !chr_msr_denied(msr) && chr_msr_name(msr) != NULL; }
