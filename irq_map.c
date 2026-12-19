/* irq_map.c - where interrupts land (SRS 4.3, stream F2). See irq_map.h.
 *
 * Task 24: stubs that compile and find nothing (every irq_* returns 0, no note); Task 26 fills them in.
 * Pattern from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the grouping by driver
 * name of src/irq.c. Pattern only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "irq_map.h"

int irq_parse(const char *proc_interrupts, irq_map *m)
{
    (void)proc_interrupts;
    if (m) { m->n = 0; m->ncpu = 0; m->irqbalance_running = 0; m->irqbalance_unit[0] = 0; }
    return 0;
}

int irq_read(irq_map *m)
{
    return irq_parse(NULL, m);
}

int irq_group(irq_map *m)
{
    (void)m;
    return 0;
}

void irq_render(struct srs_out *o, const irq_map *m, int all)
{
    (void)o; (void)m; (void)all;
}

int irq_snap_parse(const char *proc_interrupts, int cpu, long long t_ms, irq_snap *s)
{
    (void)proc_interrupts;
    if (s) { s->ok = 0; s->n = 0; s->cpu = cpu; s->t_ms = t_ms; }
    return 0;
}

int irq_snap_take(int cpu, irq_snap *s)
{
    return irq_snap_parse(NULL, cpu, 0, s);
}

int irq_core_note(const irq_snap *a, const irq_snap *b, int cpu, char *out, size_t n)
{
    (void)a; (void)b; (void)cpu;
    if (out && n) out[0] = 0;
    return 0;
}
