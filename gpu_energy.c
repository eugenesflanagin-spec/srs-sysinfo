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
    int i;
    if (isnan(counter_w) || isnan(sampled_w) || !(span > 0) || !(sampled_w >= GE_CHECK_W) || !(counter_w >= 0) || isinf(counter_w) ||
        isinf(sampled_w) || isinf(span))
        return k->st;
    if (k->n == GE_CHECK_N) {   /* full (intervals far shorter than 1 s): the two oldest become one, so the window still
                                   covers GE_CHECK_S seconds */
        int j;
        double t2;
        i = (k->head - k->n + GE_CHECK_N) % GE_CHECK_N;
        j = (i + 1) % GE_CHECK_N;
        t2 = k->wt[i] + k->wt[j];
        k->wc[j] = (k->wc[i] * k->wt[i] + k->wc[j] * k->wt[j]) / t2;
        k->ws[j] = (k->ws[i] * k->wt[i] + k->ws[j] * k->wt[j]) / t2;
        k->wt[j] = t2;
        k->n--;
    }
    k->wc[k->head] = counter_w; k->ws[k->head] = sampled_w; k->wt[k->head] = span;
    k->head = (k->head + 1) % GE_CHECK_N;
    k->n++;
    k->cj += counter_w * span; k->sj += sampled_w * span; k->t += span;
    /* the oldest go while the window still covers GE_CHECK_S without them */
    while (k->n > 1) {
        i = (k->head - k->n + GE_CHECK_N) % GE_CHECK_N;
        if (k->t - k->wt[i] < GE_CHECK_S) break;
        k->cj -= k->wc[i] * k->wt[i]; k->sj -= k->ws[i] * k->wt[i]; k->t -= k->wt[i];
        k->n--;
    }
    {   /* the sums again from the intervals: no rounding drift over a long session */
        k->cj = k->sj = k->t = 0;
        for (i = 0; i < k->n; i++) {
            int j = (k->head - k->n + i + GE_CHECK_N) % GE_CHECK_N;
            k->cj += k->wc[j] * k->wt[j]; k->sj += k->ws[j] * k->wt[j]; k->t += k->wt[j];
        }
    }
    if (k->t >= GE_CHECK_S - 1e-9 && k->sj > 0) {
        int st;
        k->ratio = k->cj / k->sj;
        st = k->ratio >= GE_CHECK_LO && k->ratio <= GE_CHECK_HI ? 1 : -1;
        if (st != k->st) { if (st > 0) k->passes++; else k->fails++; }
        k->st = st;
    }
    return k->st;
}

int ge_wrap_plausible(double counter_w, double sampled_w)
{
    if (isnan(counter_w) || isnan(sampled_w) || !(sampled_w > 0)) return 0;
    return counter_w >= GE_CHECK_LO * sampled_w && counter_w <= GE_CHECK_HI * sampled_w;
}
