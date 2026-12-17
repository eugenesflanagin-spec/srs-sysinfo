/* burner_pulse.h - the pulsed load of SRS Burner's "Find a safe undervolt" (4.2.1): GPU Burnin's own load, switched on
 * and off on a fixed schedule - full load for ON seconds, then idle for OFF seconds, again and again - so each step of the
 * search also goes through many sudden changes from idle to full load. Some cards fail on such a change and not under
 * a steady load (drm/amd issue 6122: a hang or hard reset on a sudden step from idle to heavy load). The pulse is only a
 * schedule: the work, its checks and every stop of GPU Burnin stay as they are, and the step's time (--seconds) is wall
 * time, idle parts included.
 *
 * Header only (no I/O, no globals), shared by bench_gpuburn.c (the load), burner_search.c / gpu_tune_run.c (the plan
 * text) and the unit test.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_PULSE_H
#define BURNER_PULSE_H

#define BPL_DEF_ON_S 2              /* the default pulse: 2 s of full load ... */
#define BPL_DEF_OFF_S 2             /* ... then 2 s idle */
#define BPL_MIN_S 1                 /* each part: 1 .. 30 s */
#define BPL_MAX_S 30

/* at t seconds after the load began, how many seconds the load stays idle from now (0 = load now). on or off 0 or less:
   no pulse (always 0). The cycle starts with the load: [0, on) load, [on, on + off) idle, and so on */
static inline double bpl_idle_left(double t, double on, double off)
{
    double cyc, ph;
    if (!(on > 0) || !(off > 0) || !(t >= 0)) return 0;
    cyc = on + off;
    ph = t - (double)(long long)(t / cyc) * cyc;
    if (ph < 0) ph = 0;
    return ph < on ? 0 : cyc - ph;
}

/* how many times a load of `seconds` (wall time) goes from idle to full load: every cycle after the first one that
   begins before the end (the first change, from before the step, is counted by the caller if it wants) */
static inline int bpl_changes(int seconds, int on, int off)
{
    int k = 0;
    if (on <= 0 || off <= 0 || seconds <= 0) return 0;
    while ((long long)(k + 1) * (on + off) < seconds) k++;
    return k;
}

/* is this pulse allowed (each part BPL_MIN_S .. BPL_MAX_S)? 1 = yes */
static inline int bpl_ok(int on, int off) { return on >= BPL_MIN_S && on <= BPL_MAX_S && off >= BPL_MIN_S && off <= BPL_MAX_S; }

/* "ON:OFF" in whole seconds (as in --pulse 2:2): 1 and both set when it is a whole, allowed pulse, else 0 (nothing set) */
static inline int bpl_parse(const char *v, int *on, int *off)
{
    long a = 0, b = 0;
    int da = 0, db = 0;
    if (!v) return 0;
    for (; *v >= '0' && *v <= '9' && da < 4; v++, da++) a = a * 10 + (*v - '0');
    if (*v++ != ':') return 0;
    for (; *v >= '0' && *v <= '9' && db < 4; v++, db++) b = b * 10 + (*v - '0');
    if (*v || !da || !db || !bpl_ok((int)a, (int)b)) return 0;
    *on = (int)a;
    *off = (int)b;
    return 1;
}

#endif
