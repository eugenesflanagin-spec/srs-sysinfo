/* tjson.c - a small JSON reader for the answers SRS reads from other programs (SRS's GPU service, the GPU Burnin
 * child of a search): find a key, an array element, a number or a string, never more. It reads text that another
 * program wrote, so every function stops at the end of the text and at broken JSON (NULL / 0), and nothing is ever
 * allocated. Moved out of gpu_tune.c in SRS 3.0 phase 6 so the search runner (burner_search.c) and its fuzz test
 * use the same reader. No locale: numbers are read the same way in every locale.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "tjson.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

/* a decimal number, read the same way in every locale (GTK sets the user's, where strtod may want a comma).
   Returns the end of the number, or s when there is none. 3.0 phase 8 triple check: a number too large for a double
   (an exponent past 1e308, or more than 308 digits) is no number - *out is always finite */
const char *tj_decimal(const char *s, double *out)
{
    const char *p = s;
    double v = 0, scale = 0.1;
    int neg = 0, digits = 0;
    if (*p == '-') { neg = 1; p++; } else if (*p == '+') p++;
    for (; isdigit((unsigned char)*p); p++, digits++) v = v * 10 + (*p - '0');
    if (*p == '.') for (p++; isdigit((unsigned char)*p); p++, digits++, scale /= 10) v += (*p - '0') * scale;
    if (!digits) return s;
    if (*p == 'e' || *p == 'E') {   /* an exponent: rare in these answers, read it anyway */
        const char *q = p + 1;
        int en = 0, ex = 0;
        if (*q == '-') { en = 1; q++; } else if (*q == '+') q++;
        if (isdigit((unsigned char)*q)) {
            for (; isdigit((unsigned char)*q) && ex < 400; q++) ex = ex * 10 + (*q - '0');
            while (isdigit((unsigned char)*q)) q++;   /* (a longer exponent is past 400 anyway) */
            if (ex > 400) ex = 400;
            while (ex-- > 0 && isfinite(v)) v = en ? v / 10 : v * 10;
            p = q;
        }
    }
    if (!isfinite(v)) return s;
    *out = neg ? -v : v;
    return p;
}

/* ------------------------------------------------------------------ a small JSON reader (the service's answers) */
const char *tj_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; return p; }

const char *tj_skip_str(const char *p)
{
    if (*p != '"') return NULL;
    for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
    return *p == '"' ? p + 1 : NULL;
}

/* the end of one value; NULL = broken JSON */
const char *tj_skip(const char *p, int depth)
{
    p = tj_ws(p);
    if (depth > 40) return NULL;
    if (*p == '"') return tj_skip_str(p);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        int obj = *p == '{';
        p = tj_ws(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (obj) {
                if (!(p = tj_skip_str(tj_ws(p)))) return NULL;
                p = tj_ws(p);
                if (*p != ':') return NULL;
                p++;
            }
            if (!(p = tj_skip(p, depth + 1))) return NULL;
            p = tj_ws(p);
            if (*p == ',') { p++; continue; }
            return *p == close ? p + 1 : NULL;
        }
    }
    if (!*p) return NULL;
    {   /* number, true, false, null. 3.0 phase 10 triple check: a value of no length (",,", ":}", "[,") is broken JSON -
           returned as it was, its caller never moved on (tj_at's loop gave the same element for every index) */
        const char *b = p;
        while (*p && *p != ',' && *p != '}' && *p != ']' && *p != '{' && *p != '[' && *p != '"' && *p != ':' && !isspace((unsigned char)*p)) p++;
        return p == b ? NULL : p;
    }
}

/* the value of a key of the object at v; NULL = not an object or no such key */
const char *tj_key(const char *v, const char *key)
{
    size_t kl = strlen(key);
    if (!v) return NULL;
    v = tj_ws(v);
    if (*v != '{') return NULL;
    v = tj_ws(v + 1);
    while (*v == '"') {
        const char *ke = tj_skip_str(v), *val;
        int hit;
        if (!ke) return NULL;
        hit = (size_t)(ke - v - 2) == kl && !strncmp(v + 1, key, kl);
        val = tj_ws(ke);
        if (*val != ':') return NULL;
        val = tj_ws(val + 1);
        if (hit) return val;
        if (!(v = tj_skip(val, 0))) return NULL;
        v = tj_ws(v);
        if (*v == ',') v = tj_ws(v + 1);
    }
    return NULL;
}

const char *tj_at(const char *v, int i)   /* element i of the array at v */
{
    if (!v) return NULL;
    v = tj_ws(v);
    if (*v != '[') return NULL;
    v = tj_ws(v + 1);
    if (i < 0 || i >= TJ_MAX_ELEMS) return NULL;   /* (3.0 phase 10 triple check: every caller's loop ends) */
    while (*v && *v != ']') {
        const char *e = tj_skip(v, 0);
        if (!e) return NULL;   /* (a broken element is never given out) */
        if (i-- == 0) return v;
        v = e;
        v = tj_ws(v);
        if (*v == ',') v = tj_ws(v + 1);
        else if (*v != ']') return NULL;   /* two values without a comma: broken */
    }
    return NULL;
}

int tj_num(const char *v, int *out)   /* a number, rounded; TJ_NONE for null or anything else */
{
    const char *e;
    double d = 0;
    *out = TJ_NONE;
    if (!v) return 0;
    v = tj_ws(v);
    if (*v != '-' && !isdigit((unsigned char)*v)) return 0;
    e = tj_decimal(v, &d);
    if (e == v || d > 1e9 || d < -1e9) return 0;
    *out = (int)(d < 0 ? d - 0.5 : d + 0.5);
    return 1;
}

int tj_text(const char *v, char *out, size_t n)   /* a string value, simple escapes undone */
{
    size_t o = 0;
    out[0] = 0;
    if (!v) return 0;
    v = tj_ws(v);
    if (*v != '"') return 0;
    for (v++; *v && *v != '"' && o + 1 < n; v++) {
        if (*v == '\\' && v[1]) {
            v++;
            if (*v == 'n' || *v == 't' || *v == 'r') out[o++] = ' ';
            else if (*v == 'u') { out[o++] = '?'; if (strlen(v) >= 5) v += 4; }
            else out[o++] = *v;
        } else if ((unsigned char)*v >= 0x20) out[o++] = *v;
    }
    out[o] = 0;
    return 1;
}

int tj_true(const char *v) { return v && !strncmp(tj_ws(v), "true", 4); }

/* is word one of the strings of the array at v */
int tj_has(const char *v, const char *word)
{
    int i;
    const char *e;
    char s[64];
    for (i = 0; i < TJ_MAX_ELEMS && (e = tj_at(v, i)); i++) if (tj_text(e, s, sizeof s) && !strcmp(s, word)) return 1;
    return 0;
}

