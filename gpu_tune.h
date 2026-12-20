/* gpu_tune.h - GPU Tuning (SRS Burner), the window's and command line's side: what a graphics card is set to right
 * now (voltage offset, clock offset, memory clock, power limit), the limits, SRS's GPU service and LACT; and, from SRS
 * 3.0 phase 4 on, asking that service for a change.
 *
 * The window and the command line never write to a graphics card themselves. Changing a setting is the job of
 * srs-burnerd, SRS's own root service (srs_burnerd.c), which holds every hard safety check. This file:
 *   - reads the kernel's files under /sys (the amdgpu OverDrive table, hwmon), through burner_card.c;
 *   - asks srs-burnerd's socket its two read questions ("status", "gpu_capabilities");
 *   - sends a change ONLY through gtune_send: one request, built here from a bp_want (gpu_apply_settings or
 *     gpu_reset_defaults, the card named by PCI address and its four PCI ids), only after the caller showed the
 *     per-change warnings (burner_warn.c) and the user confirmed them, and only when this user has accepted the GPU
 *     tuning agreement (gtune_agreement_get). Nothing else in SRS's window or command line opens the socket;
 *   - reads whether LACT is running (a file and a process name) and LACT's saved settings file. LACT's service is never
 *     contacted and its file is never written ("Go back to LACT's settings" runs LACT's own command as the user,
 *     gtune_lact_reapply);
 *   - shows "how it was" for "Go back to how it was": the card's values right before SRS's first change since the PC
 *     started, which SRS's GPU service keeps (3.0 phase 5; gtune_start_get reads them from gpu_capabilities);
 *   - holds a tuning session for the window (gtune_session_*): begun before the window's first change, a heartbeat every
 *     5 s, ended ("keep") when the window closes; if the window dies, the service puts the session's start values back;
 *   - keeps a copy of LACT's settings file before a change (~/.local/share/srs/lact-backups, the "LACT fingerprint",
 *     design 4.7) and says when the file changed after SRS's last change (gtune_lact.changed).
 * Tux Burner's socket is no longer asked (3.0: SRS Burner replaces it).
 *
 * Tests: SRS_TEST_SYSFS_ROOT=<dir> is put in front of /sys, /proc, /run, /etc and /usr (a made-up card);
 * SRS_BURNERD_SOCKET=<path> names the socket (a test build of srs-burnerd or a mock), honoured only together with
 * SRS_TESTING=1. In a test with no socket named,
 * the real socket is NOT used; and in the GUI tests (their private bus, SRS_TEST_PRIVATE_BUS, or SRS_TEST_ALIGN_DUMP)
 * without a test root nothing real is read at all: not the card, not the service, not LACT's file. In any test mode
 * LACT's command is never run: only a stand-in named lact found first on PATH, and never a program installed on the
 * system (anything under /usr, /bin, /sbin, /lib*, /opt, /snap, /var/lib/flatpak, /nix, or the same file as /usr/bin/lact).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_TUNE_H
#define GPU_TUNE_H

#include "sec.h"
#include "burner_fan.h"
#include "burner_plan.h"

#include <limits.h>
#include <stdio.h>

#define GTN_MAXGPU 8
#define GTN_NONE INT_MIN            /* a number the card, the service or LACT does not give */

/* the values a change is about: [0] voltage offset mV, [1] core clock offset MHz, [2] highest memory clock MHz, [3] power
   limit W (GTN_NONE = not known) */
enum { GTV_VO, GTV_SCLK, GTV_MCLK, GTV_POWER, GTV_N };

/* SRS's GPU service (srs-burnerd), as seen from here */
enum { GSD_ABSENT,                  /* no socket: not set up, or not running */
       GSD_DOWN,                    /* a socket file, but nobody answers the connection */
       GSD_DENIED,                  /* the service does not serve this user (or is not set up for anybody) */
       GSD_BAD,                     /* no answer in time, or an answer SRS does not understand */
       GSD_OLD,                     /* answers, but speaks another protocol version */
       GSD_RUNNING,
       GSD_UNCHECKED };             /* tests: a made-up /sys with no socket named - the real one is not asked */

typedef struct {
    char card[16], pci[16], driver[24], name[128];
    unsigned vendor_id, device_id, sub_vendor, sub_device, revision;
    const char *vendor;             /* "amd", "nvidia", "intel", "other" */
    int asleep;                     /* powered down by the kernel: nothing that would wake it was read */
    int od;                         /* OverDrive table: 1 = read (a voltage offset; RDNA 4: a core clock offset, RDNA 3:
                                       the highest core clock), 2 = an older layout SRS does not handle yet (clock and
                                       voltage points), 0 = none, -1 = there but not readable */
    int vo_mv, sclk_off_mhz, mclk_max_mhz;            /* now on the card (sysfs) */
    int mclk_min_mhz;                                 /* the card's lowest memory clock (OD_MCLK "0:"): the memory clock's floor */
    int sclk_max_mhz;                                 /* RDNA 3: the highest core clock (it has no offset) */
    int r_vo[2], r_sclk[2], r_mclk[2];                /* the driver's own range (OD_RANGE) */
    int r_sclk_abs[2];                                /* RDNA 3: the range of the highest core clock */
    int cap_w, cap_min_w, cap_max_w, cap_default_w;   /* power limit (hwmon) */
    double edge_c, junction_c, power_w, clock_mhz, vddgfx_mv, fan_rpm;   /* live; -1 = not available */
    int edge_crit_c, junction_crit_c, mem_crit_c;     /* 3.1: the card's own critical temperatures (hwmon tempN_crit of the
                                                         sensor labelled edge / junction / mem), -1 = none or not believable */
    /* srs-burnerd's view of this card (its gpu_capabilities answer) */
    int svc;                        /* the service lists this card */
    int svc_floor_mv, svc_suggest_floor_mv;           /* the lowest voltage offset it will write; the deepest it suggests */
    int svc_ceiling_mhz, svc_suggest_cap_mhz;         /* the highest core clock offset it will write; the suggested cap */
    char svc_floor_source[24], svc_ceiling_source[24];
    char svc_limits_error[200];     /* the service's limits file cannot be used ("" = fine) */
    int svc_allow_lact;             /* the administrator allows "test anyway" while LACT runs (allow_lact_override) */
    int svc_start_known;            /* the service knows "how it was" for this card (this boot): svc_start */
    int svc_start[GTV_N];
    char svc_session[16];           /* the card's tuning session: "none", "yours" (this user's), "other", "returning" */
    int svc_reset_wait_s;           /* the kernel reported a reset of this card: changes wait this long (0 = none) */
    char svc_auto_return[16];       /* would a tuning session begun now have its automatic return: "yes", "test-anyway" (only
                                       when begun with "test anyway"), "no" (svc_auto_why says why), "" = not known */
    char svc_auto_why[1200];
    /* NVIDIA (3.0; UNTESTED on real cards): only from SRS's GPU service (its gpu_capabilities "nvidia" block): SRS's
       window and command line never load NVIDIA's libraries themselves. The power limit goes into cap_* above */
    int nv;                         /* 1 = the service reads this card through NVML; -1 = it cannot (nv_why); 0 = not known */
    char nv_why[300], nv_name[64];   /* (as long as the service's own reason can be) */
    int nv_core, nv_r_core[2];      /* the core clock offset (MHz) and NVML's range */
    int nv_mem, nv_r_mem[2];        /* the memory clock offset (MHz) and NVML's range */
    int nv_clk[2];                  /* the lowest and highest supported core clock (a clock lock stays inside) */
    int nv_lock[2];                 /* the core clock lock SRS's service set in this boot (GTN_NONE = none it knows of) */
    int nv_core_ceiling, nv_core_cap, nv_mem_ceiling;   /* SRS's NVIDIA limits, as the service reports them */
    int nv_writable;                /* the service lists the card as writable */
    long long nv_reasons;           /* NVML's clock event reasons now (-1 = not known) */
    int svc_start_nv[3];            /* "how it was" on an NVIDIA card: [0] memory clock offset, [1..2] SRS's lock (GTN_NONE = none) */
    /* LACT's saved values for this card: the active profile, else the base section */
    int lact_have;
    int lact_vo, lact_sclk, lact_mclk_max, lact_cap_w;
    int lact_matches;               /* 1 the card is at these values, 0 it is not, -1 nothing to compare */
} gtune_gpu;

/* 3.1: the searches' temperature limit as the window remembers it (SRSDEF.ini "Search Temperature Limit"; default
   BS_DEF_LIMIT_C, 50..110) - shared by the four search pages and Quick tune. set: 0 = saved */
int  gtune_search_limit_get(void);
int  gtune_search_limit_set(int c);
/* 3.1 (the owner's request): the highest temperature limit a search may use on this card: the card's own critical
   temperature (hwmon tempN_crit) of the sensor GPU Burnin watches (the hotspot / junction, else the edge) minus 5 C, at
   most 110 C (GPU Burnin's own highest); 100 C when the card reports no critical temperature or it gives less. *crit
   (may be NULL): that critical temperature (-1 = none); *sensor: "hotspot (junction)" / "edge" */
#define GTR_HIGH_LIMIT_MAX 110
#define GTR_CRIT_MARGIN 5
int  gtr_limit_max(const gtune_gpu *g, int *crit, const char **sensor);   /* (gpu_tune_run.c) */
/* the memory sensor's limit for a search at limit (the VRAM speed search: GPU Burnin watches the memory's own sensor only
   with its VRAM load): the same rule against the memory's own critical temperature - above 100 C it is capped at the
   memory's critical temperature minus 5 (never below 100); otherwise the limit itself */
int  gtr_mem_limit(const gtune_gpu *g, int limit);

typedef struct {
    int installed;                  /* the service's program is on this system */
    char program[200];
    int state;                      /* GSD_* */
    int silent;                     /* 4.3: the socket is there but no whole answer came in time, now or a moment ago (GSD_BAD;
                                       asked again after half a minute): the service may still be starting */
    char socket[108], msg[400];     /* msg: the service's own words when it refused, or why it could not be asked */
    char code[32];                  /* its refusal code: not-set-up, not-allowed, bad-settings */
    char version[32], build[32], mode[24];   /* mode: "tuning" (changes allowed) or "read-only" (locked) */
    char locked_code[32], locked[400];       /* why changes are locked ("" = they are not) */
    int proto_major, proto_minor;
    int test_build;                 /* the service is srs-burnerd's test build (tests only) */
    char missing[200];              /* abilities tuning will need that this service does not have yet, "" = none */
    int has_nvidia;                 /* the service lists nvidia-tuning-v1 (3.0) */
    int gpu_count;
    /* 3.0 phase 5: the open tuning session (one at a time), the last automatic return, the reset watch */
    int sess_have, sess_yours, sess_owner, sess_age_s, sess_timeout_s, sess_quiet_s, sess_return_in_s;
    char sess_state[16], sess_pci[16];   /* "open", "given-up", "return-due", "returning" */
    int sess_auto_return, sess_override, sess_tries, sess_gives_up_s, sess_postponed;   /* begun without an automatic return: auto_return 0 */
    char sess_auto_why[400], sess_wait_why[600];   /* why it has none; what the return waits for (tries > 0) */
    int ret_have, ret_ok, ret_ago_s;
    char ret_pci[16], ret_msg[1600];
    char ret_sid[24];               /* the public id of the session that return was of ("" = an older service: none) */
    int rw_listening, rw_quiet_s;
    long rw_seen, rw_resets, rw_lost;
    char rw_source[120], rw_why[200];
    /* 3.0: the start-up profile the service keeps (status "boot_profile"), and whether this start of the service found
       that the PC went down without shutting down after SRS had changed a card ("unclean_shutdown"; RTM review: no boot id).
       boot_skipped: the service skips the start-up profile in this start because of that (it stays on) */
    int boot_have, boot_on, boot_yours, boot_done, boot_skipped;
    char boot_name[64], boot_pci[16], boot_why[400], boot_last[400];
    unsigned boot_vid, boot_did, boot_svid, boot_sdid;
    int boot_v[GTV_N];
    int unclean;
    /* 3.0 RTM (owner F6): CoolerControl and the graphics cards' fans as the service decides it (status "coolercontrol"; only
       the service can read CoolerControl's settings, mode 0600): "none", "reads-only", "controls", "unknown"; "" = not said
       (an older service, or no answer: the fan stays blocked while CoolerControl runs) */
    char cc_state[16], cc_devices[200], cc_text[1200];
} gtune_svc;

typedef struct {
    int running;                    /* LACT's socket file is there and a lact process is alive */
    int config_read;                /* the settings file was read */
    char config[200], sha256[65];
    int has_profile;
    char profile[64];               /* the active profile's name */
    int auto_switch;                /* LACT switches profiles by itself */
    int apply_timer;                /* its apply_settings_timer in seconds (0 = LACT puts every change back at once), -1 = not in the file */
    /* the LACT fingerprint (design 4.7): before a change SRS keeps a copy of the file; changed = it differs from the copy
       made at SRS's last change of this boot (SRS never writes it: LACT, or somebody, changed it) */
    int changed;
    char backup[200];               /* that copy, as ~/.local/share/srs/lact-backups/config-DATE.yaml ("" = none this boot) */
    char diff[700];                 /* a few lines: "- old" / "+ new" */
} gtune_lact;

typedef struct {
    int ngpu;
    int testmode;                   /* a test without a made-up /sys: the real card, service and LACT were NOT read */
    gtune_gpu gpu[GTN_MAXGPU];
    gtune_svc svc;
    gtune_lact lact;
} gtune_status;

/* read everything (never writes; bounded waits). wake: also read a card that is asleep (this wakes it) */
void gtune_read(gtune_status *st, int wake);
/* 3.2 (the Core Cycler's CO column, design section 13): every CPU core's Curve Optimizer value, asked of SRS's GPU service
   (its one CPU request, cpu_co_read; read only, no agreement) - or read directly when SRS itself runs as root. First the
   checks that need no root (cpu_smu.c cs_precheck: the ryzen_smu driver, the CPU family). Bounded wait (~3 s); never
   writes anything itself. In any test mode only a made-up tree and a test socket are used, else nothing is asked
   (COS_NOT_ASKED). Blocking: the window calls it from a thread of its own */
struct cs_read_s;
void gtune_cpu_co(struct cs_read_s *out);
/* 3.2 review: is a known SMU writer running (ZenTune, ZenSMU, RyzenAdj, ryzen_monitor, ...; cpu_smu.c cs_busy_program over
   /proc, or the made-up root's in a test)? 1 = yes, name says which; 0 = none seen (or a test without a made-up root) */
int gtune_cpu_co_writer(char *name, size_t n);
/* 4.0 (A-SHARED): one request line to srs-burnerd at socket sock, one answer line back (malloc'd in *reply, without the
   newline; free it; at most 256 KiB, BD_REPLY_MAX). req must end in "\n". It has NO test-mode guard of its own: pass
   st->svc.socket from gtune_read, which follows SRS's test-socket rule (never the real service in a test). It blocks for
   up to wait_ms: never call it from the GTK main thread. 0 = an answer is in *reply; -1 no socket; -2 nobody answers;
   -3 no (whole) answer within wait_ms; -4 the request was sent, then no whole answer came in time (a change may or may
   not have been made) */
int  gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply);
/* 3.0 RTM final fixes (p1-F12 / p2-F15): wake applies to the card at PCI address wake_pci only (NULL or "" = every card) */
void gtune_read_pci(gtune_status *st, int wake, const char *wake_pci);
/* the card shown by default: the first one with tuning controls, else the first; -1 = no graphics card */
int  gtune_pick(const gtune_status *st);
int  gtune_find_pci(const gtune_status *st, const char *pci);
/* could a setting be changed from here, as far as the service and the card go? 1 = yes; 0 = no, why says the first
   thing missing (the user's own agreement is checked separately: gtune_agreement_get) */
int  gtune_can_write(const gtune_status *st, int idx, char *why, size_t n);
/* (third Fable check L5) the card's tuning-session states in which nothing may change it, whoever asks (SRS's GPU
   service or Apply through LACT): another user's session is open, the service is putting a session's start values back
   ("returning"), the wait after a GPU reset. 1 = blocked (why: the same words as gtune_can_write), 0 = none of them */
int  gtune_session_block(const gtune_status *st, int idx, char *why, size_t n);
/* the page / "gpu-tune status" text: one card (idx) or every card (idx < 0) */
void gtune_render(srs_out *o, const gtune_status *st, int idx);
/* "gpu-tune status --json": one object per card */
void gtune_json(FILE *f, const gtune_status *st, int idx);
/* the [gpu-tuning] item (Benchmarks & Stress > GPU Tuning) */
void gtune_section(srs_out *o);
/* "burner plan": what SRS's GPU service would write for these values on the card at pci ("" = the default card), in
   the service's own order, by the service's own checks (burner_plan.c), with the limits the service reports (else its
   limits file, else the defaults). Nothing is written, nothing is sent to the service but the two read requests.
   Returns 0 the service would write it (or nothing needs writing), 1 it would refuse, 2 no such card */
int  gtune_plan(FILE *f, int json, const char *pci, const bp_want *w, int wake);

/* ------------------------------------------------------------------ 3.0 phase 4: changes, through srs-burnerd only */

/* the one-time GPU tuning agreement of this user (burner_agree.h), in SRSDEF.ini "GPU Tuning Agreement = V, DATE".
   get: the version accepted (BURNER_AGREEMENT_VERSION = the current text; an older one counts as not accepted), 0 = none;
   date (may be NULL) gets the day it was accepted. set: write it with today's date (0 ok, -1 not written); withdraw: remove */
int  gtune_agreement_get(char *date, size_t n);
int  gtune_agreement_set(void);
/* 3.0: Options > Show expert GPU pages (burner_expert.h BE_EXPERT_VERSION, SRSDEF.ini "Expert GPU Pages"): get = the version
   accepted (0 = off, or an older paragraph), set = on (0 = stored), withdraw = off */
int  gtune_expert_get(char *date, size_t n);
/* the user's SRSDEF.ini ($XDG_CONFIG_HOME/srs or ~/.config/srs): the window watches it for "burner expert off" */
const char *gtune_ini_path(char *b, size_t n);
int  gtune_expert_set(void);
int  gtune_expert_withdraw(void);
int  gtune_agreement_withdraw(void);
/* paragraph i of the agreement text (burner_agree.h): its text, *head its bold lead-in ("" = none); NULL after the last */
const char *gtune_agreement_par(int i, const char **head);
/* 4.0 (A-T9): the settings file's strict version reader and careful writer for another key (cpu_tune.c's "CPU Tuning Agreement"): get =
   the version of "KEY = V, DATE" (0 = none / no version; date may be NULL), put = write "KEY=value" (NULL = remove it): 0 written, -1 not */
int  gtune_ini_ver_get(const char *key, char *date, size_t n);
int  gtune_ini_put(const char *key, const char *value);

/* "Modified from stock" (design 4.5), from the card's own values, whoever set them: 1 = modified (b names what differs
   and, when known, who set it), 0 = factory settings, -1 = not known (no OverDrive table, asleep). The factory memory
   clock is not known (the driver does not show it), so only voltage, core clock offset and power limit are judged */
int  gtune_badge(const gtune_status *st, int idx, char *b, size_t n);
/* the same for the card at PCI address pci, from the card's own files and LACT's file only (the GPU section of a saved
   report: SRS's GPU service is not asked) */
int  gtune_badge_pci(const char *pci, char *b, size_t n);

#define GTUNE_ERR_MAX 2400   /* (R4) as long as srs-burnerd's fan answer (burnerd_write.c: msg[2400]); every copy of a service sentence holds it whole */
typedef struct {
    int ok;                         /* 1 = the service made the change (or found nothing to change) */
    int sent;                       /* the request reached the service */
    int unknown;                    /* sent, but no whole answer came in time: SRS cannot say whether the card changed */
    char code[32];                  /* the service's refusal code (foreign-value, lact-running, asleep, ...), or SRS's own:
                                       no-service, no-agreement-user, timeout */
    char error[GTUNE_ERR_MAX];      /* the service's own sentence, unchanged (R4: as long as srs-burnerd's fan answer) */
    char words[700];                /* the same in plain words (burner_warn.c bw_refusal_words), "" on success */
    int before[GTV_N], after[GTV_N];   /* as the service read the card (GTN_NONE = not given) */
    int changed;                    /* the service wrote something */
    int nv_before[3], nv_after[3];  /* NVIDIA (3.0): the memory clock offset and SRS's clock lock (min, max), GTN_NONE = none */
    char note[2000];                /* the service's remark (what the commit sent along, ...) */
    int partial;                    /* (3.0, NVIDIA) values and a clock lock as two requests: the values were written, the lock
                                       refused - after[] holds what the card reads (3.0 phase 11 triple check) */
} gtune_result;

/* send one change to srs-burnerd: w->reset = gpu_reset_defaults, else gpu_apply_settings with the values w names and the
   three flags it sets; session (may be NULL) = the tuning session it belongs to (gtune_session_begin). The CALLER must
   have shown the warnings of burner_warn.c and had them confirmed; this function only checks that this user accepted
   the agreement and that the service runs, keeps a copy of LACT's settings file (gtune_lact_backup), then waits up to
   30 s for the answer (the service waits for another change first). The service notes "how it was" itself.
   Returns 0 = ok, 1 = refused or failed (r says why), 2 = not sent */
int  gtune_send(const gtune_status *st, int idx, const bp_want *w, const char *session, gtune_result *r);
/* would the service refuse w on card idx, by its own checks (gtune_plan, nothing sent but the two read questions)?
   0 = it would write it (or nothing needs writing), 1 = refused (code, msg: the service's words), 2 = no card */
int  gtune_plan_check(const gtune_status *st, int idx, const bp_want *w, char *code, size_t cn, char *msg, size_t mn);
/* Save for LACT: may these values go into a file for LACT? Tested like a change by SRS itself, as if LACT did not run
   and with NO confirmation flag: the card's ranges, SRS's floor and ceiling, no raised voltage, no power limit above
   factory, no clock offset above the suggested cap. A card that is asleep cannot be tested (its ranges are not read).
   0 = every value passed; 1 = refused (code, msg); 2 = the card is not there */
int  gtune_export_check(const gtune_status *st, int idx, const bp_want *w, char *code, size_t cn, char *msg, size_t mn);
/* (owner F1, "Limits and LACT...") the limits a change of card idx is checked with now, and where they came from (*from:
   "SRS's GPU service", its limits file, or the defaults). 1 = no usable limits (why): every change is refused */
int  gtune_limits_now(const gtune_status *st, int idx, bp_limits *L, char *why, size_t wn, const char **from);
/* one limit change as srs-burnerd --set-limit takes it, as an argv (never a shell): [pkexec] program --set-limit NAME=VALUE
   [--i-accept-the-risk] (pkexec NULL: the window runs as root, the program itself). which: BP_LIM_*; the value is
   formatted here as a whole number (its default as NAME=default). A value past the limit's default (bp_limit_loosens)
   needs risk = 1 (the typed confirmation was given) and gets --i-accept-the-risk; a stricter one never gets it.
   argv needs 7 places; spec holds NAME=VALUE (40 bytes). Returns the number of words, -1 = a value outside srs-burnerd's
   bounds or a program that is not an absolute path, -2 = loosening without the typed confirmation: nothing to send */
int  gtune_limit_argv(const char *pkexec, const char *program, int which, int value, int risk, char *spec, size_t sn,
                      const char **argv, size_t max);
/* what one such call did, in plain words: exit is its exit status (WEXITSTATUS; -1 = it could not be started), via_pkexec
   = it ran through pkexec (126 / 127 are then pkexec's: the password was not given), out / err its output. 0 = changed */
int  gtune_limit_result(int exit, int via_pkexec, const char *out, const char *err, char *b, size_t n);
/* LACT's settings file, read again now (read only): has it a profile named name? key: LACT's own spelling of the
   "gpus:" key want (bpf_lact_key of the profile: ids and PCI address; "" = it has none); *other (may be NULL): it has a
   key of another card at the same address (RTM review L74). 0 = no (also: no LACT file); 1 = yes; -1 = SRS cannot tell
   (why): the file cannot be read, or is not written the way LACT writes it */
int  gtune_lact_name_taken(const char *name, const char *want, char *key, size_t kn, int *other, char *why, size_t wn);
/* the owner's decision of 2026-11-28: the fan block of the card's entry (key want) in LACT's MAIN settings, read again
   now (read only; bpf_lact_fan_block). 1 = copied into out; 0 = none (also: no LACT file); -1 = SRS cannot tell */
int  gtune_lact_fan(const char *want, char *out, size_t n);

/* "how it was": the card's values right before SRS's first change since the PC started (this boot), as SRS's GPU service
   keeps them (gpu_capabilities "start_values"). 1 = known (v[GTV_*]), 0 = not known */
int  gtune_start_get(const gtune_gpu *g, int v[GTV_N]);

/* ------------------------------------------------------------------ 3.0: NVIDIA (UNTESTED on real cards) */
/* is this an NVIDIA card (vendor 0x10de)? */
int  gtune_is_nvidia(const gtune_gpu *g);
/* "Go back to how it was" on an NVIDIA card, as one change: the start values that differ from the card now (core and memory
   clock offsets, power limit, SRS's clock lock: put back, or removed when there was none). A start power limit above
   factory (another program's) is left out: skipped says so ("" = nothing left out). 1 = known (w filled; it may name
   nothing), 0 = not known */
int  gtune_nv_start_want(const gtune_gpu *g, bp_want *w, char *skipped, size_t n);
/* the NVIDIA card's voltage / clock curve, READ only (the service's gpu_vf_snapshot). Returns the number of points (at most
   max: mv[], mhz[]), -1 = not readable (why); *shaped 1 = another program shaped it, 0 = not, -1 = not known */
int  gtune_nv_curve(const gtune_status *st, int idx, double *mv, double *mhz, int max, int *shaped, char *why, size_t n);
/* NVML's clock event reasons as "power, temperature" ("" = none, or not known) */
void gtune_nv_reasons(long long mask, char *b, size_t n);

/* "burner events": the reset watch of SRS's GPU service (gpu_reset_events), as text or the service's JSON; pci "" = all
   cards. 0 = shown, 1 = the service could not be asked */
int  gtune_events(FILE *f, int json, const char *pci);
/* the window's tuning session (3.0 phase 5). begin: before the first change (0 = open; 1 = refused, msg says why in the
   service's words; 2 = not sent); heartbeat: every 5 s (0 = still open; 1 = the service ended it - msg says how, open
   is 0 then); end: restore_start 0 = keep the card as it is, 1 = the session's start values back (0 = done).
   begin's override_lact: LACT runs and the user ticked "Test anyway" (the return then uses it too); accept_no_return:
   the user typed that this session may have no automatic return (the service refuses the session without it then:
   "no-auto-return") */
typedef struct {
    int open;
    int answered;                   /* the last heartbeat was answered "open" by the service (3.0 triple check: a step
                                       passes only after such an answer; a slow, absent or refused answer leaves it 0) */
    int no_return;                  /* begun without an automatic return (accept_no_return): the window says so plainly */
    int pending, pending_s;         /* end with restore: the service answered that it puts the start values back by itself after
                                       its quiet wait (a reset a moment ago, or it has just started), in about pending_s seconds */
    char token[40], pci[16], code[32], msg[1700], no_return_why[600];
    char sid[24];                   /* the session's public id (begin's "id"; never secret, "" = an older service) */
    int kept;                       /* begin: the service noted the session on its disk (kept_on_disk), so a restart of the
                                       service still knows it and its automatic return (0: it would be forgotten) */
} gtune_session;
int  gtune_session_begin(const gtune_status *st, int idx, gtune_session *s, int override_lact, int accept_no_return);
/* 3.1.0: the same, and mclk_up_only = 1 asks the service to refuse, for the whole session, every highest memory clock below
   the session's start value and every "back to factory settings" (Find best VRAM speed's own sessions: the search only
   ever goes up; the owner's hands-on test, 2026-12-01). An older service refuses the field (bad-request) */
int  gtune_session_begin_up(const gtune_status *st, int idx, gtune_session *s, int override_lact, int accept_no_return, int mclk_up_only);
int  gtune_session_heartbeat(const gtune_status *st, gtune_session *s);
int  gtune_session_end(const gtune_status *st, gtune_session *s, int restore_start);
/* after an end whose return is pending (s->pending), or a session the service ended itself: wait at most wait_s for the
   service's return of the session sid ("" = any) on the card at pci. 1 = the start values are back (msg: the service's
   words), 0 = the return FAILED (msg says why), -1 = not over in time, or the service shows no outcome of it (it
   restarted, or another session's return replaced it: SRS cannot say; 3.0 triple check) */
int  gtune_session_outcome(const gtune_status *st, const char *pci, const char *sid, int wait_s, char *msg, size_t n);
/* the LACT fingerprint: before a change, a copy of LACT's settings file (only when it differs from the last copy of this
   boot) under ~/.local/share/srs/lact-backups. 0 = kept (or no LACT file), -1 = could not be written */
int  gtune_lact_backup(void);

/* the reset watch of SRS's GPU service now, for a search (3.0 phase 6; one status request): resets = the resets it
   has seen since it started plus its lost events (they count as resets of every card); seen = every device event it
   received (-1 = not given); start_id = a new id at every start of the service ("" = an older service without it):
   another id, or a count that went down, means the service restarted (3.0 phase 6 review 3); listening = it hears the
   kernel's device events. 0 = read; -1 = the service could not be asked (resets = -1) */
typedef struct { long resets, seen; char start_id[40]; int listening; } gtune_svc_count;
int  gtune_svc_watch(const gtune_status *st, gtune_svc_count *c);
/* which card the service's resets since since_boot_s (seconds since the PC started, CLOCK_BOOTTIME) were about (one
   gpu_reset_events request, every card): *mine = this card's plus those that name no card (events lost count for
   every card), *others = another card's, *kept = how many events the service gave back (it keeps its last 64: when
   that many come back, older ones of the window may be gone). 0 = read; -1 = the service could not be asked */
#define GTUNE_SVC_EVENTS_KEPT 64    /* srs-burnerd keeps its last 64 reset events (burnerd_watch.h RW_MAXEV) */
int  gtune_svc_events_since(const gtune_status *st, const char *pci, double since_boot_s, int *mine, int *others, int *kept);

/* ------------------------------------------------------------------ 3.0: the start-up profile (burnerd_boot.c) */
/* the answer of a start-up profile request: outcome = the service's word (set, cleared, none, applied, skipped,
   lact-skipped, already, off, failed), code = its refusal code or the reason of a skip, msg = its words */
typedef struct { char outcome[24], code[40], msg[1600]; } gtune_boot_answer;
/* keep this profile as the start-up profile of card idx (v[GTV_*], GTN_NONE = not set; name is shown only). The caller
   checked that the profile passed SRS's final check and showed its warning; the user's agreement must exist.
   0 = kept; 1 = refused (a->code, a->msg); 2 = not sent */
int  gtune_boot_set(const gtune_status *st, int idx, const char *name, const int v[GTV_N], gtune_boot_answer *a);
int  gtune_boot_clear(const gtune_status *st, gtune_boot_answer *a);
/* ask the service to apply the start-up profile now (once per boot, through every guard): 0 = answered (a->outcome
   says what happened), 1 = refused, 2 = not sent */
int  gtune_boot_apply(const gtune_status *st, gtune_boot_answer *a);
/* LACT and the start-up profile: bit 1 = LACT's service runs, bit 2 = it is set to start with the system. While either
   is so, the service skips the start-up profile every time (0 = neither) */
int  gtune_lact_startup(void);
/* a file under the made-up root of a test (else the real one), read only: LACT's settings file, Tux Burner's limits
   files. NULL = none (*err = errno; ENOENT also in a GUI test without a made-up /sys: nothing real is read) */
char *gtune_sys_file(const char *path, size_t max, size_t *len, int *err);

/* the factory power limit (W) of the card at pci, read from the card now, when its four ids are these; GTN_NONE = that
   card is not here (or another model sits there), is asleep, or does not report it */
int  gtune_factory_w(const char *pci, unsigned vid, unsigned did, unsigned svid, unsigned sdid);

/* can "Go back to LACT's settings" run? Only while LACT runs AND its settings file names the profile in force
   (current_profile): SRS never guesses a profile name. 1 = yes; 0 = no, why says so in plain words */
int  gtune_lact_can_reapply(const gtune_status *st, char *why, size_t n);
/* "Go back to LACT's settings": LACT's own command, as this user (lact cli profile set -- NAME; LACT applies its saved
   profile again; "--" keeps a name that starts with "-" a name). Never LACT's file, never its service. In a test only a
   stand-in named lact first on PATH is run, never a program installed on the system. Returns 0 ok; -1 not run or
   failed, out says why (and what LACT printed) */
int  gtune_lact_reapply(const gtune_status *st, char *out, size_t n);

/* ------------------------------------------------------------------ 3.0: the fan (burner_fan.h; read here, changed only
   through srs-burnerd's gpu_apply_fan_curve / gpu_apply_zero_rpm / gpu_reset_fan) */
typedef struct {
    int curve_state, zero_state, stop_state;   /* 1 read, 0 the card has no such file, -1 there but unreadable */
    bf_curve curve;                 /* the driver's (staged) fan curve and its range */
    bf_value zero, stop;            /* zero RPM on / off, its stop temperature (and their ranges) */
    int pwm, pwm_max;               /* hwmon pwm1 (0 .. pwm1_max, read only for SRS), -1 = none */
    int pwm_enable;                 /* hwmon pwm1_enable: 1 = the file is there (SRS never writes it) */
    int pwm_mode;                   /* its value (read only; 3.0 phase 10 triple check): 2 automatic, 1 manual (a fan program's
                                       fixed speed), 0 full speed; -1 no such file, -2 there but unreadable */
    int asleep;                     /* the card is asleep: nothing was read (and it was not woken) */
    double rpm;                     /* fan1_input, -1 = none */
    int lact_running, lact_enabled; /* LACT's service runs / is set to start: SRS never changes the fan then */
    int cc_running, cc_enabled;     /* CoolerControl runs / is set to start (-1: the process list cannot be read) */
    int cc_owns;                    /* 3.0 RTM (owner F6): ... and controls a graphics card's fan, as SRS's GPU service says (1 also
                                       when the service did not say: only its "reads-only" lets SRS change the fan) */
    char cc_why[1200];              /* why (the service's words, or why SRS cannot tell) */
} gtune_fan;
/* the card's fan files, read only (a card that is asleep is not read: everything 0, asleep 1). 0 = read; -1 = no such card */
int  gtune_fan_read(const gtune_status *st, int idx, gtune_fan *f);
/* the made-up root of a test (SRS_TEST_SYSFS_ROOT), else "" (the real system): for the read-only live values */
const char *gtune_test_root(void);
/* may SRS change this card's fan now (as far as SRS can tell before asking the service)? 1 = yes; 0 = no, why says why */
int  gtune_fan_can(const gtune_status *st, int idx, const gtune_fan *f, char *why, size_t n);
/* 3.0 RTM final fixes (p1-F7, the service's rule): does "back to factory settings" leave this AMD card's fan alone, because
   LACT (1) or CoolerControl (2) controls it? Then the service resets line by line - voltage and core clock offsets 0, the
   factory power limit - and does not write the fan or the memory clock (an RDNA 3 card's core clock limits too; on Linux
   before 7.3.9 that commit can still put the memory clock back to factory).
   0 = no (the driver's own reset "r", which resets the fan too), also for an NVIDIA card or one without fan files */
int  gtune_reset_keeps_fan(const gtune_status *st, int idx);
/* 3.0 RTM (owner F6): does CoolerControl control a graphics card's fan, as SRS's GPU service says (only it can read
   CoolerControl's settings)? 1 = yes, or SRS cannot tell (why); 0 = no (it does not run, or the service says it sets no
   graphics card's fan) */
int  gtune_cc_owns_fan(const gtune_status *st, char *why, size_t n);
/* may SRS set a fan CURVE on it now, beyond gtune_fan_can (3.0 phase 10 triple check)? No while zero RPM is on with a stop
   temperature above 50 C or not known, nor while hwmon pwm1_enable is not automatic (RDNA 3: a fan program's fixed
   speed). 1 = yes; 0 = no, why */
int  gtune_fan_curve_ok(const gtune_fan *f, char *why, size_t n);
/* the fan as one line of plain words: "curve 25 C 15 %, ...; fans may stop when cool: on (below 30 C); now 1840 RPM, 31 %" */
void gtune_fan_words(const gtune_fan *f, char *b, size_t n);
/* send one fan change to srs-burnerd (kind GTF_CURVE: the points p[0..np) and full_c, the number the user typed;
   GTF_ZERO: zero_on, zero_stop (BF_NONE = leave it); GTF_AUTO: the card's own fan settings). The caller showed the
   warning and had it confirmed. 0 = done, 1 = refused or failed (r says why), 2 = not sent */
enum { GTF_CURVE, GTF_ZERO, GTF_AUTO };
int  gtune_fan_send(const gtune_status *st, int idx, int kind, const bf_pt *p, int np, int full_c, int zero_on, int zero_stop,
                    const char *session, gtune_result *r);
/* ------------------------------------------------------------------ 3.0, owner F4: programs that conflict with SRS's GPU
   service. Tux Burner's service (SRS 3.0 replaces it), CoreCtrl's helper and, with an NVIDIA card, GreenWithEnvy /
   nvidia-settings: while one runs, srs-burnerd refuses every change (other-service). At the agreement step (Unlock GPU
   tuning..., burner agree) SRS names them and, once I ACCEPT is typed, switches off the services among them with ONE
   "[pkexec] systemctl disable --now -- UNITS" (full paths, no shell; no pkexec when SRS runs as root). Files and settings
   are kept; nothing is removed. LACT and CoolerControl are never switched off: SRS works alongside them (named only) */
#define GTC_MAXUNIT 4
typedef struct {
    int n;                          /* conflicting programs found (each one line in list) */
    int nunit;                      /* the services among them SRS can switch off */
    char unit[GTC_MAXUNIT][32];     /* ... their systemd units ("tux-burnerd.socket", "tux-burnerd.service") */
    char units[140];                /* ... the same, space separated */
    int quit;                       /* one of them has no service SRS can switch off: quit it */
    char list[1400];                /* "- Tux Burner (...): ...\n" one line each */
    char alongside[1400];           /* LACT, CoolerControl, a Tux Burner folder without a service: one line each, only when there */
} gtune_conflicts;
void gtune_conflicts_read(const gtune_status *st, gtune_conflicts *c);
/* the agreement step's section, plain words ("" when nothing conflicts and nothing runs alongside) */
void gtune_conflicts_text(const gtune_conflicts *c, char *b, size_t n);
/* the one call's argument list: [pkexec] systemctl disable --now -- UNITS (pointers into c and static strings; NULL-ended).
   0 = built; -1 = nothing to switch off, or pkexec / systemctl not found (why) */
int  gtune_switch_off_argv(const gtune_conflicts *c, const char **argv, int max, char *why, size_t n);
/* after the call: the result per unit in plain words (systemctl is-active / is-enabled asked as this user, no root needed).
   ran = the call could be started, wait_status as waitpid gives it, err = its error output (may be NULL).
   0 = every unit is off; 1 = not all (said, with "changes stay refused until they are off"); 2 = pkexec was cancelled or not
   authorised ("not changed: the administrator password was not given") */
int  gtune_switch_off_result(const gtune_conflicts *c, int ran, int wait_status, const char *err, char *out, size_t n);
/* the whole step for the command line (blocking: pkexec asks on the terminal). Returns as gtune_switch_off_result, -1 =
   could not start (out says why) */
int  gtune_switch_off_run(const gtune_conflicts *c, char *out, size_t n);
#endif
