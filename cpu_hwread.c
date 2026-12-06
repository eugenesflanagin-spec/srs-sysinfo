/* cpu_hwread.c - the allow-lists of the CPU hardware reads (SRS 4.0 "see everything", chain C, task 9). See cpu_hwread.h.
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
