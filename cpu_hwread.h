/* cpu_hwread.h - the CPU hardware reads that only SRS's GPU service (srs-burnerd, root) can make (SRS 4.0 "see everything",
 * chain C, tasks 9 - 11): the allow-lists the service enforces and the client asks for them, with their refusal map. READ ONLY.
 *
 * Two files, one header:
 *   cpu_hwread.c         the allow-lists, linked into srs-burnerd AND into SRS: the UMC (memory controller) registers SRS
 *                        may read (chr_umc_named: only offsets with a public name - ruling C1-5), the CPU family gate (the
 *                        same gate as srs-root.sh's UMC read) and the address of one register. No I/O.
 *   cpu_hwread_client.c  the client side (SRS only, never the service): asks srs-burnerd through gpu_tune.c's gtune_bd_send
 *                        and turns its answers or refusals into a chr_status sentence (gtune_cpu_co's refusal map, the same
 *                        words). It never names an address: umc_read takes a channel number, cpu_pm_read takes nothing.
 *
 * The UMC list (the project's research notes, gathered from public sources; not in the repository): every offset of its table (the
 * field names of ZenStates-Core's Dictionaries/DDR5Dictionary.cs, irusanov/ZenStates-Core, GPL-3.0; facts only, no code) and
 * the names of Linux's drivers/edac/amd64_edac.h (UMCCH_*). Read-to-clear is NOT CONFIRMED for the words between them, so no
 * unnamed word is ever read (no whole-range read). 0x50000 .. 0x50030 describe how system addresses map to the DIMMs (an
 * address map, not a captured error address); srs-root already reads them.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_HWREAD_H
#define SRS_CPU_HWREAD_H

#include <stddef.h>

#define CHR_UMC_LO 0x50000u
#define CHR_UMC_HI 0x50FFCu
#define CHR_UMC_MAX 96                 /* named offsets, at most */
#define CHR_UMC_MAXCH 16               /* the request's "channel" field: 0 .. 15 (the service then checks the family's count) */

typedef struct { unsigned off; const char *name, *fields; } chr_umc_reg;   /* fields: ZenStates-Core's field names ("" = none) */

/* C1-5: the only offsets ever read, sorted, each once, 4-aligned, inside CHR_UMC_LO .. CHR_UMC_HI; *n = how many */
const chr_umc_reg *chr_umc_named(int *n);
/* the named register at off (NULL = not named: never read) */
const chr_umc_reg *chr_umc_reg_of(unsigned off);
/* the UMC family gate (srs-root.sh's): family 19h models 60h-7Fh (Ryzen 7000), 1Ah models 40h-4Fh (Ryzen 9000) -> 1 and
   *nch = 2 (the channels the service offers on AM5; srs-root tries 0-3 and keeps what answers); anything else -> 0, *nch = 0.
   nch may be NULL. The vendor (AuthenticAMD) is checked by the caller */
int      chr_umc_family_ok(int family, int model, int *nch);
/* 1 = off is in chr_umc_named() */
int      chr_umc_off_ok(unsigned off);
/* the SMN address of one register of one channel: (ch << 20) | off */
unsigned chr_umc_addr(int ch, unsigned off);

/* ---- task 10: the MSR allow-list (msr_read; the service enforces it, the client only shows it) ----
 * Ruling C1-3: ONLY MSRs with a public name are read, even inside the two ranges. The named rows (CHR_MSR_NAMED, sorted): the
 * architectural TSC, PATCH_LEVEL, MPERF, APERF, MCG_CAP, MCG_STATUS, EFER; AMD's SYSCFG, HWCR, the P-state limit / control / status,
 * PSTATE_DEF_0..7, HW_PSTATE_STATUS, CPPC_CAP1 / ENABLE / CAP2 / REQUEST; and the named core-configuration MSRs of 0xC0011020 ..
 * 0xC001102F (LS_CFG .. BP_CFG; never the unnamed 24-26, 2B, 2D, 2F). Then one range: the 32 SMCA machine-check banks
 * 0xC0002000 + 0x10 n, of which only CTL +0, STATUS +1, MISC0 +3, CONFIG +4, IPID +5, SYND +6, DESTAT +8, MISC1-4 +A..+D,
 * SYND1 +E, SYND2 +F (never ADDR +2 or DEADDR +9: physical addresses; never the unnamed +7).
 * Denied by name, even if a range ever grew over them (chr_msr_denied): the RAPL energy MSRs 0xC0010299-0xC001029B (the rule
 * PLATYPUS, contract AM-5); every MSR that holds a kernel address (SYSENTER, DEBUGCTL, STAR/LSTAR/CSTAR/SF_MASK, FS/GS/KERNEL_GS
 * base, TSC_AUX, LBR, CET, LBRv2) or a physical address (APIC_BASE, MCA_ADDR / MCA_DEADDR of every bank, the IBS block
 * 0xC0011030-0xC001103F, TOP_MEM, MMIO_CONF_BASE, TSEG, VM_HSAVE_PA, SEV_ES_GHCB, RMP); the performance counters. Names: Linux
 * v7.4-rc5 arch/x86/include/asm/msr-index.h and mce.h (research note section 4; facts only). */
#define CHR_MSR_NAMED 35               /* the named rows: msr_read with no "msr" reads these (the named list) */
#define CHR_MSR_CPUS 256               /* /dev/cpu/0..255/msr: the descriptors systemd may hand over */
typedef struct { unsigned lo, hi; const char *name, *what; } chr_msr_range;   /* a named row: lo == hi */
/* the named rows first (sorted, each once), then the ranges; *n = how many in all */
const chr_msr_range *chr_msr_list(int *n);
/* 1 = msr has a public name (a named row, or a named register of a range) AND is not denied: the only MSRs ever read */
int  chr_msr_allowed(unsigned msr);
/* 1 = msr is on the denied list (RAPL, kernel or physical addresses, performance counters) */
int  chr_msr_denied(unsigned msr);
/* msr's name ("HWCR", "MCA3_STATUS", ...), NULL = it has none (never read). A denied MSR may still have a name here: allowed
   is chr_msr_allowed */
const char *chr_msr_name(unsigned msr);

/* ---- the client (cpu_hwread_client.c; SRS, never the service) ---- */
enum { CHR_OK, CHR_NOT_ASKED, CHR_NO_SERVICE, CHR_OLD_SERVICE, CHR_NOT_HERE, CHR_FAILED };
/* state: CHR_*; code: the service's refusal code ("busy", "not-here", "read-only", ...; "" = none); why: one plain sentence
   ("" when CHR_OK); age_ms: how old the service's answer is (0 = read for this ask; > 0 = its 1 s cache), -1 = none */
typedef struct { int state; char code[32]; char why[300]; int age_ms; } chr_status;
/* one channel's named registers, in chr_umc_named() order: ok[i] 1 = v[i] read (two reads agreed), 0 = it changed while
   being read (unstable: two reads disagreed three times). nch: the channels the service offers on this CPU */
typedef struct { int channel, n; unsigned off[CHR_UMC_MAX], v[CHR_UMC_MAX]; unsigned char ok[CHR_UMC_MAX]; int age_ms; int nch; } chr_umc;

/* every named register of one memory channel, through srs-burnerd's umc_read. 0 = out filled (st->state CHR_OK); -1 = st says
   why. Blocking: up to ~3.2 s (the service waits up to 2 s for srs-root's SMN lock); a window that polls (Task 13) calls it
   from a thread of its own */
int chr_umc_read(int channel, chr_umc *out, chr_status *st);
/* the same with the client's own deadline (ms). The [umc-regs] item renders on the GTK main thread, so it waits at most
   CHR_ITEM_WAIT_MS per channel (fix round 1): a service that is still waiting for srs-root's lock (or still starting) is then
   CHR_FAILED, code "timeout", "... try again in a few seconds" - the window is never frozen for seconds */
#define CHR_ITEM_WAIT_MS 500
int chr_umc_read_within(int channel, int wait_ms, chr_umc *out, chr_status *st);
/* the raw PM table through srs-burnerd's cpu_pm_read (the fallback when pm_table cannot be read as this user): *ver, t[0..*n-1]
   (at most max floats). 0 = read (st->age_ms: the service's cache, at most once a second per user); -1 = st says why */
int chr_pm_read(unsigned *ver, float *t, int max, int *n, chr_status *st);
/* 4.2.2: each NVMe drive's current power state through srs-burnerd's nvme_ps_read (protocol 1.10; the service sends the drive only
   Identify and Get Features, rate-limited to one fresh read per user per 5 s). rows[0..*n-1], at most max, in the service's order
   (nvme0, nvme1 ...). ctrl = "nvmeN"; ok 0 = the service could not read that drive (why: the service's short reason); ps = the current
   power state number; max_w = the drive's RATED maximum for that state in watts, -1 = the drive states none (never invented);
   nonop 1 = a non-operational state (the drive is sleeping), 0 = operational, -1 = not known (a state beyond NPSS). 0 = read
   (st->age_ms: the service's cache); -1 = st says why. An older service (1.9, "unknown method") is CHR_OLD_SERVICE, which a caller
   treats as "no answer", not as an error */
typedef struct { char ctrl[16]; int ok; int ps; double max_w; int nonop; char why[96]; } chr_nvme_ps;   /* why: ok 0's reason ("" = none) */
int chr_nvme_ps_read(chr_nvme_ps *rows, int max, int *n, long *age_ms, chr_status *st);
/* the one text of an NVMe power state (the Power Usage page and the report): "PS0, up to 8.0 W", "PS4, up to 0.0050 W (sleeping)",
   "PS2" when the drive states no maximum (max_w <= 0). Watts without losing what the drive stated: 1 W and up one decimal when that
   is exact, else two when exact, else four; under 1 W two decimals when exact, else four (judged with a 1e-6 tolerance) */
void chr_nvme_ps_fmt(int ps, double max_w, int nonop, char *out, size_t n);
/* a drive the service could not read: "n/a (<why>)", the reason cut at 60 characters with an ellipsis */
void chr_nvme_na_fmt(const char *why, char *out, size_t n);
/* 4.2.2 (R1): the report's [stornvme] / [secnvme] power-state row for controller ctrl ("nvme0"): 0 = out holds the text
   (chr_nvme_ps_fmt's, or "n/a (<why>)" for a drive the service could not read); -1 = no row (no answer: no service, an older one,
   a refusal, busy, test mode, or the answer does not name ctrl). The service is asked at most once per CHR_NVME_ITEM_MS for the
   whole process (every row of a report shares that answer), waiting at most wait_ms (the GTK main thread renders the items) */
#define CHR_NVME_ITEM_MS 5000
/* the items render on the GTK main thread: at most 1 s, as the [ec-live] item (CHR_EC_ITEM_WAIT_MS). A healthy drive answers in
   milliseconds. The service waits at most 0.7 s for the drives (BN_WAIT_MS) and answers the rest "still waiting for the drive's
   answer", so a slow or hung drive gets "n/a (still waiting ...)" and the healthy ones keep their rows; only a service that does
   not answer within 1 s at all (just starting, or stuck) gives no row */
#define CHR_NVME_ITEM_WAIT_MS 1000
int chr_nvme_ps_item(const char *ctrl, int wait_ms, char *out, size_t n);
/* task 10: one MSR on every CPU SRS's GPU service was handed a descriptor for. ok[i] 1 = v[i] read; 0 = "not readable" (the CPU
   lacks it: never shown as 0). cpu[i] = the CPU of slot i, ncpu slots */
typedef struct { unsigned msr; char name[40]; int ncpu; int cpu[CHR_MSR_CPUS]; unsigned long long v[CHR_MSR_CPUS]; unsigned char ok[CHR_MSR_CPUS]; } chr_msr;
/* msr_read: msr = one MSR of the allow-list (out[0], *n = 1), or 0 = the named list (out[0..*n-1], at most max rows; the service
   answers it whole when it fits its 256 KiB answer, else "too-long" and this asks one MSR at a time). 0 = read (st->state CHR_OK);
   -1 = st says why (an MSR outside the list is refused here without asking). ON DEMAND ONLY (ruling C1-7): every MSR read
   wakes its CPU (an IPI), so this is called only when the [msr-view] item is made or refreshed by the user - never from the
   Monitor, a check, a sampler or a timer. Blocking: up to about 3 s per request */
int chr_msr_read(unsigned msr, chr_msr *out, int max, int *n, chr_status *st);
/* the same with the client's own deadline per request (ms). The [msr-view] item renders on the GTK main thread, so it waits at
   most CHR_MSR_ITEM_WAIT_MS per request (Task 9's [umc-regs] rule): a slow (starting) service is then CHR_FAILED, code "timeout",
   "... try again in a few seconds". A read waits for no lock in the service, so an answer normally takes milliseconds */
#define CHR_MSR_ITEM_WAIT_MS 1000
int chr_msr_read_within(unsigned msr, int wait_ms, chr_msr *out, int max, int *n, chr_status *st);
/* ---- task 11: the embedded controller (EC), through srs-burnerd's ec_read (READ ONLY; SRS never writes the EC, not even the
   bank register 0xFF, which belongs to the board's own EC driver). The EC reader ec_sys is loaded by `pkexec srs-root --ec-sys load`
   (write_support=0) and unloaded again after use (owner answer Q6): srs-root marks what it loaded with CHR_EC_MARKER, and only then
   does SRS offer to unload it (CHR_EC_UNLOAD_LINE: the [ec-live] item, `sysreport-search cpu status`, the window's exit question) */
#define CHR_EC_MARKER "/run/srs-ec-sys.loaded"
#define CHR_EC_UNLOAD_LINE "SRS loaded the EC reader for this view. Unload it now: pkexec srs-root --ec-sys unload"
#define CHR_EC_LOAD_CMD "pkexec srs-root --ec-sys load"
#define CHR_EC_WARNING "ec_sys was loaded with writing allowed by another program or setting; SRS still only reads"
/* write_support: 1 = ec_sys allows writing (a warning: SRS still only reads), 0 = read-only, -1 = not known. age_ms: how old the
   service's reading is (0 = read for this ask; > 0 = its one-a-second cache for the whole PC) */
typedef struct { unsigned char b[256]; int write_support, age_ms; } chr_ec;
/* the EC's 256 registers. 0 = out filled (st->state CHR_OK); -1 = st says why (ec_sys not loaded: CHR_NOT_HERE, the service's
   sentence "the EC reader (ec_sys) is not loaded"). Blocking: up to ~3 s */
int chr_ec_read(chr_ec *out, chr_status *st);
/* the same with the client's own deadline (ms): the [ec-live] item renders on the GTK main thread, so it waits at most
   CHR_EC_ITEM_WAIT_MS ("... try again in a second": the service finishes the read and keeps it for the next ask) */
#define CHR_EC_ITEM_WAIT_MS 1000
int chr_ec_read_within(int wait_ms, chr_ec *out, chr_status *st);
/* 1 = srs-root's marker CHR_EC_MARKER is there (a regular file, not a link) AND names the ec_sys instance loaded now (it holds the
   inode number of /sys/module/ec_sys; fix round 1, review I1): SRS loaded ec_sys and should offer to unload it.
   In a test (SRS_TESTING=1) only <SRS_TEST_SYSFS_ROOT>/run/srs-ec-sys.loaded of a made-up root counts; with any other test marker,
   none. path (may be NULL) gets the file looked at */
int chr_ec_loaded_by_srs(char *path, size_t n);

/* the CHR_* state as a word ("ok", "not-asked", "no-service", "old-service", "not-here", "failed") */
const char *chr_state_word(int state);

#endif
