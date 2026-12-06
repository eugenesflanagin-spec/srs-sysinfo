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

#include <stddef.h>

#define BD_MAX_LINE 65536           /* the longest request line, without its newline */

/* the methods of this version. Four only read; six change an AMD card (design 2.10, phase 3); three hold a tuning
   session (phase 5); three keep the start-up profile (3.0 profiles); three change the card's fan (3.0: the OverDrive fan
   curve and zero RPM, never while LACT runs or is set to start - they take no "test anyway"); one reads an NVIDIA card's curve and
   two lock / unlock its core clock (3.0); one reads every CPU core's Curve Optimizer value (3.2, cpu_smu.c: no fields - the
   service picks the SMU message from its own table, the client cannot name one; read only, no agreement needed). Every other
   method of the design (a curve write, a CO write, ...) is an unknown method here and is refused like any other unknown name */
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
       /* 4.0 chain C (protocol 1.8; burnerd_hwread.c): the CPU hardware reads, READ only, no agreement needed. The client never
          names an address: umc_read takes a channel number, the others take nothing (msr_read: one MSR of the service's own
          list from task 10 on; ec_read never a register) */
       BDM_CPU_PM_READ,             /* cpu_pm_read                (no fields): the PM table, at most one fresh read per user a second */
       BDM_MSR_READ,                /* msr_read                   [msr]: one MSR of the allow-list, or the named list (task 10) */
       BDM_UMC_READ,                /* umc_read                   channel: one memory channel's named UMC registers */
       BDM_EC_READ };               /* ec_read                    (no fields): the EC's 256 registers, READ only (task 11) */
#define BDM_IS_HWREAD(m) ((m) >= BDM_CPU_PM_READ && (m) <= BDM_EC_READ)
#define BD_UMC_MAX_CHANNEL 15       /* umc_read's "channel": 0 .. 15 here; the service then checks the CPU's own count */
#define BDM_IS_WRITE(m) (((m) >= BDM_APPLY_VOLTAGE && (m) <= BDM_RESET_DEFAULTS) || (m) == BDM_APPLY_LOCK || (m) == BDM_RESET_LOCK)
#define BDM_IS_SESSION(m) ((m) >= BDM_SESSION_BEGIN && (m) <= BDM_SESSION_END)
#define BDM_IS_BOOT(m) ((m) >= BDM_BOOT_SET && (m) <= BDM_BOOT_APPLY)
#define BDM_IS_FAN(m) ((m) >= BDM_APPLY_FAN_CURVE && (m) <= BDM_RESET_FAN)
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
    /* 4.0 chain C */
    int has_channel, channel;       /* umc_read: "channel", 0 .. BD_UMC_MAX_CHANNEL (required) */
    int has_msr;                    /* msr_read (task 10): "msr", "0x" + 1 .. 8 hex digits, only an MSR of cpu_hwread.c's allow-list */
    unsigned msr;                   /* ... the MSR (0 with has_msr 0 = the named list) */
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

#endif
