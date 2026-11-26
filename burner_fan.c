/* burner_fan.c - SRS Burner's fan rules (see burner_fan.h). Pure: no I/O, no globals, no allocation.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_fan.h"

#include <stdio.h>
#include <string.h>

/* a whole number 0 .. 100000 at *s (digits only); -1 = none. *s moves past it */
static long num(const char **s)
{
    long v = 0;
    int d = 0;
    while (**s >= '0' && **s <= '9') {
        v = v * 10 + (**s - '0');
        (*s)++;
        if (++d > 6) return -1;
    }
    return d ? v : -1;
}

/* the next line of t into l (without its newline, at most n - 1 bytes; a longer line counts as unreadable: -1);
   0 = no more lines */
static int line(const char **t, char *l, size_t n)
{
    size_t k = 0;
    if (!**t) return 0;
    while (**t && **t != '\n') {
        if (k + 1 >= n) return -1;
        l[k++] = **t;
        (*t)++;
    }
    if (**t == '\n') (*t)++;
    l[k] = 0;
    return 1;
}

int bf_parse_curve(const char *text, bf_curve *c)
{
    char l[200];
    const char *t = text;
    int r, in_range = 0;
    memset(c, 0, sizeof *c);
    c->t_lo = c->t_hi = c->s_lo = c->s_hi = BF_NONE;
    if (!text) return -1;
    if (line(&t, l, sizeof l) != 1 || strcmp(l, "OD_FAN_CURVE:")) return -1;
    while ((r = line(&t, l, sizeof l)) == 1) {
        const char *p = l;
        long a, b, x;
        if (!in_range) {
            if (!strcmp(l, "OD_RANGE:")) { in_range = 1; continue; }
            if ((x = num(&p)) != c->n || *p++ != ':' || *p++ != ' ' || (a = num(&p)) < 0 || *p++ != 'C' || *p++ != ' ' ||
                (b = num(&p)) < 0 || *p++ != '%' || *p) return -1;
            if (c->n >= BF_MAX_PTS) return -1;
            c->p[c->n].t_c = (int)a;
            c->p[c->n].pct = (int)b;
            c->n++;
        } else if (!strncmp(l, "FAN_CURVE(hotspot temp): ", 25)) {
            p = l + 25;
            if ((a = num(&p)) < 0 || *p++ != 'C' || *p++ != ' ' || (b = num(&p)) < 0 || *p++ != 'C' || *p) return -1;
            c->t_lo = (int)a; c->t_hi = (int)b;
        } else if (!strncmp(l, "FAN_CURVE(fan speed): ", 22)) {
            p = l + 22;
            if ((a = num(&p)) < 0 || *p++ != '%' || *p++ != ' ' || (b = num(&p)) < 0 || *p++ != '%' || *p) return -1;
            c->s_lo = (int)a; c->s_hi = (int)b;
        } else return -1;
    }
    if (r < 0 || !c->n) return -1;
    return 0;
}

int bf_parse_value(const char *text, const char *head, const char *key, bf_value *v)
{
    char l[200], h[80];
    const char *t = text, *p;
    long a, b;
    size_t kl = key ? strlen(key) : 0;
    memset(v, 0, sizeof *v);
    v->v = v->lo = v->hi = BF_NONE;
    if (!text || !head || !key) return -1;
    snprintf(h, sizeof h, "%s:", head);
    if (line(&t, l, sizeof l) != 1 || strcmp(l, h)) return -1;
    if (line(&t, l, sizeof l) != 1) return -1;
    p = l;
    if ((a = num(&p)) < 0 || *p) return -1;
    v->v = (int)a;
    if (line(&t, l, sizeof l) == 1) {
        if (strcmp(l, "OD_RANGE:") || line(&t, l, sizeof l) != 1 || strncmp(l, key, kl) || l[kl] != ':' || l[kl + 1] != ' ') return -1;
        p = l + kl + 2;
        if ((a = num(&p)) < 0 || *p++ != ' ' || (b = num(&p)) < 0 || *p) return -1;
        v->lo = (int)a; v->hi = (int)b;
        if (*t) return -1;
    }
    v->have = 1;
    return 0;
}

int bf_parse_points(const char *s, bf_pt *out, int max, int *n, char *why, size_t wn)
{
    const char *p = s;
    *n = 0;
    if (wn) why[0] = 0;
    if (!s || !*s) { snprintf(why, wn, "no fan curve was given (TEMPERATURE:SPEED,... such as 40:30,55:45,70:70,80:90,85:100)"); return -1; }
    for (;;) {
        long a, b;
        if ((a = num(&p)) < 0 || a > 255 || *p++ != ':' || (b = num(&p)) < 0 || b > 255) {
            snprintf(why, wn, "a fan curve is TEMPERATURE:SPEED pairs (whole numbers, C and %%) with commas between and no spaces, "
                     "such as 40:30,55:45,70:70,80:90,85:100");
            return -1;
        }
        if (*n >= max) { snprintf(why, wn, "a fan curve has at most %d points", max); return -1; }
        out[*n].t_c = (int)a;
        out[*n].pct = (int)b;
        (*n)++;
        if (!*p) break;
        if (*p++ != ',' || !*p) {
            snprintf(why, wn, "a fan curve is TEMPERATURE:SPEED pairs with commas between and no spaces, such as 40:30,55:45,70:70,80:90,85:100");
            return -1;
        }
    }
    return 0;
}

const char *bf_points_text(const bf_pt *p, int n, char *b, size_t bn)
{
    size_t o = 0;
    int i;
    if (bn) b[0] = 0;
    for (i = 0; i < n && o < bn; i++) o += (size_t)snprintf(b + o, bn - o, "%s%d:%d", i ? "," : "", p[i].t_c, p[i].pct);
    return b;
}

const char *bf_points_words(const bf_pt *p, int n, char *b, size_t bn)
{
    size_t o = 0;
    int i;
    if (bn) b[0] = 0;
    for (i = 0; i < n && o < bn; i++) o += (size_t)snprintf(b + o, bn - o, "%s%d C %d %%", i ? ", " : "", p[i].t_c, p[i].pct);
    return b;
}

int bf_floor_pct(int t_c)
{
    long num_;
    if (t_c <= BF_FLOOR_FROM_C) return BF_MIN_PCT;
    if (t_c >= BF_FULL_C) return 100;
    num_ = (long)(t_c - BF_FLOOR_FROM_C) * (100 - BF_MIN_PCT);
    return BF_MIN_PCT + (int)((num_ + (BF_FULL_C - BF_FLOOR_FROM_C) - 1) / (BF_FULL_C - BF_FLOOR_FROM_C));   /* rounded up */
}

int bf_full_c(const bf_pt *p, int n)
{
    int i;
    for (i = 0; i < n; i++) if (p[i].pct >= 100) return p[i].t_c;
    return BF_NONE;
}

int bf_check_curve(const bf_curve *card, const bf_pt *want, int n, char *why, size_t wn)
{
    int i;
    if (wn) why[0] = 0;
    if (!card || card->n < 2) { snprintf(why, wn, "the card's driver shows no fan curve SRS can set (gpu_od/fan_ctrl/fan_curve)"); return -1; }
    if (card->t_lo == BF_NONE || card->t_hi == BF_NONE || card->s_lo == BF_NONE || card->s_hi == BF_NONE) {
        snprintf(why, wn, "the card's driver does not show the range of its fan curve, so SRS does not set one");
        return -1;
    }
    if (n != card->n) { snprintf(why, wn, "this card's fan curve has %d points; %d were given (always all of them)", card->n, n); return -1; }
    if (card->s_hi < 100) {
        snprintf(why, wn, "the card's driver allows at most %d %% fan speed in its curve, so the curve cannot reach full speed; SRS does not set one", card->s_hi);
        return -1;
    }
    for (i = 0; i < n; i++) {
        const bf_pt *p = &want[i];
        int fl = bf_floor_pct(p->t_c);
        if (p->t_c < card->t_lo || p->t_c > card->t_hi) {
            snprintf(why, wn, "point %d: %d C is outside the driver's range (%d to %d C)", i + 1, p->t_c, card->t_lo, card->t_hi); return -1;
        }
        if (p->pct < card->s_lo || p->pct > card->s_hi) {
            snprintf(why, wn, "point %d: %d %% is outside the driver's range (%d to %d %%)", i + 1, p->pct, card->s_lo, card->s_hi); return -1;
        }
        if (i && p->t_c <= want[i - 1].t_c) {
            snprintf(why, wn, "point %d: %d C must be higher than point %d's %d C (the temperatures rise from left to right)", i + 1, p->t_c, i, want[i - 1].t_c);
            return -1;
        }
        if (i && p->pct < want[i - 1].pct) {
            snprintf(why, wn, "point %d: %d %% is slower than point %d's %d %% - a fan curve SRS writes never gets slower when the card gets hotter",
                     i + 1, p->pct, i, want[i - 1].pct);
            return -1;
        }
        if (p->pct < BF_MIN_PCT) {
            snprintf(why, wn, "point %d: %d %% is below SRS's safe minimum of %d %%", i + 1, p->pct, BF_MIN_PCT); return -1;
        }
        if (p->pct < fl) {
            snprintf(why, wn, "point %d: %d %% at %d C is too slow - SRS's safe minimum at %d C is %d %% (it rises from %d %% at %d C to 100 %% at %d C), "
                     "so the card cannot overheat on this curve", i + 1, p->pct, p->t_c, p->t_c, fl, BF_MIN_PCT, BF_FLOOR_FROM_C, BF_FULL_C);
            return -1;
        }
    }
    if (want[n - 1].pct != 100 || want[n - 1].t_c > BF_FULL_C) {
        snprintf(why, wn, "the last point must be 100 %% at %d C or lower (it is %d %% at %d C): from there up the fans run at full speed, "
                 "SRS's hard temperature fallback", BF_FULL_C, want[n - 1].pct, want[n - 1].t_c);
        return -1;
    }
    return 0;
}

int bf_curve_is(const bf_curve *card, const bf_pt *want, int n)
{
    int i;
    if (!card || card->n != n) return 0;
    for (i = 0; i < n; i++) if (card->p[i].t_c != want[i].t_c || card->p[i].pct != want[i].pct) return 0;
    return 1;
}

int bf_check_zero(const bf_value *en, const bf_value *stop, int enable, int stop_c, char *why, size_t wn)
{
    if (wn) why[0] = 0;
    if (!en || !en->have) { snprintf(why, wn, "the card's driver offers no zero-RPM setting (gpu_od/fan_ctrl/fan_zero_rpm_enable)"); return -1; }
    if (enable != 0 && enable != 1) { snprintf(why, wn, "zero RPM is on (1) or off (0)"); return -1; }
    if (en->lo == BF_NONE || en->hi == BF_NONE || enable < en->lo || enable > en->hi) {
        snprintf(why, wn, "the card's driver does not allow zero RPM %s here (its range: %s)", enable ? "on" : "off",
                 en->lo == BF_NONE ? "not shown" : en->lo == en->hi ? (en->lo ? "on only" : "off only") : "0 to 1");
        return -1;
    }
    if (stop_c != BF_NONE) {
        if (!stop || !stop->have) { snprintf(why, wn, "the card's driver offers no zero-RPM stop temperature"); return -1; }
        if (stop->lo == BF_NONE || stop->hi == BF_NONE || stop_c < stop->lo || stop_c > stop->hi) {
            snprintf(why, wn, "%d C is outside the driver's range for the stop temperature (%s)", stop_c, stop->lo == BF_NONE ? "not shown" : "see the card");
            if (stop->lo != BF_NONE) snprintf(why, wn, "%d C is outside the driver's range for the stop temperature (%d to %d C)", stop_c, stop->lo, stop->hi);
            return -1;
        }
        if (stop_c > BF_ZERO_STOP_MAX_C) {
            snprintf(why, wn, "%d C is above the highest zero-RPM stop temperature SRS writes (%d C): the fans could stay off while the card gets warm",
                     stop_c, BF_ZERO_STOP_MAX_C);
            return -1;
        }
    }
    return 0;
}

void bf_suggest(const bf_curve *card, bf_pt *out, int *n)
{
    int i, k = card ? card->n : 0;
    *n = 0;
    if (k < 2 || k > BF_MAX_PTS || !card || card->t_lo == BF_NONE || card->t_hi == BF_NONE || card->s_lo == BF_NONE || card->s_hi < 100) return;
    for (i = 0; i < k; i++) {
        int t = 35 + i * (BF_FULL_C - 35) / (k - 1), s;
        if (t < card->t_lo) t = card->t_lo + i;
        s = i == k - 1 ? 100 : bf_floor_pct(t) + 5;
        if (s < 30) s = 30;
        if (s < card->s_lo) s = card->s_lo;
        if (s > 100) s = 100;
        if (i && s < out[i - 1].pct) s = out[i - 1].pct;
        out[i].t_c = t;
        out[i].pct = s;
    }
    {
        char w[200];
        if (bf_check_curve(card, out, k, w, sizeof w)) return;
    }
    *n = k;
}
