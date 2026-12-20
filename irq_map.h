/* irq_map.h - where interrupts land (SRS 4.3, stream F2): per device interrupt, from /proc/interrupts and
 * /proc/irq/N/{smp_affinity_list,effective_affinity_list}: the device, the cores it may run on, the core(s) that really
 * handled it, and whether irqbalance runs; per-queue NVMe / network vectors folded into one row per device. Also a
 * before / after sample of one core's interrupts for Core Cycler and the CPU checks ("core 3 also handled most of the
 * NVMe interrupts during this test"). Read only: never moves an interrupt, never touches irqbalance.
 *
 * Pattern taken from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the grouping by
 * driver name of its src/irq.c (irq_status). Pattern only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_IRQ_MAP_H
#define SRS_IRQ_MAP_H

#include <stddef.h>

struct srs_out;
#define IRQ_MAX 1024                     /* irq_map is about 256 KB: callers allocate it on the heap */
typedef struct { int irq; char dev[48], kind[16], chip[24]; char allowed[64], effective[64];
                 unsigned long long total; int top_cpu; double top_share; } irq_row;   /* kind: GPU NVMe USB network audio other */
/* cut (4.3 final review F2): 0 = every numbered line was read; else how many were read before SRS stopped (IRQ_MAX lines,
   or the 16 MB read limit) - the kernel lists by number, not by count, so the busiest may be among the ones left out */
typedef struct { int n, ncpu; irq_row r[IRQ_MAX]; int irqbalance_running; char irqbalance_unit[16]; int cut; } irq_map;
int  irq_parse(const char *proc_interrupts, irq_map *m);   /* pure; rows found */
int  irq_read(irq_map *m);               /* /proc/interrupts + /proc/irq/N/{smp_affinity_list,effective_affinity_list};
                                            root: SRS_TEST_PROC_ROOT when SRS_TESTING=1, as perf_data.c */
int  irq_group(irq_map *m);              /* per-queue NVMe/NIC vectors folded into one row per device; returns rows */
void irq_render(struct srs_out *o, const irq_map *m, int all);   /* top 10 by count unless all */
typedef struct { int ok, n, cpu; long long t_ms; int irq[IRQ_MAX]; unsigned long long on_cpu[IRQ_MAX], total[IRQ_MAX];
                 char dev[IRQ_MAX][48]; } irq_snap;   /* one core's view, about 70 KB */
int  irq_snap_take(int cpu, irq_snap *s);   /* device IRQs only (numbered lines; LOC/RES/CAL/TLB... never) */
int  irq_snap_parse(const char *proc_interrupts, int cpu, long long t_ms, irq_snap *s);   /* pure, for tests */
int  irq_core_note(const irq_snap *a, const irq_snap *b, int cpu, char *out, size_t n);   /* 1 = a note was written */
/* the same note naming the caller's core: "core 4 (CPU 9) also handled ..." when core != cpu, else exactly irq_core_note's
   text ("core 9 ..."); core < 0 = the CPU's number alone */
int  irq_core_note_at(const irq_snap *a, const irq_snap *b, int cpu, int core, char *out, size_t n);
/* a network device named after its MAC (enx001122334455, wlx..., wwx...): the last 6 hex digits become X (the maker's half is
   kept), in place; the callers do it when srs_redact (sec_cpu.c's [irqmap] item, cycler.c's interrupt note) */
void irq_mask_mac_names(char *s);
#define IRQ_NOTE_RATE 1000.0             /* per second on that core, on average over the step */
#define IRQ_NOTE_SHARE 0.5               /* and more than half of one device's interrupts ("most": exactly half is not) */

#endif
