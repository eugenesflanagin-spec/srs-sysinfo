/* burner_plan.h - SRS Burner: the checks and the write order for a change of an AMD card's settings, as one pure
 * function (no I/O, no globals, no allocation).
 *
 * Shared by srs-burnerd (srs_burnerd.c / burnerd_write.c), which checks every request with it and then performs
 * exactly the writes it lists, and by "sysreport-search burner plan", which shows the same list and changes nothing.
 * So the plan the command line shows IS the service's plan (a test compares the two).
 *
 * The checks of design table 2.9 that belong to the service and can be decided from the card's own files:
 *   - the value lies inside the driver's own range (OD_RANGE; power1_cap_min .. power1_cap_max), and a range that is
 *     not reported is a refusal, never "no limit";
 *   - the undervolt floor (default -110 mV, owner's rule; the limits file can move it) and no positive voltage offset;
 *   - the core clock ceiling (default +1000 MHz) and, above the suggested cap (+500 MHz), the request must carry
 *     "past_suggested_cap": true (the window or command line asked the user);
 *   - the memory clock inside the driver's range (its top is the ceiling) and not below the card's lowest memory clock;
 *   - every other value of the driver's table that the commit sends along inside the same limits (see below);
 *   - the power limit never above the card's own maximum (power1_cap_max) and, above the factory limit
 *     (power1_cap_default), the request must carry "above_factory_power": true;
 *   - the LACT gate: while LACT runs, a change is refused unless the request carries "override_lact": true AND root
 *     allowed that ("allow_lact_override = 1" in the limits file; off by default);
 *   - only what is clearly handled: an AMD card with the newer OverDrive table; RDNA 3's highest-clock value, the
 *     older table, a sleeping card (it is not woken to be changed; a card whose power state is not "active" counts as
 *     sleeping) and a missing range are refused.
 * The write order (4.2.1; before it: memory clock, core clock, voltage, commit, power limit last): memory clock, core
 * clock, voltage (staged), then the power limit, then the commit - the power limit is always written BEFORE the commit.
 * Why (drm/amd issue 5935; fixed by Linux commits 9b0890e72d19 and 44d0d3031e47, in 7.4-rc1 and 7.3.9): the card's
 * firmware takes every OverDrive upload as the WHOLE set of active OverDrive features ("any feature whose bit is clear
 * gets reset to its default on import"), and older kernels sent a power-limit change above the firmware's own limit as
 * such an upload with only the power bit and the lines staged since the last commit. A power limit written after the
 * commit therefore silently reset the voltage offset (and the clock offset and memory clock) to factory while
 * pp_od_clk_voltage still showed them. Written while SRS's lines are staged, the power-limit upload carries them, and
 * the commit after it sends them again with the power bit still set; on 7.4 the power-limit write sends the committed
 * table and the commit the staged one, so the order is harmless there. The same older upload also serves the commit
 * itself: it carries only the feature bits staged since the last upload, so a commit after "s 200" alone put the voltage
 * offset and the memory clock back to factory (Fable review of 4.2.1, finding 1). So that every upload carries every
 * value the card runs, EVERY plan that commits also stages again the table's other lines (voltage offset, core clock
 * offset, highest memory clock) at the value the table shows (bp_plan.restaged; their own values must still show as
 * staged at the commit): a clock change alone is "s 200", "vo -50", "m 1 1375", "c". A power limit alone on a card whose
 * table shows a voltage or core clock offset other than 0, or a memory clock line, becomes those lines, the power limit
 * and a commit (a re-commit). On older kernels a commit without the power bit can put a power limit above factory back
 * to the firmware's own, and the service then repairs it (burnerd_write.c, step 6: the lines and the other values staged
 * again, the earlier power limit, one more commit) instead of writing the power limit alone after the commit. None of
 * this when the table holds a value outside SRS's limits (the usual refusals apply), for the service's own single
 * write-back of a power limit, or on a card marked fan-staged (bp_want.no_recommit). The fan
 * settings in the same table are never staged by this planner: on the older kernels a voltage or power change can still
 * reset a custom fan curve to the card's own (said in the guide). "Back to factory settings": r, c, then the factory
 * power limit, unchanged - after the reset every offset is the factory one, so the power-limit write has nothing to drop.
 *
 * Every OverDrive value a request names is staged and committed, even when the card's file already shows it: amdgpu
 * shows the STAGED table in pp_od_clk_voltage (smu_v14_0_2_ppt.c), not the committed one, so "the file shows it"
 * does not mean "the card runs it". Only the power limit, which reads the firmware's value, is left alone when equal.
 *
 * A commit ("c") sends the driver's WHOLE staged table to the card, not only SRS's values (smu_v14_0_2_od_edit_dpm_table,
 * PP_OD_COMMIT_DPM_TABLE). So every other value the table shows - the ones the request does not set, which another
 * program (LACT, for example) may have staged or committed - must be inside SRS's limits too: the undervolt floor and
 * no overvolt, the clock ceiling, the driver's ranges, and the lowest memory clock not above the highest. Otherwise
 * the plan is refused ("foreign-value") and the service checks again right before its commit (bp_carried). While
 * such a value sits in the table (the owner's card: LACT's -121 mV, below the -110 mV floor), every OverDrive change
 * that does not set it is refused; so is a power limit alone (RTM review M30 / L46, the owner's decision of 2026-11-28:
 * on some kernels a power-limit write may send the staged table too; not for the service's own write-backs, which
 * set "rewrite"). The memory clock's lowest
 * value ("0:") is read too: amdgpu assigns a highest memory clock BEFORE it refuses one below the lowest, so the
 * refused value would stay in its staged table; the planner refuses it first. The OverDrive fan settings
 * (gpu_od/fan_ctrl) are in the same table and the commit sends them too; this planner never sets them (only the fan
 * requests do, with their own rules: burner_fan.h) and has no limits for
 * them, so for an OverDrive change the service only makes sure they did not change between the start of its plan and its commit
 * (bp_fan_changed: another program staged a fan value meanwhile = "foreign-value").
 *
 * Based on Tux Burner (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both
 * GPL-3.0-or-later): the range check, floor, overvolt refusal and clock ceiling of tux-burnerd's amdgpu.rs and
 * gpu/mod.rs, the LACT gate of its phase 6, and the write order of drivers/amdgpu/plan.py, ported to C. Changes from
 * it: one pure function for all checks; a missing power range is a refusal (Tux Burner skipped the check); the
 * suggested clock cap and the factory power limit need a flag in the request; the floor default is -110 mV (Tux
 * Burner: -150 mV); limits come only from the root-owned limits file (no environment variables); a value equal to
 * the card's present value is not written again; "back to factory" uses the driver's own reset (r); 4.2.1: the power
 * limit is written before the commit, not after it (above).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_PLAN_H
#define BURNER_PLAN_H

#include "burner_card.h"

#include <stddef.h>

#define BP_DEFAULT_FLOOR_MV (-110)      /* owner's rule: never lower by default */
#define BP_DEFAULT_CEILING_MHZ 1000
#define BP_SUGGESTED_CAP_MHZ 500        /* above it a core clock write needs "past_suggested_cap": true */
#define BP_SUGGESTED_FLOOR_MV (-110)    /* advice for search results (the runner), reported by the service; a floor moved below
                                           it moves it too (bp_limits_parse); past it a search's last value needs the typed value */
#define BP_LOWEST_FLOOR_MV (-500)       /* the limits file can never move the floor below this */
#define BP_HIGHEST_CEILING_MHZ 5000     /* ... nor the ceiling above this */
#define BP_MAX_WRITES 8

typedef struct {
    int floor_mv, ceiling_mhz, suggested_cap_mhz, suggested_floor_mv;
    char floor_source[12], ceiling_source[12];   /* "default" or "file" */
    int allow_lact_override;        /* "override_lact": true is honoured only when root set allow_lact_override = 1 */
} bp_limits;

/* what a request asks for. has_x = 0: that value is left alone */
typedef struct {
    int has_vo, vo_mv;
    int has_sclk, sclk_off_mhz;
    int has_mclk, mclk_max_mhz;
    int has_power, power_w;
    int reset;                      /* back to factory settings (no value may be given with it) */
    int override_lact, past_suggested_cap, above_factory_power;
    int rewrite;                    /* internal (bp_restore): write a value even when the card reads it already */
    int no_recommit;                /* internal (4.2.1): a power-limit write that must stay ONE write with no commit - the
                                       service's own write-back of a power limit (power_back), and any change on a card
                                       marked fan-staged (a commit would send the staged fan values) */
    int power_mw;                   /* internal, NVIDIA only (RTM fix p1-F21): the power limit exactly, in milliwatts (0 = power_w
                                       whole); set only by the service itself (the session's return, a put-back), never by a request */
    /* NVIDIA only (3.0, burner_nvplan.h; this AMD planner refuses them). On an NVIDIA card has_sclk / sclk_off_mhz is the
       graphics (core) clock offset; has_vo and has_mclk do not exist there */
    int has_nvmem, nvmem_off_mhz;   /* the memory clock offset, MHz */
    int has_lock, lock_min_mhz, lock_max_mhz;   /* lock the graphics clock between these two (MHz) */
    int unlock;                     /* remove the graphics clock lock */
} bp_want;

enum { BPF_OD,                      /* the card's pp_od_clk_voltage */
       BPF_POWER };                 /* the card's hwmon power1_cap */

typedef struct {
    int file;                       /* BPF_* */
    char text[40];                  /* written as it is, without a newline (as Tux Burner does) */
} bp_write;

#define BP_MAX_CARRY 6
/* a value of the driver's table that a commit sends along although the plan does not set it */
typedef struct {
    const char *key;                /* the JSON name: voltage_offset_mv, sclk_offset_mhz, mclk_max_mhz, mclk_min_mhz, ... */
    const char *what;               /* plain words: "voltage offset" */
    const char *unit;               /* "mV" / "MHz" */
    int value, sign;                /* sign: shown with + for an offset */
} bp_carry;

typedef struct {
    int n;
    bp_write w[BP_MAX_WRITES];
    int commit;                     /* the plan commits the OverDrive table (its power limit is then checked again) */
    /* what the card must read afterwards (BC_NONE = not checked) */
    int want_vo, want_sclk, want_mclk, want_power_w;
    char note[640];                 /* a plain remark for the answer, "" = none */
    int restaged;                   /* 4.2.1: how many OverDrive lines the plan stages again at the value the table shows,
                                       only so that the commit (and a power-limit write) carries them (see the head of this file) */
    int restage_at;                 /* the index in w[] of the first of those lines (they follow each other); the service checks
                                       right before each that the table still shows the value planned (else another program
                                       staged that line meanwhile, and SRS would overwrite it unseen) */
    int nc;                         /* the commit also sends these (as the card's file showed them when planned) */
    bp_carry carry[BP_MAX_CARRY];
} bp_plan;

void bp_limits_default(bp_limits *L);
/* (3.0, the owner's "Limits and LACT..." dialog) the three limits an administrator can move, as srs-burnerd --set-limit
   names them */
enum { BP_LIM_FLOOR, BP_LIM_CEILING, BP_LIM_LACT, BP_LIM_N };
extern const char *const bp_limit_names[BP_LIM_N];   /* "voltage-floor", "sclk-ceiling", "allow-lact-override" */
/* is this value past the limit's default (the floor below -110 mV, the ceiling above +1000 MHz, the LACT override on)? Only
   such a change needs --i-accept-the-risk and the strong warning; a stricter value or the default does not */
int bp_limit_loosens(int which, int value);
/* the strong warning of moving a limit past its default: ONE text, printed by srs-burnerd --set-limit and shown by the
   window's Limits and LACT... dialog (a heading line in capitals, then the risk, warranty and how to undo with program) */
void bp_limit_warning(char *b, size_t n, int which, int value, const char *program);
/* (3.3, the CPU's Curve Optimizer floor) the strong warning of moving a FLOOR past its default, ONE formatter for both
   floors so the words exist once: BP_FLOOR_GPU (the undervolt floor in mV; bp_limit_warning uses it) and BP_FLOOR_CPU (the
   CPU CO floor, in counts). limit_name is the name the undo command uses (--set-limit NAME=default): the CPU floor is NOT one
   of bp_limit_names (the window's Limits dialog loops over those and writes limits.conf), so the service passes its name in */
enum { BP_FLOOR_GPU, BP_FLOOR_CPU };
#define BP_CPU_FLOOR_DEFAULT (-30)      /* the CPU CO floor's default (counts) */
#define BP_CPU_FLOOR_LOWEST (-50)       /* the lowest it can be set (Zen 4's CO range; cpu_smu.h CS_CO_MIN) */
void bp_floor_warning(char *b, size_t n, int kind, int value, const char *limit_name, const char *program);
/* is this floor value past its default (deeper)? Only such a change needs --i-accept-the-risk and the strong warning */
int bp_floor_loosens(int kind, int value);
/* the limits file's text (lines "voltage_floor_mv = N", "sclk_ceiling_mhz = N", "allow_lact_override = 0|1", # comments). 0 = ok; -1 = a line
   that is not one of these, or a value out of bounds: why says which, and the service then refuses every write */
int bp_limits_parse(const char *text, bp_limits *L, char *why, size_t n);
/* the plan for card g. 0 = allowed (p->n may be 0: nothing to change); -1 = refused: *code (a short word) and msg
   (a plain sentence for the user). lact_running: LACT's service is running */
int bp_make(const bc_card *g, const bp_limits *L, const bp_want *w, int lact_running, bp_plan *p,
            const char **code, char *msg, size_t n);
/* the plan that puts the card back to the values in before for the fields that p changes, under the same limits but
   without the LACT gate and the two confirmation flags (it is the service's own follow-up, design 4.6). A previous
   value that is outside the limits is NOT written; skipped names it ("" = none) */
int bp_restore(const bc_card *now, const bc_card *before, const bp_limits *L, const bp_plan *p, bp_plan *r,
               char *skipped, size_t n);
/* the values of table t (as the card's file shows it: the driver's STAGED table) that p's commit would send along
   although p does not set them, checked against SRS's limits (floor, no overvolt, ceiling, the driver's ranges, lowest
   memory clock not above the highest). 0 = all inside (*nc and out[] list them; out may be NULL); -1 = at least one is
   outside: why lists each with its reason. staged = 1 (right before the commit): p's own values must show in t as
   staged, else another program changed the table: -1 too, why says which */
int bp_carried(const bc_card *t, const bp_limits *L, const bp_plan *p, int staged, int *nc, bp_carry *out, char *why, size_t n);
/* the OverDrive fan settings (gpu_od/fan_ctrl, raw text) at the start of a plan (was) and right before a commit
   (now). A commit sends them to the card too, and a plan of this planner never sets them, so any difference means another program
   staged a fan value meanwhile: returns how many files differ (one that appeared, vanished or cannot be read now
   counts: fail closed) and why names each with its old and new value ("" and 0 = unchanged) */
int bp_fan_changed(const bc_fan *was, const bc_fan *now, char *why, size_t n);
/* the carried values as plain text: "memory clock (lowest) 1375 MHz, voltage offset -50 mV" ("" = none) */
void bp_carry_text(const bp_carry *c, int nc, char *b, size_t n);
/* does a power limit that reads got W after want W was written count as taken? Up to the firmware's message limit
   (MsgLimits.Power, which sysfs does not show; often the factory limit) the driver keeps whole watts (exact). Above it
   SMU 14 sets the message limit and adds a whole percent of IT (smu_v14_0_2_set_ppt_limit), so the card reads up to
   one step (1 % of that limit, plus a watt of rounding) LESS - never more, never above the card's maximum. The step is
   not known exactly, but the value read is never below the message limit, so one step is at most got / 100: that is
   the tolerance, and only above the factory limit (power1_cap_default), where it was seen */
int bp_power_ok(int want, int got, int default_w, int max_w);

#endif
