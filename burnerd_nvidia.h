/* burnerd_nvidia.h - srs-burnerd's NVIDIA write path and curve read (SRS 3.0; untested on real hardware). See
 * burnerd_nvidia.c.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_NVIDIA_H
#define BURNERD_NVIDIA_H

#include "burnerd_api.h"
#include "burner_card.h"
#include "burnerd_req.h"

/* bd_write's NVIDIA branch, after its shared first checks (the write lock is held; d = the card's held-open folder,
   before = the card as read through it, with NVML's values) */
void bd_nv_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o, const bd_gates *gt, const bc_dirs *d, const bc_card *before);
/* gpu_vf_snapshot (read) */
void bd_nv_snapshot(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* the service's hook for the card reader (bc_nv_fill): NVML's values and SRS's own record of the clock lock */
void bd_nv_fill(bc_card *c);
/* tests only: forget the clock lock records in memory */
void bd_nv_forget_all(void);

#endif
