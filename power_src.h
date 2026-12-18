/* power_src.h - SRS "Power & Cost": where the measured numbers come from (sysfs), the clocks,
 * and a first guess at the parts list from the detected hardware.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_POWER_SRC_H
#define SRS_POWER_SRC_H

#include "power_model.h"
#include "gpu_energy.h"

#define PSRC_CH 8
#define PSRC_LINES 24
typedef struct {
    char path[320], label[120];
    int counter;          /* 1 = energy counter (uJ), 0 = power reading (uW) */
    double max_w;
    pm_counter c;
    double w;             /* last watts (NAN unknown) */
    char rt[320];         /* graphics cards: the PCI device's power/runtime_status; "suspended" = not read (n/a) */
    double acc_j, acc_dt; /* 4.2.1: energy and seconds not yet turned into watts (a driver that holds its value 1 - 2 s) */
    int held;             /* 4.2.1: this counter has stood still between two reads (zenergy as meant, amd_energy) */
    /* 4.2.1, amdgpu graphics cards: the card's energy counter (gpu_metrics energy_accumulator, gpu_energy.h), used instead of
       the sampled power reading (path) once it is reported, moves, and has passed the check against that reading */
    char gm[320];         /* the card's gpu_metrics file ("" = none: the sampled power alone) */
    pm_counter gc;        /* the counter in microjoules (32-bit firmware counters wrap at 2^32 counts) */
    double g_acc_j, g_acc_dt, g_w;   /* the held-counter rule as for the CPU counters; g_w = the counter's last watts (NAN none) */
    int g_held, g_still, g_wide;   /* g_still: it stood still 2.5 s (not moving) until its next new value; g_wide: a counter seen above 2^32 counts (a true 64-bit one: no wrap) */
    int g_wrapped;        /* (finding 9) a 32-bit wrap is in the joules held for the next reading: they do not feed the check */
    int g_state;          /* the last read's GE_* (gpu_energy.h); -1 = not read yet */
    ge_check_t chk;       /* the check against the sampled power (gpu_energy.h; shared with the sensor log): .st 0 = running,
                             1 = passed (the counter is used), -1 = failed; .ratio = counter / sampled at its end */
    int g_use;            /* 1 = the last read's watts (w) came from the counter */
    char how[160];        /* where w came from just now, in plain words (the Sources tab's live list) */
} psrc_chan;

typedef struct {
    psrc_chan cpu[PSRC_CH], gpu[PSRC_CH];
    int ncpu, ngpu;
    char cpu_how[160], gpu_how[160];   /* short: "zenergy", "amdgpu PPT", "not measured" */
    int dgpu_unread;                   /* a graphics card that SRS cannot read (NVIDIA, ...) */
    int rapl_state;                    /* 0 absent, 1 readable, 2 root-only */
    char lines[PSRC_LINES][400];       /* plain-words status of every source, for the Sources tab */
    int nlines;
    char busy_path[PSRC_CH][320];      /* gpu_busy_percent of the graphics cards */
    char busy_rt[PSRC_CH][320];        /* their power/runtime_status (a suspended card is not read) */
    int nbusy;
    unsigned long long cpu_total, cpu_idle;
} psrc;

void psrc_detect(psrc *s);
/* read every source; dt = seconds since the last read (for counters). flags gets PM_F_* bits. */
void psrc_read(psrc *s, double dt, pm_meas *m, int *flags);
void psrc_clock(pm_clock *c);
/* how busy the PC was since the last call: CPU % (all cores, /proc/stat) and the busiest graphics
   card's gpu_busy_percent (NAN when unknown). Busy = either one at or above the threshold. */
void psrc_load(psrc *s, double *cpu, double *gpu);
/* boot time as wall-clock seconds (from /proc/stat btime), 0 unknown */
double psrc_boot_wall(void);
/* SRS's guess at the parts this PC has; returns how many were written */
int psrc_default_parts(const psrc *s, pm_part *parts, int max);
/* a list of typical parts to add from the Setup tab */
int psrc_preset_count(void);
const pm_part *psrc_preset(int i);

#endif
