/* x3d_cache.c - the X3D V-Cache panel (SRS 4.3, stream F1). See x3d_cache.h.
 *
 * Task 24: stubs that compile and find nothing (x3d_read returns -1, the item says "not built yet"); Task 25 fills them in.
 * Facts from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the L3 rule of
 * scripts/framework/ccd.sh and the amd_x3d_mode paths of src/sysfs.c and src/daemon/modes.c. Facts only, no code.
 * Writes through the srs_out callbacks only (no so_* call), so test links without sec_core.c still resolve.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "x3d_cache.h"
#include "sec.h"

#include <string.h>

int x3d_read_at(const char *root, x3d_info *x)
{
    (void)root;
    if (x) { memset(x, 0, sizeof *x); x->prefcore = -1; }
    return -1;
}

int x3d_read(x3d_info *x)
{
    return x3d_read_at(NULL, x);
}

void x3d_render(struct srs_out *o, const x3d_info *x)
{
    (void)x;
    if (!o) return;
    o->text(o, C_GRAY, 0, 0, "not built yet");
    o->par(o);
}

int x3d_mode_value(char *out, size_t n)
{
    if (out && n) out[0] = 0;
    return 0;
}
