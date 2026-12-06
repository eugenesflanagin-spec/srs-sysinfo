/* cpu_smu_msgs.h - the SMU messages SRS may send and the ones it never sends (4.0, chain A Task 5; IR-1 for chain D).
 *
 * Data only: no file, no SMU. The ONE send function (cs_smu_send in cpu_smu.c) takes one of these tables, and the made-up
 * SMU of the tests (tests/fake_sysfs.c) compiles this same file, so it allows exactly what cpu_smu.c allows and logs
 * FORBIDDEN for everything else.
 *
 * A's CO path writes only 0xD5 (read one core's CO) and 0x06 (set one core's CO), both on rsmu_cmd (cs_co_msgs). Chain D
 * later adds its own confirmed limit messages through its own table in its own file, sent by the same function. Every
 * send checks the never-list FIRST, then the table it was given (a row matches the CPU's codename AND the opcode), then
 * that row's own argument check, then - for a write row - srs-burnerd's write switch and the row's write gate, then the
 * byte counts of its writes.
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
    /* (fix round 1, an IR-1 amendment) */
    int write;                      /* 1 = it changes the CPU: sent only after srs-burnerd's write switch
                                       (cs_smu_writes_enable) and the row's write gate */
    int (*gate)(const char *root, char *why, size_t n);   /* a write row's gate: 1 = this CPU may receive it, 0 = no (why).
                                                             NULL = cs_smu_send's own gate for its `which` (CS_W_SET_CO:
                                                             the CO write gate); a write row with neither is refused */
} cs_msg_row;

extern const cs_msg_row cs_co_msgs[];   /* A: 0xD5 (read, bare mask) and 0x06 (set) */
extern const size_t cs_co_nmsgs;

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

#endif
