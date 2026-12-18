/* burnerd_api.h - srs-burnerd's answers: a request line in, one answer line out (JSON, ending in a newline).
 *
 * Four READ requests (status, gpu_capabilities, gpu_telemetry, gpu_reset_events) read the card's files under ROOT/sys,
 * LACT's socket file and the reset watch. From 3.0 phase 3 on six WRITE requests change an AMD card (burnerd_write.c):
 * every check of burner_plan.c, the agreement and the limits file (the gates, given by the service), one writer at a
 * time, the design's write order, a read-back of every value, the earlier values put back on a mismatch. From phase 5
 * on three SESSION requests (burnerd_session.c) and, before every write, the session's gate and the quiet wait. Since
 * the profiles (protocol 1.3) three START-UP PROFILE requests (burnerd_boot.c); since 1.4 (3.0) three FAN requests (bd_write_fan);
 * since 1.6 (3.2) one more READ request, cpu_co_read (cpu_smu.c: the CPU's SMU through the ryzen_smu driver, read only);
 * from 4.0 (chain A Task 7) four CPU CO SESSION requests (burnerd_cpu.c: one core's CO per write, every core read back);
 * since 1.8 (4.0 chain C) four CPU hardware READ requests (burnerd_hwread.c) and since 1.10 (4.2.2) a fifth, nvme_ps_read (each NVMe
 * drive's power state, burnerd_nvme.c: only Identify and Get Features are ever sent).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_API_H
#define BURNERD_API_H

#include "burner_plan.h"
#include "burnerd_req.h"

#include <stddef.h>

#define BD_PROTOCOL_MAJOR 1
#define BD_PROTOCOL_MINOR 10        /* 1.10 (4.2.2): nvme_ps_read (each NVMe drive's current power state and its rated maximum power, READ only: Identify +
                                       Get Features, nothing else; burnerd_nvme.c, answered by burnerd_hwread.c; at most one fresh read per user in 5 s);
                                       1.9 (chain D, RQ-D1): cpu_boost_set (boost, EPP, the highest clock in the CPU session; cpu-boost-tune-v1;
                                       Task 11, inside 1.9: cpu_limits_set, the PBO limits, cpu-limits-tune-v1, status "cpu" gains "limits";
                                       status "cpu" gains "boost" and "agreement_needed"; earlier_boot gains "boost"; last_return.kinds gains "boost");
                                       1.8 (4.0 chain C): cpu_pm_read, msr_read, umc_read, ec_read (the CPU hardware reads, READ only;
                                       cpu-pm-read-v1, umc-read-v1, msr-read-v1 (task 10), ec-read-v1 (task 11);
                                       burnerd_hwread.c); 1.7 (4.0 chain A): the CPU CO session (cpu_co_session_begin, cpu_co_set,
                                       cpu_co_heartbeat, cpu_co_session_end; cpu-co-tune-v1; status "cpu"); 1.6: cpu_co_read (every
                                       CPU core's Curve Optimizer value, read only; cpu-co-read-v1; 3.2);
                                       1.5: NVIDIA (gpu_vf_snapshot, gpu_apply_locked_core_clock, gpu_reset_locked_core_clock, memory_offset_mhz;
                                       nvidia-tuning-v1; 3.0, untested on real hardware); 1.4: the fan (gpu_apply_fan_curve, gpu_apply_zero_rpm, gpu_reset_fan; 3.0); 1.1: the six write requests (3.0 phase 3); 1.2: the tuning session and the reset watch (phase 5);
                                       1.3: the start-up profile (set_boot_profile, clear_boot_profile, apply_boot_profile) */
#define BD_MAX_ANSWER (256 * 1024)
/* the version of the GPU tuning agreement this build shows and requires (design 4.3). The settings file must hold
   "agreement = <this>" (written only by srs-burnerd --setup --accept-agreement=<this>) or every write is refused */
#define BD_AGREEMENT_VERSION 1      /* = BURNER_AGREEMENT_VERSION (burner_agree.h, checked in srs_burnerd.c): the one text the window, the CLI and the service show */
/* (3.3, Task 6) the version of the CPU CO agreement (cpu_agree.h CPU_AGREEMENT_VERSION, checked in srs_burnerd.c as the GPU pair is):
   /etc/srs-burner/cpu.conf must hold "cpu_agreement = <this>" (written only by srs-burnerd --setup --accept-cpu-agreement=<this>) or
   every CPU write is refused. A parameter, never a literal: chain D bumps it to 2 (the unit test is also built with it at 2) */
#ifndef BD_CPU_AGREEMENT_VERSION
#define BD_CPU_AGREEMENT_VERSION 2
#endif

typedef struct {
    char *b;
    size_t n, cap;
    int full;                       /* the answer outgrew BD_MAX_ANSWER: it is replaced by an error */
} bd_buf;

/* what decides whether writes are allowed at all; filled by the service for every request (and again, under the
   write lock, for every write) */
/* (3.3, Task 6) the CPU part of the gates, filled by the service for every CPU request (bd_gates.cpu): cpu.conf, which no
   GPU request reads. A GPU request never looks at it */
typedef struct {
    int agreement;                  /* the version in cpu.conf; 0 = none (compare with BD_CPU_AGREEMENT_VERSION) */
    int conf_ok;                    /* cpu.conf is absent (defaults) or present, trusted and valid */
    char conf_why[300];             /* why not */
    int floor;                      /* the CPU CO floor in force (BP_CPU_FLOOR_DEFAULT when not set), counts */
    char floor_source[12];          /* "default" or "file" */
    /* ==== chain D (4.0, Task 5): the PBO limit keys of cpu.conf, read by bd_parse_cpu_conf_lim (burnerd_req.c); appended at the END ==== */
    int lim_max[CS_LIM_N];          /* the administrator's maximum per limit (W, A, A, C), in force; the default when not set */
    char lim_source[CS_LIM_N][12];  /* "default" or "file" (no tjmax here: the service reads it once per CPU session begin) */
} bd_cpu_gates;

typedef struct {
    int agreement;                  /* the version in the settings file; 0 = none */
    int limits_ok;                  /* the limits file is absent (defaults) or present, trusted and valid */
    char limits_why[300];           /* why not */
    bp_limits limits;               /* valid when limits_ok */
    bd_cpu_gates cpu;               /* (3.3) the CPU's: cpu.conf */
} bd_gates;

typedef struct {
    const char *root;               /* in front of /sys, /proc, /run ("" = the real system) */
    int test_build;
    unsigned uid;                   /* who asks (for the log line) */
    void (*gates)(bd_gates *g);     /* NULL = no agreement, default limits: every write is refused */
    int internal;                   /* the service's own change (the automatic return of a tuning session, phase 5): it
                                       passes the session's gate; every other check applies */
    char log[700];                  /* out: one line for the service's log after a write ("" = nothing to log) */
    /* the automatic return (phase 5): called under the write lock after every check passed, right before the first
       write of a plan that writes something; non-zero = refused ("state-unwritable"), nothing is written. The session
       notes "returning" on disk there, so the one attempt is spent only when writes really begin */
    int (*before_writes)(void *arg);
    void *before_arg;
    int writes_started;             /* out: the first write of the plan was begun (a refusal before it changed nothing) */
    int fan_back;                   /* out: the automatic return first put the card's own automatic fan back ("r" in fan_curve, a
                                       commit that reached the card; RTM review L92) - said in the return's outcome; it does not
                                       count as the plan's writes, so a passing refusal after it still waits and tries again.
                                       2 = that "r" was answered with an error after it was handed over (RTM fix F1 L3): it may
                                       or may not have reached the card; then the attempt counts as spent (writes_started) */
    int writes_reached;             /* out: a write of the plan reached the driver (3.0 triple check: writes begun, but none
                                       reached it - a GPU reset or sleep right before the first one - changed nothing) */
    int unreached_err;              /* out: the errno that stopped the first write before the driver (ECANCELED a GPU reset,
                                       EHOSTDOWN asleep), 0 = none */
} bd_ctx;

/* 4.0 chain C, task 10 (burnerd_hwread.c; declared here too so srs_burnerd.c's one call line needs no include of its own) */
const char *bhr_take_open_files(const char *listen_fds, const char *fdnames);

void bd_buf_free(bd_buf *o);
/* an error answer: {"ok":false,"error":...,"code":...} (code may be NULL) */
void bd_error(bd_buf *o, const char *code, const char *msg);
/* the answer to one request line (len without the newline) */
void bd_answer(bd_ctx *ctx, const char *line, size_t len, bd_buf *o);

/* the answer-building helpers, shared with burnerd_write.c */
void bd_puts(bd_buf *o, const char *s);
void bd_putf(bd_buf *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void bd_jstr(bd_buf *o, const char *s);
void bd_jint(bd_buf *o, const char *k, int v);
/* is writing allowed (agreement + limits)? 1 = yes; otherwise code / why say why not */
int bd_writes_allowed(const bd_gates *g, const char **code, char *why, size_t n);
/* burnerd_write.c: one write request (rq->method is a BDM_APPLY_* or BDM_RESET_DEFAULTS) */
void bd_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* burnerd_write.c (3.0): a fan request (rq->method is BDM_APPLY_FAN_CURVE, BDM_APPLY_ZERO_RPM or BDM_RESET_FAN) */
void bd_write_fan(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* burnerd_write.c (3.0 phase 10 triple check): at the service's start, after bs_load: the cards marked fan-staged in this
   boot (the state folder's record "fan-staged"), and every card that is awake checked once (a staged fan curve outside
   SRS's rules marks it too). root = in front of /sys ("" = the real system) */
void bd_write_fan_load(const char *root);
/* how long the running change has taken so far (ms; 0 = none runs): the watchdog stops when a writer is stuck */
long long bd_write_busy_ms(void);
/* at shutdown: wait up to ms for a running change to end, then keep every new one out. 0 = none runs now */
int bd_write_quiesce(int ms);
/* the one write lock (burnerd_session.c reads a session's start values under it): 0 = held; -1 = not within ms */
int bd_write_lock(int ms);
void bd_write_unlock(void);

#endif
