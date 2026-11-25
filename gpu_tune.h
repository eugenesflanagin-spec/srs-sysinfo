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
 *   - keeps "how it was" for "Go back to how it was": the card's values right before SRS's first change since the PC
 *     started, one small file per card in the user's state folder (gtune_start_*). SRS 3.0 phase 5 moves this into the
 *     service's tuning session.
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
#include "burner_plan.h"

#include <limits.h>
#include <stdio.h>

#define GTN_MAXGPU 8
#define GTN_NONE INT_MIN            /* a number the card, the service or LACT does not give */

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
    /* srs-burnerd's view of this card (its gpu_capabilities answer) */
    int svc;                        /* the service lists this card */
    int svc_floor_mv, svc_suggest_floor_mv;           /* the lowest voltage offset it will write; the deepest it suggests */
    int svc_ceiling_mhz, svc_suggest_cap_mhz;         /* the highest core clock offset it will write; the suggested cap */
    char svc_floor_source[24], svc_ceiling_source[24];
    char svc_limits_error[200];     /* the service's limits file cannot be used ("" = fine) */
    int svc_allow_lact;             /* the administrator allows "test anyway" while LACT runs (allow_lact_override) */
    /* LACT's saved values for this card: the active profile, else the base section */
    int lact_have;
    int lact_vo, lact_sclk, lact_mclk_max, lact_cap_w;
    int lact_matches;               /* 1 the card is at these values, 0 it is not, -1 nothing to compare */
} gtune_gpu;

typedef struct {
    int installed;                  /* the service's program is on this system */
    char program[200];
    int state;                      /* GSD_* */
    char socket[108], msg[400];     /* msg: the service's own words when it refused, or why it could not be asked */
    char code[32];                  /* its refusal code: not-set-up, not-allowed, bad-settings */
    char version[32], build[32], mode[24];   /* mode: "tuning" (changes allowed) or "read-only" (locked) */
    char locked_code[32], locked[400];       /* why changes are locked ("" = they are not) */
    int proto_major, proto_minor;
    int test_build;                 /* the service is srs-burnerd's test build (tests only) */
    char missing[200];              /* abilities tuning will need that this service does not have yet, "" = none */
    int gpu_count;
} gtune_svc;

typedef struct {
    int running;                    /* LACT's socket file is there and a lact process is alive */
    int config_read;                /* the settings file was read */
    char config[200], sha256[65];
    int has_profile;
    char profile[64];               /* the active profile's name */
    int auto_switch;                /* LACT switches profiles by itself */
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
/* the card shown by default: the first one with tuning controls, else the first; -1 = no graphics card */
int  gtune_pick(const gtune_status *st);
int  gtune_find_pci(const gtune_status *st, const char *pci);
/* could a setting be changed from here, as far as the service and the card go? 1 = yes; 0 = no, why says the first
   thing missing (the user's own agreement is checked separately: gtune_agreement_get) */
int  gtune_can_write(const gtune_status *st, int idx, char *why, size_t n);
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
int  gtune_agreement_withdraw(void);
/* paragraph i of the agreement text (burner_agree.h): its text, *head its bold lead-in ("" = none); NULL after the last */
const char *gtune_agreement_par(int i, const char **head);

/* "Modified from stock" (design 4.5), from the card's own values, whoever set them: 1 = modified (b names what differs
   and, when known, who set it), 0 = factory settings, -1 = not known (no OverDrive table, asleep). The factory memory
   clock is not known (the driver does not show it), so only voltage, core clock offset and power limit are judged */
int  gtune_badge(const gtune_status *st, int idx, char *b, size_t n);
/* the same for the card at PCI address pci, from the card's own files and LACT's file only (the GPU section of a saved
   report: SRS's GPU service is not asked) */
int  gtune_badge_pci(const char *pci, char *b, size_t n);

/* the values a change is about: [0] voltage offset mV, [1] core clock offset MHz, [2] highest memory clock MHz, [3] power
   limit W (GTN_NONE = not known) */
enum { GTV_VO, GTV_SCLK, GTV_MCLK, GTV_POWER, GTV_N };

typedef struct {
    int ok;                         /* 1 = the service made the change (or found nothing to change) */
    int sent;                       /* the request reached the service */
    int unknown;                    /* sent, but no whole answer came in time: SRS cannot say whether the card changed */
    char code[32];                  /* the service's refusal code (foreign-value, lact-running, asleep, ...), or SRS's own:
                                       no-service, no-agreement-user, timeout */
    char error[1600];               /* the service's own sentence, unchanged */
    char words[700];                /* the same in plain words (burner_warn.c bw_refusal_words), "" on success */
    int before[GTV_N], after[GTV_N];   /* as the service read the card (GTN_NONE = not given) */
    int changed;                    /* the service wrote something */
    char note[900];                 /* the service's remark (what the commit sent along, ...) */
} gtune_result;

/* send one change to srs-burnerd: w->reset = gpu_reset_defaults, else gpu_apply_settings with the values w names and the
   three flags it sets. The CALLER must have shown the warnings of burner_warn.c and had them confirmed; this function
   only checks that this user accepted the agreement and that the service runs, then waits up to 30 s for the answer
   (the service waits for another change first). Before the first change since the PC started it notes "how it was"
   (gtune_start_note). Returns 0 = ok, 1 = refused or failed (r says why), 2 = not sent */
int  gtune_send(const gtune_status *st, int idx, const bp_want *w, gtune_result *r);
/* would the service refuse w on card idx, by its own checks (gtune_plan, nothing sent but the two read questions)?
   0 = it would write it (or nothing needs writing), 1 = refused (code, msg: the service's words), 2 = no card */
int  gtune_plan_check(const gtune_status *st, int idx, const bp_want *w, char *code, size_t cn, char *msg, size_t mn);

/* "how it was": the card's values right before SRS's first change since the PC started (this boot), for this card
   (PCI address and ids must match). 1 = known (v[GTV_*]), 0 = not known */
int  gtune_start_get(const gtune_gpu *g, int v[GTV_N]);
/* note the card's present values as "how it was", unless they are already noted for this boot (0 ok, -1 not written) */
int  gtune_start_note(const gtune_gpu *g);

/* can "Go back to LACT's settings" run? Only while LACT runs AND its settings file names the profile in force
   (current_profile): SRS never guesses a profile name. 1 = yes; 0 = no, why says so in plain words */
int  gtune_lact_can_reapply(const gtune_status *st, char *why, size_t n);
/* "Go back to LACT's settings": LACT's own command, as this user (lact cli profile set -- NAME; LACT applies its saved
   profile again; "--" keeps a name that starts with "-" a name). Never LACT's file, never its service. In a test only a
   stand-in named lact first on PATH is run, never a program installed on the system. Returns 0 ok; -1 not run or
   failed, out says why (and what LACT printed) */
int  gtune_lact_reapply(const gtune_status *st, char *out, size_t n);

#endif
