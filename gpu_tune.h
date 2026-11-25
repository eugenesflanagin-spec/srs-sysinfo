/* gpu_tune.h - GPU Tuning (SRS Burner), the window's and command line's side: what a graphics card is set to right
 * now (voltage offset, clock offset, memory clock, power limit), the limits, SRS's GPU service and LACT.
 *
 * Read-only. The window and the command line never write to a graphics card, and from SRS 3.0 on they never will:
 * changing a setting is the job of srs-burnerd, SRS's own root service (srs_burnerd.c), which holds the safety
 * limits. From 3.0 phase 3 on srs-burnerd can change AMD settings; the window and command line get their controls
 * in phase 4 ("burner plan" already shows what the service would write, through the service's own planner). This
 * file reads:
 *   - the kernel's files under /sys (the amdgpu OverDrive table, hwmon), through burner_card.c,
 *   - srs-burnerd's socket, with exactly two read requests ("status" and "gpu_capabilities"); there is no function
 *     here that could send anything else,
 *   - whether LACT is running (a file and a process name) and LACT's saved settings file. LACT's service is never
 *     contacted, its file is never written.
 * Tux Burner's socket is no longer asked (3.0: SRS Burner replaces it).
 *
 * Tests: SRS_TEST_SYSFS_ROOT=<dir> is put in front of /sys, /proc, /run, /etc and /usr (a made-up card);
 * SRS_BURNERD_SOCKET=<path> names the socket (a test build of srs-burnerd or a mock), honoured only together with
 * SRS_TESTING=1. In a test with no socket named,
 * the real socket is NOT used; and in the GUI tests (their private bus, SRS_TEST_PRIVATE_BUS, or SRS_TEST_ALIGN_DUMP)
 * without a test root nothing real is read at all: not the card, not the service, not LACT's file.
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
/* could a setting be changed from here? Always 0 in this build (the window's and command line's controls come in 3.0
   phase 4, even though srs-burnerd can already change AMD settings); why says the first thing missing */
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

#endif
