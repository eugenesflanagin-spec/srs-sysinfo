/* aod.c - AMD's overclocking interface (AOD) detection (SRS 4.3, stream F3). See aod.h.
 *
 * Task 24: stubs that compile and find nothing (aod_read: not present, aod_line: ""); Task 27 fills them in.
 * Pattern from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the guard pattern of
 * src/aod.c. Pattern only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "aod.h"

#include <string.h>

int aod_read(aod_info *a)
{
    if (a) memset(a, 0, sizeof *a);
    return 0;
}

void aod_line(const aod_info *a, char *out, size_t n)
{
    (void)a;
    if (out && n) out[0] = 0;
}
