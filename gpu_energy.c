/* gpu_energy.c - SRS 4.2.1: the amdgpu gpu_metrics energy counter (see gpu_energy.h).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_energy.h"
#include "srs.h"   /* plat_test_path: tests on a made-up /sys/class/drm */

#include <fcntl.h>
#include <math.h>
#include <string.h>
#include <unistd.h>

/* the kernel's layouts, as GPU Top reads them (generated; field name, byte offset, element size, element count) */
typedef struct { const char *name; int off, size, count; } gt_mfield;
#include "gpu_top_metrics.inc"

static unsigned long long le(const unsigned char *p, int size)
{
    unsigned long long v = 0;
    int i;
    for (i = size - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

int ge_decode(const unsigned char *buf, size_t len, ge_read_t *r)
{
    const gt_mfield *f = NULL;
    size_t k;
    memset(r, 0, sizeof *r);
    if (!buf || len < 4) return r->st = GE_UNKNOWN;
    r->fmt = buf[2];
    r->cnt = buf[3];
    for (k = 0; k < sizeof gm_layouts / sizeof gm_layouts[0]; k++)
        if (gm_layouts[k].fmt == r->fmt && gm_layouts[k].cnt == r->cnt) {
            if (len < (size_t)gm_layouts[k].size) return r->st = GE_UNKNOWN;   /* shorter than its own layout */
            f = gm_layouts[k].f;
        }
    if (!f) return r->st = GE_UNKNOWN;
    for (; f->name; f++) {
        unsigned long long v;
        if (strcmp(f->name, "energy_accumulator")) continue;
        if ((f->size != 4 && f->size != 8) || (size_t)(f->off + f->size) > len) return r->st = GE_UNKNOWN;
        v = le(buf + f->off, f->size);
        r->bits = f->size * 8;
        if ((f->size == 4 && v == 0xFFFFFFFFULL) || (f->size == 8 && v == ~0ULL)) return r->st = GE_NOT_REPORTED;
        r->raw = v;
        return r->st = GE_OK;
    }
    return r->st = GE_NO_FIELD;
}

int ge_read(const char *path, ge_read_t *r)
{
    unsigned char buf[4096];
    char tp[1200];
    size_t tot = 0;
    ssize_t n;
    int fd = open(plat_test_path(path, tp, sizeof tp), O_RDONLY | O_CLOEXEC);
    memset(r, 0, sizeof *r);
    if (fd < 0) return r->st = GE_NO_FILE;
    while (tot < sizeof buf && (n = read(fd, buf + tot, sizeof buf - tot)) > 0) tot += (size_t)n;
    close(fd);
    if (!tot) return r->st = GE_NO_FILE;
    return ge_decode(buf, tot, r);
}

const char *ge_state_text(int st)
{
    switch (st) {
    case GE_OK: return "reported";
    case GE_NO_FILE: return "no gpu_metrics file";
    case GE_UNKNOWN: return "a gpu_metrics layout SRS does not know";
    case GE_NO_FIELD: return "not in this gpu_metrics layout";
    case GE_NOT_REPORTED: return "not reported by the card's firmware (all ones)";
    default: return "unknown";
    }
}

void ge_check_init(ge_check_t *k)
{
    memset(k, 0, sizeof *k);
    k->ratio = NAN;
}

int ge_check_add(ge_check_t *k, double counter_w, double sampled_w, double span)
{
    if (k->st != 0 || isnan(counter_w) || isnan(sampled_w) || !(span > 0)) return k->st;
    k->cj += counter_w * span;
    k->sj += sampled_w * span;
    k->t += span;
    if (k->t >= GE_CHECK_S && k->sj >= GE_CHECK_W * k->t) {
        k->ratio = k->cj / k->sj;
        k->st = k->ratio >= GE_CHECK_LO && k->ratio <= GE_CHECK_HI ? 1 : -1;
    }
    return k->st;
}
