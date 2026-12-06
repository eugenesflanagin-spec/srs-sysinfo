/* cpu_smu.h - the CPU's SMU, READ ONLY (SRS 3.2, design section 13): which AMD Ryzen family the ryzen_smu driver found
 * (its codename number) and each core's Curve Optimizer (CO) value in effect (the BIOS's, unless a boot-time SMU tool
 * such as ZenSMU, ZenTune or ryzenadj changed it).
 *
 * There is NO write here: no "set CO" message ID is compiled into SRS 3.2. The one SMU message this file sends is the
 * per-family "read the CO of one core" message (GetDldoPsmMargin), and only for the one family SRS reads (cs_family.verified:
 * Zen 4 Raphael, checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD): it read -25 while -25 was applied and -10 after the
 * BIOS was set to -10). Every other family is named, sends nothing and shows "CO: not read on this CPU yet".
 *
 * Message IDs (facts, credited in CREDITS.md and the guide; no code copied): RSMU 0xD5 for Zen 4 Raphael / Dragon Range
 * and Zen 5 Granite Ridge, 0x7C Zen 3 Vermeer, 0xC3 Zen 3 Cezanne, 0xE1 Zen 4 Phoenix / Hawk Point - from ZenSMU
 * (brauliobo/zensmu, MIT; crates/zensmu-core/src/hw/profiles/mod.rs) and ZenStates-Core (irusanov/ZenStates-Core,
 * GPL-3.0; the Hardware/Smu/Settings folder); the argument (the core's mask, (ccd << 28) | (core_in_ccd << 20), or the core's
 * number on an APU) and the answer (the low 16 bits of the first argument, a signed number) from the same two. How
 * ryzen_smu's files work (smu_args = six 32-bit little-endian words, rsmu_cmd = the message ID, read back = the status,
 * 1 = OK) from its README and drv.c / smu.c (leogx9r/ryzen_smu, amkillam/ryzen_smu; the driver is not shipped).
 *
 * Who calls what:
 *   - srs-burnerd (root) answers "cpu_co_read" with cs_smu_read(its root) and cs_json; the client cannot name a message;
 *   - the window and the command line ask srs-burnerd through gpu_tune.c (gtune_cpu_co), which first runs cs_precheck
 *     (no root needed: the driver's folder and its codename file are readable by everybody), and turn the answer back
 *     into a cs_read with cs_from_json; when SRS itself runs as root it calls cs_smu_read directly.
 *
 * The driver has ONE argument buffer (smu_args) for all programs and no lock between them (ZenTune's daemon, ZenSMU,
 * ryzen_monitor ... may send their own commands at the same time), and it answers "OK" for a command the SMU refused
 * when the refusal comes at once (smu.c step 6), leaving the arguments as they were. So a reading is accepted only when:
 * every command's status is OK, no core with a non-zero argument got its own argument back (an echo = not answered),
 * every value is within -50 .. 50, and two passes over all cores in a row give the same values; up to 3 tries, else
 * "could not be read reliably" (naming the other SMU program when one is seen running) - or, when every try was refused
 * with an echo by every core (the SMU does not know the message), "the SMU did not answer this read message (0xD5)"
 * (COS_FAILED). One reading at a time in a process (a lock). The raw answer words of the last pass are kept (nraw / raw)
 * shown in the tooltip and with SRS_DEBUG_CO=1; a word whose upper 16 bits are not the sign extension of bit 15 is not
 * believed (treated like an echo).
 *
 * Tests (SRS_TESTING=1): the root is a made-up tree (tests/fake_sysfs.c makes its ryzen_smu files behave like the
 * driver); with SRS_TESTING=1 and no made-up root nothing is read at all - never the real /sys/kernel/ryzen_smu_drv.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_SMU_H
#define SRS_CPU_SMU_H

#include <stddef.h>
#include "cpu_topo.h"

#define CS_CO_NONE (-1000)          /* "no CO value" (0 and -1 are real CO values) */
#define CS_CO_MIN (-50)             /* the widest CO range (Zen 4 / Zen 5): a value outside is not believed */
#define CS_CO_MAX 50
#define CS_TRIES 3

enum {
    COS_UNREAD,                      /* not read yet (being read) */
    COS_OK,                          /* co[] holds every core's CO */
    COS_NO_DRIVER,                   /* "CO: needs the ryzen_smu driver" */
    COS_NO_SERVICE,                  /* "CO: needs the SRS GPU service (Setup on the SRS Burner page)" */
    COS_NOT_YET,                     /* "CO: not read on this CPU yet": a family whose reading is not verified, or unknown */
    COS_UNRELIABLE,                  /* "CO: could not be read reliably (another SMU program is busy: NAME)" */
    COS_FAILED,                      /* could not be read: why says why (a file error, no answer in time ...) */
    COS_NOT_ASKED                    /* nothing real was asked: a test without a made-up tree, a sandbox (why says which) */
};

enum { CS_ARG_CCD_CORE, CS_ARG_INDEX };   /* the message's argument: the core's mask, or its number (APUs) */

typedef struct {
    int codename;                   /* ryzen_smu's codename number (its README / smu.h enum) */
    const char *name;               /* "Raphael" */
    const char *zen;                /* "Zen 4" */
    unsigned msg;                   /* the RSMU message that reads one core's CO; 0 = none known */
    int arg;                        /* CS_ARG_* */
    int verified;                   /* 1 = the one family SRS reads (Raphael: checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one
                                       CCD), 2026-12-05: -25 while -25 was applied, -10 after the BIOS
                                       was set to -10); 0 = known, but no message is sent */
} cs_family;

typedef struct cs_read_s {
    int state;                      /* COS_* */
    int codename;                   /* ryzen_smu's codename number, -1 = not known */
    char family[24];                /* "Raphael" ("" = not known) */
    int layout_ok;                  /* 1 = one CCD and core ids without gaps (the tested layout); 0 = read, but the core
                                       numbering is not verified (more than one CCD, disabled cores) */
    int n;                          /* cores read (COS_OK) */
    int core[CT_MAX_CORES];         /* "Core N" (ct_core.index) */
    int co[CT_MAX_CORES];           /* its CO */
    int tries;                      /* passes pairs used, 1 .. CS_TRIES (0 = none) */
    char busy[64];                  /* another SMU program seen running ("ZenTune"), "" = none seen */
    int nraw;                       /* the raw answers of the last pass sent (shown for checks): */
    int raw_core[CT_MAX_CORES];     /*   "Core N" */
    unsigned raw[CT_MAX_CORES];     /*   the answer's first 32-bit word as the SMU gave it (0xFFFFFFE7 = -25) */
    char why[240];                  /* the details, a plain sentence ("" = nothing to add) */
} cs_read;

/* the family of a ryzen_smu codename number; NULL = not one SRS knows */
const cs_family *cs_family_of(int codename);
/* the name of any ryzen_smu codename number ("Raphael"; NULL = not known) */
const char *cs_codename_name(int codename);
/* the argument of the read message for one core */
unsigned cs_core_arg(const cs_family *f, int ccd, int core_in_ccd, int index);
/* is the answer's first word a sign-extended 16-bit value (upper half 0xFFFF when bit 15 is set, else 0x0000)? The real
   SMU answers so (0xFFFFFFE7 = -25, 0xFFFFFFF6 = -10 on a Ryzen 7 7800X3D) */
int cs_sign_extended(unsigned raw);
/* the answer's first word -> a CO value: 0 = believable (sign-extended and CS_CO_MIN .. CS_CO_MAX), -1 = not */
int cs_decode(unsigned raw, int *co);
/* the CCD and core-in-CCD of each core (c[0..n-1] as ct_cores gives them, sorted): the CCDs numbered by their L3 cache in
   order; a core's position in its CCD is its core_id % 8 (not its place in the list, so an offline core does not shift the
   others). Returns 1 when the layout is the tested one (one package, one CCD, every L3 known, core ids 0 .. n-1), 0
   otherwise, -1 when two cores of one CCD would get the same position (the CO cannot be read then) */
int cs_layout(const ct_core *c, int n, int *ccd, int *core_in_ccd);

/* the driver's folder and its codename (no root needed, sends nothing). Returns 1 when a reading is worth asking for
   (driver there, the family's reading verified); else 0 with out->state = COS_NO_DRIVER / COS_NOT_YET / COS_FAILED / COS_NOT_ASKED.
   root: in front of /sys ("" = the real system; with SRS_TESTING=1 "" is refused: COS_NOT_ASKED) */
int cs_precheck(const char *root, cs_read *out);
/* the reading itself (needs root: it writes the driver's command files). 0 = out->state is COS_OK. It takes smu_mu
   (cs_smu_lock) for the whole reading */
int cs_smu_read(const char *root, cs_read *out);
/* smu_mu, the one SMU lock of this process (4.0, contract section 2): every SMU, SMN or PM-table access in srs-burnerd
   (the driver's smu_args, rsmu_cmd, smn and pm_table files) goes through it, so two commands never mix their arguments
   and answers. A plain (not recursive) mutex: never call cs_smu_read, or anything else that takes it, while holding it.
   smu_mu is a leaf lock: take any other lock (session, state) before it, never while holding it, and never wait on a
   socket or a sleep longer than one SMU command while holding it */
void cs_smu_lock(void);
void cs_smu_unlock(void);
/* another SMU program running (root's /proc), named for the message: "" = none seen */
void cs_busy_program(const char *root, char *b, size_t n);

/* the reading as srs-burnerd's answer object {"state":...}; malloc'd, NULL = out of memory */
char *cs_json(const cs_read *r);
/* srs-burnerd's answer object back into *out; 0 = understood, -1 = not (out->state = COS_FAILED) */
int cs_from_json(const char *obj, cs_read *out);
const char *cs_state_word(int state);

/* what the CO column says for a core without a value ("needs the ryzen_smu driver", ...) */
const char *cs_short(int state);
/* the line above the table: "CO (read from the CPU): all-core -25", "... per core, -25 to -18", "CO: needs ..." */
void cs_line(const cs_read *r, char *b, size_t n);
/* the raw answer words of the last pass, "core 0 0xFFFFFFE7, core 1 0xFFFFFFE7" ("" = none): for the tooltip's details
   and SRS_DEBUG_CO=1 on the command line */
void cs_raw_text(const cs_read *r, char *b, size_t n);
/* the CO of core (ct_core.index) in r: 1 = found */
int cs_co_of(const cs_read *r, int core, int *co);

#endif
