/* burner_nvplan.h - SRS Burner (3.0): the checks and the write order for a change of an NVIDIA card's settings, as one
 * pure function (no I/O, no globals, no allocation) - the NVIDIA twin of burner_plan.h.
 *
 * Shared by srs-burnerd (burnerd_nvidia.c), which checks every request with it and then makes exactly the NVML calls it
 * lists, and by "sysreport-search burner plan", which shows the same list and changes nothing.
 *
 * UNTESTED ON REAL HARDWARE: no NVIDIA card was ever used to build or test this; every test runs against a stand-in
 * library (tests/nvml_stub.c). The limits are therefore new and conservative (design 4.8):
 *   - the graphics (core) clock offset: inside NVML's own range, never above +300 MHz (BN_CORE_CEILING_MHZ, or the
 *     limits file's lower clock ceiling), and above +150 MHz (BN_CORE_SUGGESTED_MHZ) the request must carry
 *     "past_suggested_cap": true (the window and the command line ask for the typed number);
 *   - the memory clock offset: inside NVML's range, never above +1000 MHz (BN_MEM_CEILING_MHZ); a warning every time;
 *   - the power limit: inside NVML's constraints and NEVER above the card's default (factory) limit as NVML reports it
 *     (compared in milliwatts: W * 1000 <= NVML's default; the whole watts SRS shows are rounded down): on NVIDIA, SRS
 *     only lowers the power limit or puts it back (no way to raise it past factory in this version);
 *   - the clock lock: both ends inside the graphics clocks NVML lists as supported, the lowest not above the highest;
 *     removing the lock (NVML's reset) is always allowed;
 *   - no voltage offset (NVIDIA has none: its voltage follows a curve, which SRS 3.0 only READS) and no highest memory
 *     clock (an AMD value);
 *   - the LACT gate exactly as for AMD (LACT can manage NVIDIA cards too);
 *   - a card NVML could not read (no NVML, the ids did not match, ...) is refused, never guessed.
 * None of these numbers is in /etc/srs-burner/limits.conf: they cannot be loosened in this version.
 *
 * The write order: memory clock offset, core clock offset (Tux Burner keeps memory before the curve: a memory write can
 * clear per-point curve offsets), the clock lock, the power limit last. "Back to factory settings": remove the clock
 * lock, remove a memory clock lock, both offsets 0, the default power limit (NVML's own number, exactly) - each a step
 * of its own.
 *
 * Based on Tux Burner (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later),
 * facts only: which NVML calls change an NVIDIA card's offsets (P-state 0), clock lock and power limit, and that a memory
 * offset is written before the curve. Changes from it: one pure function with SRS's own limits; the power limit never
 * above factory; a lock only inside the supported clocks (Tux Burner snapped to the nearest step); everything else new.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_NVPLAN_H
#define BURNER_NVPLAN_H

#include "burner_card.h"
#include "burner_plan.h"

#include <stddef.h>

#define BN_CORE_CEILING_MHZ 300     /* the highest core clock offset SRS writes on an NVIDIA card */
#define BN_CORE_SUGGESTED_MHZ 150   /* above it the request must carry "past_suggested_cap": true */
#define BN_MEM_CEILING_MHZ 1000     /* the highest memory clock offset SRS writes */
#define BN_MAX_OPS 8
#define BN_READBACK_TOL_MHZ 15      /* an offset may read back this far from what was written (a driver that rounds to its own
                                       step; a guess - untested on real cards), never above SRS's ceiling */

enum { BN_OP_MEM,                   /* the memory clock offset, a MHz */
       BN_OP_CORE,                  /* the graphics clock offset, a MHz */
       BN_OP_LOCK,                  /* lock the graphics clock, a .. b MHz */
       BN_OP_UNLOCK,                /* remove the graphics clock lock (NVML's reset) */
       BN_OP_UNLOCK_MEM,            /* remove a memory clock lock (NVML's reset; only "back to factory") */
       BN_OP_POWER };               /* the power limit, a W */

typedef struct { int op, a, b; } bn_op;   /* BN_OP_POWER: a = whole watts, b = the exact milliwatts to write (0 = a * 1000) */

typedef struct {
    int n;
    bn_op op[BN_MAX_OPS];
    int reset;                      /* back to factory settings: every step is tried, none is undone */
    /* what the card must read afterwards (BC_NONE = not checked; a lock cannot be read back at all) */
    int want_core, want_mem, want_power_w;
    char note[240];                 /* a plain remark for the answer, "" = none */
} bn_plan;

typedef struct { int core_ceiling, core_cap, mem_ceiling; } bn_limits;

/* the NVIDIA limits in force: the fixed numbers above, the core ceiling lowered to the limits file's clock ceiling when
   that is lower (a limit can only make it stricter here) */
void bn_limits_of(const bp_limits *L, bn_limits *N);
/* the plan for NVIDIA card g. 0 = allowed (p->n may be 0: nothing to change); -1 = refused: *code and msg. lact_running:
   LACT's service runs */
int  bn_make(const bc_card *g, const bp_limits *L, const bp_want *w, int lact_running, bn_plan *p, const char **code, char *msg, size_t n);
/* the plan that puts the card back to before for what p changed (the offsets and the power limit inside the limits, the
   lock to SRS's earlier one or removed), without the LACT gate and the confirmation flag (the service's own follow-up).
   A value outside the limits is NOT written; skipped names it */
int  bn_restore(const bc_card *now, const bc_card *before, const bp_limits *L, const bn_plan *p, bn_plan *r, char *skipped, size_t n);
/* one step as plain words: "memory clock offset +500 MHz", "lock the core clock to 1000 .. 2520 MHz" */
void bn_op_text(const bn_op *o, char *b, size_t n);
/* does an NVIDIA card's power limit read back as written? NVML keeps milliwatts; SRS writes whole watts: within 1 W */
int  bn_power_ok(int want, int got);
/* does an offset read back as written? within BN_READBACK_TOL_MHZ, and never rounded up past the ceiling. 1 = yes */
int  bn_offset_ok(int want, int got, int ceiling);
/* is w whole watts above the card's factory power limit? (NVML's exact default in milliwatts when known; not known = yes) */
int  bn_above_factory(const bc_card *g, int w);

#endif
