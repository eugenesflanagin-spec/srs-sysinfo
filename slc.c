/* slc.c - the SLC cache test's pure logic (SRS 4.2 A): the safety plan, the online knee / drop detector, the HMPRE and
   HMB-log parsers, the "Drive memory (DRAM)" text and the btrfs member scan. Nothing here writes to a drive; the only
   I/O is the member scan's directory read.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "slc.h"
#include <ctype.h>
#include <math.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int slc_plan_make(double fs_b, double free_b, double used_b, double user_max_b, double min_b, slc_plan *p, char *why, size_t wn)
{
    slc_plan l;
    slc_plan *q = p ? p : &l;
    memset(q, 0, sizeof *q);
    if (why && wn) why[0] = 0;
    q->fs_b = fs_b; q->free_b = free_b; q->used_b = used_b;
    /* fail closed: a size SRS could not read (NaN, infinite, negative, zero) or a NaN limit never lets the test run */
    if (!(fs_b > 0 && fs_b < 1e18) || !(free_b >= 0 && free_b < 1e18) || !(used_b >= 0 && used_b < 1e18) || isnan(user_max_b)) {
        if (why && wn) snprintf(why, wn, "the size or free space of this file system could not be read");
        q->write_b = 0;
        return 0;
    }
    q->margin_b = fs_b * SLC_MARGIN_FRAC;
    if (q->margin_b < SLC_MARGIN_MIN_B) q->margin_b = SLC_MARGIN_MIN_B;
    if (q->margin_b > SLC_MARGIN_MAX_B) q->margin_b = SLC_MARGIN_MAX_B;
    q->used_pct = fs_b > 0 ? used_b * 100.0 / fs_b : 0;
    double w = free_b - q->margin_b;
    if (w > SLC_CAP_B) w = SLC_CAP_B;
    if (user_max_b > 0 && w > user_max_b) w = user_max_b;
    if (w < 0) w = 0;
    q->write_b = w;
    if (!(w > 0 && w >= min_b)) {   /* written this way so a NaN refuses */
        if (why && wn) {
            if (user_max_b > 0 && user_max_b < min_b && free_b - q->margin_b >= min_b)
                snprintf(why, wn, "the limit you set (%.0f GB) is below the %.0f GB this test needs to write",
                         user_max_b / 1e9, min_b / 1e9);
            else {   /* free rounded down, the need rounded up: the two never look equal when refused (the 1e-6 keeps
                        a whole number that floating point made a hair larger, such as 300.00000000000006, from going up;
                        if that ever makes them meet, plain ceil is used: free < margin + min here, so then they differ) */
                double f = floor(free_b / 1e9), m = ceil(q->margin_b / 1e9 - 1e-6), n = ceil(min_b / 1e9 - 1e-6);
                if (f >= m + n) { m = ceil(q->margin_b / 1e9); n = ceil(min_b / 1e9); }
                snprintf(why, wn, "not enough free space: this test keeps at least %.0f GB free on this file system and needs "
                         "%.0f GB to write, so it needs %.0f GB free; there are %.0f GB free",
                         m, n, m + n, f);
            }
        }
        q->write_b = 0;
        return 0;
    }
    return 1;
}

void slc_knee_init(slc_knee *k) { memset(k, 0, sizeof *k); }

/* the drop: the first of the k->below seconds judged below (the newest JUDGED sample, nj - 1, is the last of them: a kept
   partial last interval after it is never judged), then back up to SLC_SMOOTH-1 seconds to the first single second that
   was already below (the smoothing lags behind it) */
static void set_knee(slc_knee *k)
{
    int r = k->nj - k->below, lo = r - (SLC_SMOOTH - 1);
    if (lo < 0) lo = 0;
    int knee = r;
    for (int j = lo; j <= r; j++)
        if (k->mbs[j] < SLC_DROP_FRAC * k->ref) { knee = j; break; }
    k->found = 1; k->knee = knee;
}

int slc_knee_add(slc_knee *k, double mbs, double gb_total)
{
    if (k->n >= SLC_MAXS) return 2;
    int i = k->n++;
    k->nj = k->n;   /* a whole second: judged */
    k->mbs[i] = mbs; k->gb[i] = gb_total; k->len[i] = 1;
    if (i + 1 >= SLC_REF_WIN) {
        double s = 0;
        for (int j = i - SLC_REF_WIN + 1; j <= i; j++) s += k->mbs[j];
        s /= SLC_REF_WIN;
        if (s > k->ref) k->ref = s;
    }
    if (k->found) return 0;
    if (i + 1 < SLC_REF_WIN) { k->below = 0; return 0; }
    int from = i - SLC_SMOOTH + 1;
    if (from < 0) from = 0;
    double s = 0;
    for (int j = from; j <= i; j++) s += k->mbs[j];
    s /= (i - from + 1);
    if (s < SLC_DROP_FRAC * k->ref) k->below++; else k->below = 0;
    if (k->below >= SLC_DROP_SECS) { set_knee(k); return 1; }
    return 0;
}

int slc_knee_finish(slc_knee *k)
{
    if (k->found) return 1;
    if (k->n < SLC_REF_WIN || k->below < SLC_END_SECS) return 0;
    set_knee(k);
    k->end = 1;
    return 1;
}

double slc_knee_secs_from(const slc_knee *k, int i)
{
    double t = 0;
    for (int j = i < 0 ? 0 : i; j < k->n; j++) t += k->len[j];
    return t;
}

int slc_knee_add_part(slc_knee *k, double mbs, double gb_total, double secs)
{
    if (!(secs > 0)) return 0;
    if (secs > 1) secs = 1;
    if (secs >= SLC_PART_MIN || k->n == 0) {   /* kept, but never judged: it moves neither the reference nor the count of
                                                  seconds below, so a fraction of a second can neither make nor confirm a drop */
        if (k->n >= SLC_MAXS) return 2;
        int i = k->n++;
        k->mbs[i] = mbs; k->gb[i] = gb_total; k->len[i] = secs;
        return 0;
    }
    int i = k->n - 1;   /* merged: the last sample now also covers these secs */
    double l = k->len[i] + secs;
    k->mbs[i] = (k->mbs[i] * k->len[i] + mbs * secs) / l;
    k->len[i] = l;
    k->gb[i] = gb_total;
    return 0;
}

double slc_knee_mean(const slc_knee *k, int from, int to)
{
    if (from < 0) from = 0;
    if (to > k->n) to = k->n;
    if (to <= from) return -1;
    double s = 0, t = 0;
    for (int i = from; i < to; i++) { s += k->mbs[i] * k->len[i]; t += k->len[i]; }
    return t > 0 ? s / t : -1;
}

int slc_rows(const slc_knee *k, int step, int *end, double *mbs, int max)
{
    int nr = 0, start = 0;
    if (step < 1) step = 1;
    for (int i = 0; i < k->n && nr < max; i++) {
        int cut = (i + 1) % step == 0 || i == k->n - 1 || (k->found && (i == k->knee - 1 || i == k->knee));
        if (!cut) continue;
        end[nr] = i; mbs[nr] = slc_knee_mean(k, start, i + 1);
        nr++; start = i + 1;
    }
    if (nr >= 2) {   /* a short last row: folded into the one before, never across the knee */
        int a = end[nr - 2] + 1, b = end[nr - 1];
        double t = 0;
        for (int i = a; i <= b; i++) t += k->len[i];
        int knee_side = k->found && (end[nr - 2] == k->knee - 1 || end[nr - 2] == k->knee || (a <= k->knee && k->knee <= b));
        if (t < SLC_ROW_MIN_S && !knee_side) {
            int s0 = nr >= 3 ? end[nr - 3] + 1 : 0;
            end[nr - 2] = b; mbs[nr - 2] = slc_knee_mean(k, s0, b + 1);
            nr--;
        }
    }
    return nr;
}

double slc_knee_end_mbs(const slc_knee *k)
{
    int from = k->n;
    double t = 0;
    while (from > 0 && t < SLC_REF_WIN - 1e-9) t += k->len[--from];   /* whole samples back to at least 5 s (all in a shorter run) */
    return slc_knee_mean(k, from, k->n);
}

int slc_knee_has_best(const slc_knee *k) { return k->nj >= SLC_REF_WIN && k->ref > 0; }

void slc_knee_result(const slc_knee *k, double *cache_gb, double *cache_mbs, double *after_mbs)
{
    double g, c, a;
    if (k->found) {
        g = k->knee > 0 ? k->gb[k->knee - 1] : 0;
        c = k->knee > 0 ? slc_knee_mean(k, 0, k->knee) : 0;
        a = slc_knee_mean(k, k->knee, k->n);
    } else {
        g = -1; a = -1;
        c = slc_knee_has_best(k) ? k->ref : k->n > 0 ? slc_knee_mean(k, 0, k->n) : 0;
    }
    if (cache_gb) *cache_gb = g;
    if (cache_mbs) *cache_mbs = c;
    if (after_mbs) *after_mbs = a;
}

int slc_space_step(double done_b, double next_b, int held_now, int held_seen, double free_b, double margin_b, double write_b,
                   double *limit, int *use_sample)
{
    double lim;
    if (use_sample) *use_sample = !held_seen;
    if (!(free_b >= margin_b)) { if (limit) *limit = done_b; return SLC_SP_LOW; }   /* NaN refuses too */
    lim = done_b + (free_b - margin_b);   /* writes in flight already count in free_b */
    if (lim > write_b) lim = write_b;
    if (lim < done_b) lim = done_b;
    if (limit) *limit = lim;
    if (held_now && next_b + SLC_IO_B > lim) return SLC_SP_LIMIT;
    return SLC_SP_GO;
}

long slc_parse_hmpre(const char *t)
{
    if (!t) return -1;
    for (const char *p = t; *p; ) {
        const char *e = strchr(p, '\n');
        const char *q = p;
        while (*q == ' ' || *q == '\t') q++;
        if (!strncmp(q, "hmpre", 5) && (q[5] == ' ' || q[5] == '\t' || q[5] == ':')) {
            const char *c = strchr(q, ':');
            if (c && (!e || c < e)) {
                char *end;
                long v = strtol(c + 1, &end, 10);   /* nvme-cli prints it in decimal; base 10 so a leading 0 is not octal */
                while (*end == ' ' || *end == '\t' || *end == '\r') end++;
                if (end != c + 1 && v >= 0 && (*end == '\n' || !*end)) return v;   /* "0x10" or "16384abc": not a number */
            }
        }
        if (!e) break;
        p = e + 1;
    }
    return -1;
}

long slc_parse_hmb_log(const char *t, const char *ctrl)
{
    long found = -1;
    if (!t || !ctrl || !*ctrl) return -1;
    size_t cl = strlen(ctrl);
    for (const char *p = t; *p; ) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[512];
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, p, len); line[len] = 0;
        for (char *h = line; (h = strstr(h, ctrl)); h++) {
            if (h > line && isalnum((unsigned char)h[-1])) continue;
            if (strncmp(h + cl, ": allocated ", 12)) continue;
            long v; char unit[8];
            if (sscanf(h + cl + 12, "%ld %7s", &v, unit) == 2 && !strcmp(unit, "MiB") && strstr(h, "host memory buffer") && v > 0)
                found = v;
            break;
        }
        if (!e) break;
        p = e + 1;
    }
    return found;
}

void slc_dram_line(int nvme, long hmpre, long hmb_log_mib, char *out, size_t n)
{
    if (!out || !n) return;
    if (!nvme) { snprintf(out, n, "not checked (only NVMe drives report it)"); return; }
    if (hmpre > 0) {
        char mib[32];
        if (hmpre % 256 == 0) snprintf(mib, sizeof mib, "%ld MiB", hmpre / 256);
        else snprintf(mib, sizeof mib, "%.1f MiB", hmpre / 256.0);
        snprintf(out, n, "DRAM-less: borrows %s of the PC's RAM as its map cache (Host Memory Buffer = HMPRE %ld x 4 KiB)", mib, hmpre);
    } else if (hmpre == 0) {
        snprintf(out, n, "doesn't use system memory as a cache (HMB); likely has its own DRAM (HMPRE = 0)");
    } else if (hmb_log_mib > 0) {
        snprintf(out, n, "DRAM-less: the kernel gave it %ld MiB of the PC's RAM (Host Memory Buffer; from the kernel log)", hmb_log_mib);
    } else {
        snprintf(out, n, "unknown (needs root: Menu > Run as root, or pkexec srs-root)");
    }
}

static int cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

int slc_btrfs_members(const char *sysfs, const char *devname, char (*out)[64], int max)
{
    if (!sysfs || !devname || !*devname || !out || max <= 0) return 0;
    DIR *d = opendir(sysfs);
    if (!d) return 0;
    int count = 0;
    struct dirent *e;
    while (count == 0 && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        if (snprintf(path, sizeof path, "%s/%s/devices", sysfs, e->d_name) >= (int)sizeof path) continue;
        DIR *dd = opendir(path);
        if (!dd) continue;
        char names[64][64];
        int nn = 0, has = 0;
        struct dirent *f;
        while ((f = readdir(dd))) {
            if (f->d_name[0] == '.' || strlen(f->d_name) >= 64 || nn >= 64) continue;
            strcpy(names[nn++], f->d_name);
            if (!strcmp(f->d_name, devname)) has = 1;
        }
        closedir(dd);
        if (has) {
            qsort(names, nn, 64, cmp_names);
            count = nn < max ? nn : max;
            for (int i = 0; i < count; i++) strcpy(out[i], names[i]);
        }
    }
    closedir(d);
    return count;
}
