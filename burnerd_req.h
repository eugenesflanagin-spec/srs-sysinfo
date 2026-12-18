/* burnerd_req.h - srs-burnerd's request reader: one request line (a JSON object) -> a checked request, or a refusal.
 *
 * Strict on purpose (design 2.7): the line must be ONE flat JSON object and nothing else; every field must be one the
 * method knows, with the right type; a field may not appear twice; an unknown field, an unknown method, a nested
 * value, a number where a word belongs or bytes after the object are refused with a plain sentence. So a typo can
 * never be read as "not given". Numbers for the write requests must be plain whole numbers (no fraction, no
 * exponent, no leading zeros) within a plausible range; a missing required field is refused by name.
 *
 * No I/O, no allocation, no globals: the fuzz target (tests/burnerd_fuzz.c) calls bd_parse directly.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_REQ_H
#define BURNERD_REQ_H

#include "burner_fan.h"
#include "burner_plan.h"
#include "cpu_smu.h"
#include "cpu_pstate.h"   /* (4.0 chain D Task 6) CPW_EPP_MAX, cpw_ps_epp_word_ok */

#include <stddef.h>

#define BD_MAX_LINE 65536           /* the longest request line, without its newline */
#define BD_ERR_MAX 1024             /* (4.0) the refusal sentence's buffer in bd_answer: the unknown-method sentence names every method */

/* the methods of this version. Four only read; six change an AMD card (design 2.10, phase 3); three hold a tuning
   session (phase 5); three keep the start-up profile (3.0 profiles); three change the card's fan (3.0: the OverDrive fan
   curve and zero RPM, never while LACT runs or is set to start - they take no "test anyway"); one reads an NVIDIA card's curve and
   two lock / unlock its core clock (3.0); one reads every CPU core's Curve Optimizer value (3.2, cpu_smu.c: no fields - the
   service picks the SMU message from its own table, the client cannot name one; read only, no agreement needed). Every other
   method of the design (a curve write, ...) is an unknown method here and is refused like any other unknown name. From 4.0
   (chain A Task 7) four more hold a CPU CO session (burnerd_cpu.c); they take "Core N" and a value, never a message or a mask. Chain C's
   four hardware reads (1.8) and, from 4.2.2 (1.10), nvme_ps_read read only and take no field that names a device or a command */
enum { BDM_NONE, BDM_STATUS, BDM_GPU_CAPABILITIES, BDM_GPU_TELEMETRY,
       BDM_RESET_EVENTS,            /* gpu_reset_events           [pci] [since_boot_s]: the reset watch's events (phase 5) */
       BDM_APPLY_VOLTAGE,           /* gpu_apply_voltage_offset   voltage_offset_mv */
       BDM_APPLY_CLOCK,             /* gpu_apply_clock_offsets    sclk_offset_mhz */
       BDM_APPLY_MEMORY,            /* gpu_apply_memory_clock     mclk_max_mhz */
       BDM_APPLY_POWER,             /* gpu_apply_power_limit      power_limit_w */
       BDM_APPLY_SETTINGS,          /* gpu_apply_settings         any of the four, written together in the design's order */
       BDM_RESET_DEFAULTS,          /* gpu_reset_defaults         back to factory settings */
       BDM_SESSION_BEGIN,           /* tuning_session_begin       the card (pci + ids) [override_lact] [accept_no_return]
                                                                 [memory_clock_up_only]: its start values are remembered */
       BDM_SESSION_HEARTBEAT,       /* tuning_session_heartbeat   session: "the client is still there" */
       BDM_SESSION_END,             /* tuning_session_end         session, restore "start" | "keep" */
       /* the start-up profile (3.0; burnerd_boot.c): kept by the service, applied only when its user's desktop session asks */
       BDM_BOOT_SET,                /* set_boot_profile           the card (pci + ids), name, any of the four values */
       BDM_BOOT_CLEAR,              /* clear_boot_profile         (no fields): no start-up profile any more */
       BDM_BOOT_APPLY,              /* apply_boot_profile         (no fields): apply it now, once per boot, through every guard */
       /* the fan (3.0; burnerd_write.c bd_write_fan): the card (pci + ids), [session]; never override_lact */
       BDM_APPLY_FAN_CURVE,         /* gpu_apply_fan_curve        fan_curve "T:S,..." (every point of the card's curve) and
                                                                 fan_full_c = the temperature where it reaches 100 % (the number
                                                                 the user typed to confirm it) */
       BDM_APPLY_ZERO_RPM,          /* gpu_apply_zero_rpm         zero_rpm true | false [zero_rpm_stop_c] */
       BDM_RESET_FAN,               /* gpu_reset_fan              the card's own fan curve and zero-RPM setting back ("r") */
       /* NVIDIA (3.0, protocol 1.5; burnerd_nvidia.c - untested on real hardware). The offsets go through
          gpu_apply_clock_offsets / gpu_apply_settings (sclk_offset_mhz = the core clock offset, memory_offset_mhz), the power
          limit through gpu_apply_power_limit / gpu_apply_settings, back to factory through gpu_reset_defaults. There is NO
          curve write (Tux Burner's gpu_apply_vf_offsets is an unknown method here): the curve is only read */
       BDM_VF_SNAPSHOT,             /* gpu_vf_snapshot            pci: the voltage / clock curve, READ only */
       BDM_APPLY_LOCK,              /* gpu_apply_locked_core_clock core_lock_min_mhz, core_lock_max_mhz */
       BDM_RESET_LOCK,              /* gpu_reset_locked_core_clock the clock lock removed (NVML's reset) */
       BDM_CPU_CO_READ,             /* cpu_co_read                (no fields): every core's CO, READ only (3.2, protocol 1.6) */
       /* the CPU CO session (4.0 chain A Task 7; burnerd_cpu.c): one session at a time, separate from the GPU's. The client
          names only "Core N" and a value - never a message ID or a core mask (the service builds them from its own table) */
       BDM_CPU_SESSION_BEGIN,       /* cpu_co_session_begin       [co_floor] [ignore_smu_tool] [accept_current] [accept_current_limits (D)] [accept_current_boost (D)] */
       BDM_CPU_SET,                 /* cpu_co_set                 session, core, co [ignore_smu_tool] */
       BDM_CPU_HEARTBEAT,           /* cpu_co_heartbeat           session */
       BDM_CPU_SESSION_END,         /* cpu_co_session_end         session  (always puts the start values back) */
       /* 4.0 chain C (protocol 1.8; burnerd_hwread.c): the CPU hardware reads, READ only, no agreement needed. The client never
          names an address: umc_read takes a channel number, the others take nothing (msr_read: one MSR of the service's own
          list from task 10 on; ec_read never a register) */
       BDM_CPU_PM_READ,             /* cpu_pm_read                (no fields): the PM table, at most one fresh read per user a second */
       BDM_MSR_READ,                /* msr_read                   [msr]: one MSR of the allow-list, or the named list (task 10) */
       BDM_UMC_READ,                /* umc_read                   channel: one memory channel's named UMC registers */
       BDM_EC_READ,                 /* ec_read                    (no fields): the EC's 256 registers, READ only (task 11) */
       /* 4.2.2 (protocol 1.10; burnerd_nvme.c, answered by burnerd_hwread.c): each NVMe drive's power state, READ only */
       BDM_NVME_PS_READ };          /* nvme_ps_read               (no fields): current power state and its rated maximum power, at most one fresh read per user in 5 s */
#define BDM_IS_HWREAD(m) ((m) >= BDM_CPU_PM_READ && (m) <= BDM_NVME_PS_READ)
#define BD_UMC_MAX_CHANNEL 15       /* umc_read's "channel": 0 .. 15 here; the service then checks the CPU's own count */
#define BDM_IS_WRITE(m) (((m) >= BDM_APPLY_VOLTAGE && (m) <= BDM_RESET_DEFAULTS) || (m) == BDM_APPLY_LOCK || (m) == BDM_RESET_LOCK)
#define BDM_IS_SESSION(m) ((m) >= BDM_SESSION_BEGIN && (m) <= BDM_SESSION_END)
#define BDM_IS_BOOT(m) ((m) >= BDM_BOOT_SET && (m) <= BDM_BOOT_APPLY)
#define BDM_IS_FAN(m) ((m) >= BDM_APPLY_FAN_CURVE && (m) <= BDM_RESET_FAN)
#define BDM_IS_CPU(m) ((m) >= BDM_CPU_SESSION_BEGIN && (m) <= BDM_CPU_SESSION_END)
/* (4.0 chain D Task 6) the CPU tuning requests of the SAME CPU session (burnerd_cpu.c, through A's bcp_ext): contract §2 order,
   after A's four (C's block goes between them at the merge). Plain numbers from 64, so the merge of C's block into A's enum cannot
   give two methods one number (A's enum line is not changed; a static assert in burnerd_req.c checks the gap) */
#define BDM_CPU_LIMITS_SET 64       /* cpu_limits_set  session, [ppt_w] [tdc_a] [edc_a] [tctl_c] [ignore_smu_tool]   (Task 11: the PBO limits) */
#define BDM_CPU_BOOST_SET 65        /* cpu_boost_set   session, [boost] [epp] [max_mhz [core]] [ignore_pstate_tool] */
#define BDM_IS_CPU_TUNE(m) ((m) >= BDM_CPU_LIMITS_SET && (m) <= BDM_CPU_BOOST_SET)
#define BD_BOOT_NAME_MAX 48         /* a start-up profile's name: 1 to 48 of letters, digits, space and - _ . + ( ) */
#define BD_TOKEN_LEN 32             /* a session's name: 32 lower-case hex digits, made by the service (getrandom) */

typedef struct {
    int method;                     /* BDM_* */
    int has_pci;
    char pci[16];                   /* "pci": one card by its PCI address (0000:03:00.0); none = every card */
    int wake;                       /* "wake": true = also read a card the kernel has powered down (this wakes it) */
    /* writes: the card's identity, all four required ("vendor_id": "0x1002", ... as gpu_capabilities gives them) */
    unsigned vendor_id, device_id, sub_vendor, sub_device;
    bp_want want;                   /* the values and the three flags */
    int has_session;                /* "session": the tuning session this request belongs to (phase 5) */
    char session[BD_TOKEN_LEN + 1];
    int restore;                    /* tuning_session_end: BD_RESTORE_START or BD_RESTORE_KEEP */
    int accept_no_return;           /* tuning_session_begin: the user confirmed (typed) that this session may have no
                                       automatic return (its start values could not be put back through the checks) */
    int mclk_up_only;               /* tuning_session_begin (3.1.0): "memory_clock_up_only": true - for the whole session the
                                       service refuses a highest memory clock below the session's start value and going
                                       back to factory settings ("below-start"; Find best VRAM speed's own sessions) */
    long since_boot_s;              /* gpu_reset_events: only events since this many seconds after the PC started (0 = all) */
    int has_name;                   /* set_boot_profile: "name", the profile's name (shown only; never a file name) */
    char name[BD_BOOT_NAME_MAX + 1];
    /* the fan (3.0) */
    int fan_n;                      /* gpu_apply_fan_curve: the points of "fan_curve" */
    bf_pt fan[BF_MAX_PTS];
    int fan_full_c;                 /* ... "fan_full_c": the typed confirmation (BF_NONE = not given) */
    int has_zero, zero_rpm;         /* gpu_apply_zero_rpm: "zero_rpm" */
    int zero_stop_c;                /* ... "zero_rpm_stop_c" (BF_NONE = leave it) */
    /* the CPU CO session (4.0, Task 7): plain whole numbers only */
    int co_core;                    /* cpu_co_set "core": "Core N" as cpu_co_read lists it, 0 .. 255 */
    int co_value;                   /* cpu_co_set "co": -50 .. 50 here (the service refuses a positive value and anything
                                       outside the session's floor / cap itself) */
    int has_co_floor, co_floor;     /* cpu_co_session_begin "co_floor": -50 .. 0; it can only make cpu.conf's floor stricter */
    int ignore_smu_tool;            /* begin / set "ignore_smu_tool": the user saw the warning that another SMU program runs and
                                       chose to carry on (true / false) */
    int accept_current;             /* (4.0 Task 8 fix round 1) begin "accept_current": the user saw that the CPU may still have the
                                       last session's test CO values (cpu-co-not-reset) and chose to keep the current values as the
                                       start values (true / false) */
    /* 4.0 chain C */
    int has_channel, channel;       /* umc_read: "channel", 0 .. BD_UMC_MAX_CHANNEL (required) */
    int has_msr;                    /* msr_read (task 10): "msr", "0x" + 1 .. 8 hex digits, only an MSR of cpu_hwread.c's allow-list */
    unsigned msr;                   /* ... the MSR (0 with has_msr 0 = the named list) */
    /* (4.0 chain D Task 6) cpu_limits_set (Task 11) and cpu_boost_set; plain whole numbers and words only */
    int has_lim[CS_LIM_N], lim[CS_LIM_N];   /* cpu_limits_set "ppt_w" 1..5000, "tdc_a" / "edc_a" 1..2000, "tctl_c" 30..115 */
    int has_boost, boost;           /* cpu_boost_set "boost": true / false */
    char epp[CPW_EPP_MAX];          /* "epp": a word as cpw_ps_epp_word_ok takes it ("" = not asked) */
    int has_max, max_mhz;           /* "max_mhz": 100 .. 10000, the highest clock of "core" (none: of every core, in order) */
    int has_core;                   /* "core" was given (cpu_boost_set: Core N as cpu_topo numbers it; co_core holds it) */
    int ignore_pstate_tool;         /* the user saw that another program changes the kernel's power settings and chose to carry on */
    int accept_current_limits;      /* (chain D Task 12 fix round 1, I-3) begin "accept_current_limits": the user saw that a PBO limit may still read the
                                       last session's test value (cpu-limits-not-reset) and chose to keep the current limits as the start values. Only
                                       this field accepts the current limits and clears the limits evidence (cpu-limits-prev); accept_current does not */
    int accept_current_boost;       /* (chain D final review M-3) begin "accept_current_boost": the boost evidence's own answer. It is the only answer that
                                       clears a cpu-boost-prev that is damaged (accept_current clears one that can be read, after its own question) */
} bd_request;
enum { BD_RESTORE_NONE, BD_RESTORE_START, BD_RESTORE_KEEP };

/* 0 = *rq is a request; -1 = refused, err holds the sentence for the answer. line need not be NUL-terminated and may
   hold any bytes; len must not count the newline */
int bd_parse(const char *line, size_t len, bd_request *rq, char *err, size_t errn);
const char *bd_method_name(int method);
/* the settings file's text (changed in place): "allowed_uids = 1000, 1001" (at most max users) and, once accepted,
   "agreement = V". Returns how many users (0 = nobody), or -1 when the file must not be trusted (why says why; file
   names it). *agreement = V, or 0 */
int bd_parse_settings(char *buf, unsigned *uids, int max, int *agreement, const char *file, char *why, size_t n);
/* (3.3, Task 6) the CPU file /etc/srs-burner/cpu.conf: "cpu_agreement = V" and "cpu_co_floor = N" (each at most once, N from
   -50 to 0), and four keys reserved for 4.0's chain D - cpu_ppt_max, cpu_tdc_max, cpu_edc_max, cpu_tctl_max - each at most
   once as a whole number, their values ignored here, so this parser trusts a cpu.conf D wrote. Anything else: the file is not
   trusted. buf is changed in place (and must not hold a NUL: the service refuses such a file before it gets here).
   *agreement = V, or 0; *floor = N, or BP_CPU_FLOOR_DEFAULT with *floor_set = 0. 0 = trusted; -1 = not (why says which line
   and names file). A new file, because 3.2 services refuse any key they do not know in the two old ones */
int bd_parse_cpu_conf(char *buf, int *agreement, int *floor, int *floor_set, const char *file, char *why, size_t n);
/* is the version read from cpu.conf the one this build needs (need = BD_CPU_AGREEMENT_VERSION)? 1 = yes; 0 = no, why =
   "the CPU agreement is not accepted" (none) or "not accepted (version A; this build needs N)" */
int bd_cpu_agreement_ok(int accepted, int need, char *why, size_t n);
/* the text of cpu.conf with the line of key set to value (NULL = removed; a missing line is added last). Every other line stays
   byte for byte - chain D's four limit lines included. Writes at most outn bytes (no NUL) to out and returns their count,
   or -1 when out is too small. bd_cpu_conf_put in srs_burnerd.c reads the file under the trust checks, calls this, and writes */
int bd_cpu_conf_edit(const char *in, size_t inlen, const char *key, const char *value, char *out, size_t outn);

/* ==== chain D (4.0 CPU writes, Task 5): the four PBO limit keys of cpu.conf - appended; bd_parse_cpu_conf above is A's and unchanged ==== */
/* the defaults (design 5.3) and the floors in code (owner Q-D4): a cpu_*_max below its floor is refused; BD_LIM_TCTL_PARSE_MAX is
   the bound --set-limit and the parser check for Tctl (the service checks the fused Tjmax itself when a CPU session begins) */
#define BD_LIM_DEFAULT_PPT 1000
#define BD_LIM_DEFAULT_TDC 500
#define BD_LIM_DEFAULT_EDC 500
#define BD_LIM_TCTL_PARSE_MAX 115
#define BD_LIM_PARSE_MAX 1000   /* the top of PPT / TDC / EDC (W, A, A) in the file and for --set-limit; cs_lim_arg's row says the same */
#define BD_LIM_FLOOR_PPT 40
#define BD_LIM_FLOOR_TDC 30
#define BD_LIM_FLOOR_EDC 40
#define BD_LIM_FLOOR_TCTL 60
typedef struct { int lim_max[CS_LIM_N], lim_set[CS_LIM_N]; } bd_cpu_lim;
/* per limit (CS_LIM_*): the default (W, A, A; Tctl 0 = "no line": the fused Tjmax, read when a session begins),
   the floor, the cpu.conf key ("cpu_ppt_max" ...) and the --set-limit name ("cpu-ppt-max" ...); unknown which: 0 / NULL */
int bd_lim_default(int which);
int bd_lim_floor(int which);
const char *bd_lim_key(int which);
const char *bd_lim_name(int which);
/* the text of cpu.conf with only D's four keys read (A's parser has already refused repeats and unknown keys): a whole number that
   goes through cs_lim_arg (PPT, TDC, EDC: 10 to 1000) or lies in 60 .. 115 (Tctl), and is not below its floor. l->lim_max = the value
   or the default, l->lim_set = 1 when the file holds the key. buf is NOT changed and must be the text as read: A's
   bd_parse_cpu_conf cuts its buffer at the newlines, so call bd_cpu_conf_unsplit after it. 0 = fine, -1 = not (why) */
int bd_parse_cpu_conf_lim(const char *buf, bd_cpu_lim *l, const char *file, char *why, size_t n);
/* puts the newlines back in a buffer of got bytes that bd_parse_cpu_conf has cut (it ends each line with a NUL; the text had no NUL) */
void bd_cpu_conf_unsplit(char *buf, size_t got);

#endif
