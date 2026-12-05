/* cpu_topo.h - the physical cores of the online CPUs (package / die / core), for the Core Cycler.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_TOPO_H
#define SRS_CPU_TOPO_H

#define CT_MAX_CORES 256
#define CT_MAX_SMT 4

typedef struct {
    int index;            /* the "Core N" shown: 0-based, in (package, die, core_id) order */
    int package;
    int die;
    int core_id;
    int l3;               /* 3.2 (CO read): the id of the L3 cache its first thread uses (cache/index3/id), -1 = not known.
                             On AMD Zen 3/4/5 one L3 = one CCD: cpu_smu.c numbers the CCDs by it */
    int ncpu;             /* threads of this core that are online */
    int cpu[CT_MAX_SMT];  /* ascending; cpu[0] = the first thread */
} ct_core;

/* The physical cores of the online CPUs, sorted by (package, die, core_id), at most max.
 * Returns the number of cores, or -1 when the CPU list cannot be read. */
int ct_cores(ct_core *out, int max);
/* the same under root ("" = the real /sys; srs-burnerd passes its own root, so a test build reads only its made-up tree) */
int ct_cores_at(const char *root, ct_core *out, int max);

/* Index in c[0..n-1] of the core that holds this CPU, or -1. */
int ct_core_of_cpu(const ct_core *c, int n, int cpu);

#endif
