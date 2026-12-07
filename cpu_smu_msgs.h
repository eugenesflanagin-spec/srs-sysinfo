/* cpu_smu_msgs.h - the SMU messages SRS may send and the ones it never sends (4.0, chain A Task 5; IR-1 for chain D).
 *
 * Data only: no file, no SMU. The ONE send function (cs_smu_send in cpu_smu.c) takes one of these tables, and the made-up
 * SMU of the tests (tests/fake_sysfs.c) compiles this same file, so it allows exactly what cpu_smu.c allows and logs
 * FORBIDDEN for everything else.
 *
 * A's CO path writes only 0xD5 (read one core's CO) and 0x06 (set one core's CO), both on rsmu_cmd (cs_co_msgs). Chain D
 * later adds its own confirmed limit messages through its own table in its own file, sent by the same function. Every
 * send (cs_smu_send in cpu_smu.c) checks, in this order: (1) the never-list, FIRST, whatever table it was given;
 * (2) the test-mode root guard; (3) the driver's codename, read by the send itself and parsed strictly; (4) the caller's
 * table: a row for this codename AND opcode; (5) the CENTRAL list below (cs_ops): the message must be listed, the row's
 * `which` must agree, and its central ARGUMENT RULE must pass (allowed bits, value range) - never the caller's row;
 * (6) the row's own argument check (arg_ok, or lo/hi), which can only refuse more; (7) for a write: a built-in gate must
 * be listed, srs-burnerd's write switch must be on, the built-in gate must say yes - it is given the argument, and for a
 * CO set the core the argument names must be a core of this CPU's one 8-core CCD; (8) the TARGET rule (fix round 4): an
 * argument that names a core (CS_T_CORE_MASK: CCD in bits 31:28, slot in 22:20) must name one of the cores this CPU has
 * now - a read too; (9) for a write: the row's own gate, if any; (10) the writes: the switch is read again right before
 * smu_args and right before rsmu_cmd, and every byte count is checked. A message with no central entry stops at (5),
 * before any check of the caller's row runs.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_SMU_MSGS_H
#define SRS_CPU_SMU_MSGS_H

#include <stddef.h>

/* the two messages of A's CO path (RSMU, Zen 4 Raphael): sources in cpu_smu_msgs.c */
#define CS_MSG_GET_CO 0xD5u         /* GetDldoPsmMargin: arg0 = the core's mask, the answer = its CO (sign-extended) */
#define CS_MSG_SET_CO 0x06u         /* SetDldoPsmMargin: arg0 = the core's mask | (co & 0xFFFF) */

enum { CS_MB_RSMU = 1, CS_MB_MP1, CS_MB_HSMP };   /* ryzen_smu's mailboxes: rsmu_cmd, mp1_smu_cmd, hsmp_smu_cmd */
#define CS_ANY 0xFFFFFFFFu                         /* a never-list row's opcode: every opcode of that mailbox */

enum { CS_W_GET_CO = 1, CS_W_SET_CO };            /* what a row does (A's two); chain D adds its own values after them */

typedef struct cs_msg_row_s {
    int codename;                   /* ryzen_smu codename (20 = Raphael) */
    int which;                      /* what the message does: CS_W_GET_CO, CS_W_SET_CO (A); D adds its own values */
    unsigned opcode;                /* on rsmu_cmd only */
    const char *unit;               /* "CO", "W", "A", "C" */
    int lo, hi;                     /* the value range the row allows */
    const char *source;             /* the public source, one line */
    int (*arg_ok)(const void *row, unsigned arg0, char *why, size_t n);   /* the row's OWN check: value in lo..hi, every
                                                                             other bit 0 (NULL = the generic check: arg0
                                                                             as a whole signed number in lo..hi) */
    /* (fix round 1, an IR-1 amendment; fix round 2: no `write` field - the central list cs_ops decides) */
    int (*gate)(const char *root, char *why, size_t n);   /* an EXTRA gate for a write (NULL = none): it runs after the
                                                             built-in gate of cs_ops and can only refuse more */
} cs_msg_row;

extern const cs_msg_row cs_co_msgs[];   /* A: 0xD5 (read, bare mask) and 0x06 (set) */
extern const size_t cs_co_nmsgs;

/* (fix round 2) THE CENTRAL LIST: for each (codename, opcode) SRS may send, whether it is a read or a write, what it does
   (`which`, which a table row must agree with) and - for a write - its BUILT-IN gate. cs_smu_send looks every message up
   here, whatever table the caller gave: a message that is not listed as a read is a write, and a write needs a listed
   built-in gate (CS_G_NONE = none: never sent). The caller's row cannot make a write a read or skip the gate.
   Chain D: append its limit opcodes here as CS_K_WRITE rows with a new CS_G_* value (after CS_G_CO), and the matching
   case in cpu_smu.c's cs_builtin_gate (its gate function in its own file) */
enum { CS_K_READ = 1, CS_K_WRITE };
enum { CS_G_NONE = 0, CS_G_CO };                  /* built-in write gates; CS_G_CO = the CO write gate (cpu_smu.c co_gate) */
/* (fix round 3) the central argument rule: how the value sits in arg0. CS_V_NONE = no rule: never sent */
enum { CS_V_NONE = 0, CS_V_MASK_ONLY, CS_V_INT16_LOW, CS_V_WHOLE };   /* no value (a bare mask) / a signed 16-bit value in bits
                                                                        15:0 / arg0 itself as a signed number */
/* (fix round 4) what the argument is aimed at. CS_T_UNSET = no rule: never sent. CS_T_CORE_MASK = arg0 names one core
   (CCD in bits 31:28, its slot in the CCD in 22:20): cs_smu_send sends it only when that core is one this CPU has now */
enum { CS_T_UNSET = 0, CS_T_WHOLE_CPU, CS_T_CORE_MASK };
#define CS_ARG_CCD(a) ((unsigned)(a) >> 28)             /* the CCD a core-mask argument names */
#define CS_ARG_SLOT(a) (((unsigned)(a) >> 20) & 7u)     /* the core's slot in that CCD */
typedef struct {
    int codename;                   /* ryzen_smu codename */
    unsigned opcode;                /* on rsmu_cmd */
    int which;                      /* CS_W_*: what it does (a table row for it must say the same) */
    int kind;                       /* CS_K_READ or CS_K_WRITE */
    int gate;                       /* a write's built-in gate: CS_G_*; CS_G_NONE for a read */
    int vtype;                      /* (fix round 3) CS_V_*: where the value is */
    int lo, hi;                     /*   the value's range (CS_V_INT16_LOW / CS_V_WHOLE) */
    unsigned mask;                  /*   the bits arg0 may have set at all (0 = no rule: never sent) */
    int target;                     /* (fix round 4) CS_T_*: what arg0 is aimed at (CS_T_UNSET = no rule: never sent) */
} cs_op_class;
extern const cs_op_class cs_ops[];
extern const size_t cs_nops;
/* the central entry for (codename, opcode); NULL = not listed (so: a write with no gate, never sent) */
const cs_op_class *cs_op_find(int codename, unsigned opcode);
/* the central argument rule: 1 = arg0 may be sent; 0 = no (why), also for a NULL entry or one without a rule (no mask,
   no value type or no target). Bits only: whether the core a CS_T_CORE_MASK argument names is there is cs_smu_send's
   target rule (it needs the CPU's layout; this file opens nothing) */
int cs_op_arg_ok(const cs_op_class *c, unsigned arg0, char *why, size_t n);

/* the shared never-list, checked FIRST by every send and by the made-up SMU: RSMU 0x07 (all-core CO), 0x5B (PBO scalar),
   0x5D / 0x5E (OC mode on / off), 0x5F / 0x60 (OC frequency all-core / per core), 0x61 (OC voltage), 0xA6 (Curve
   Shaper), 0xA7 (iGPU CO) - from research-set-co-verify.md Q3 - plus EVERY write to mp1_smu_cmd and hsmp_smu_cmd (MP1
   0x36, the all-core CO, is one of them). Chain D appends its Fmax / boost-override IDs from its Task 2 */
typedef struct { int mailbox; unsigned opcode; const char *what; } cs_never_row;
extern const cs_never_row cs_never[];
extern const size_t cs_nnever;

/* 1 = (mailbox, opcode) is on the never-list */
int cs_never_hit(int mailbox, unsigned opcode);
/* what the never-list says about it ("all-core CO set"), NULL = not on it */
const char *cs_never_what(int mailbox, unsigned opcode);
/* the row of tab for this ryzen_smu codename AND opcode, NULL = not in the table for this CPU */
const cs_msg_row *cs_msg_find(const cs_msg_row *tab, size_t ntab, int codename, unsigned opcode);
/* the row's own argument check (its arg_ok, or the generic one): 1 = arg0 may be sent; 0 = not (why says why) */
int cs_msg_arg_ok(const cs_msg_row *row, unsigned arg0, char *why, size_t n);

/* ==== chain D: PBO limit messages (4.0 CPU writes, Task 3) - appended; no line of A's above is changed ====
   Zen 4 Raphael, RSMU only, the four limits the owner chose to build on the ZenStates-Core lineage (UNCONFIRMED on this PC: a
   PM-table read-back must prove every set). D's rows of the central list are at the end of cs_ops (cpu_smu_msgs.c), D's table
   (cs_lim_msgs, with each row's public source) is at the end of cpu_smu.c. `which` and the built-in write gate follow A's values */
#define CS_MSG_SET_PPT 0x56u        /* SetFastLimit (was SetPPTLimit): arg0 = mW */
#define CS_MSG_SET_TDC 0x57u        /* SetTDCVDDLimit: arg0 = mA */
#define CS_MSG_SET_EDC 0x58u        /* SetEDCVDDLimit: arg0 = mA */
#define CS_MSG_SET_TCTL 0x59u       /* SetTctlMax: arg0 = plain degrees C */
enum { CS_W_SET_PPT = CS_W_SET_CO + 1, CS_W_SET_TDC, CS_W_SET_EDC, CS_W_SET_TCTL };   /* what D's rows do (after A's two) */
enum { CS_G_LIM = CS_G_CO + 1 };    /* the limit write gate (cpu_smu.c cs_lim_gate): the same CPU layout gate as the CO set */

#endif
