/* cpu_hwread.h - the CPU hardware reads that only SRS's GPU service (srs-burnerd, root) can make (SRS 4.0 "see everything",
 * chain C, task 9): the allow-lists the service enforces and the client asks for them, with their refusal map. READ ONLY.
 *
 * Two files, one header:
 *   cpu_hwread.c         the allow-lists, linked into srs-burnerd AND into SRS: the UMC (memory controller) registers SRS
 *                        may read (chr_umc_named: only offsets with a public name - ruling C1-5), the CPU family gate (the
 *                        same gate as srs-root.sh's UMC read) and the address of one register. No I/O.
 *   cpu_hwread_client.c  the client side (SRS only, never the service): asks srs-burnerd through gpu_tune.c's gtune_bd_send
 *                        and turns its answers or refusals into a chr_status sentence (gtune_cpu_co's refusal map, the same
 *                        words). It never names an address: umc_read takes a channel number, cpu_pm_read takes nothing.
 *
 * The UMC list (research note ~/Documents/srs-40-octool/research-pm-map.md, section 7): every offset of the note's table (the
 * field names of ZenStates-Core's Dictionaries/DDR5Dictionary.cs, irusanov/ZenStates-Core, GPL-3.0; facts only, no code) and
 * the names of Linux's drivers/edac/amd64_edac.h (UMCCH_*). Read-to-clear is NOT CONFIRMED for the words between them, so no
 * unnamed word is ever read (no whole-range read). 0x50000 .. 0x50030 describe how system addresses map to the DIMMs (an
 * address map, not a captured error address); srs-root already reads them.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_HWREAD_H
#define SRS_CPU_HWREAD_H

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
/* the CHR_* state as a word ("ok", "not-asked", "no-service", "old-service", "not-here", "failed") */
const char *chr_state_word(int state);

#endif
