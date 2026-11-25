/* burnerd_req.c - srs-burnerd's strict request reader (see burnerd_req.h).
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon): its request rules (unknown request fields
 * are refused, "request method is required"), ported to C for SRS. Tux Burner is Copyright (C) 2026 Eugene Flanagin,
 * a fork of PenguinBurner by jpietek; both GPL-3.0-or-later. Changes from it: one flat object only (no nested values),
 * a field may not appear twice, nothing may follow the object, a NUL byte or U+0000 is refused, read methods only.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burnerd_req.h"
#include "burner_card.h"

#include <stdio.h>
#include <string.h>

#define BD_MAX_FIELDS 16
#define BD_MAX_STR 256

enum { JV_STR, JV_TRUE, JV_FALSE, JV_NULL, JV_NUM };

typedef struct {
    char key[64];
    int type;
    char str[BD_MAX_STR];
} bd_field;

typedef struct {
    const unsigned char *p, *end;
} bd_cur;

static void ws(bd_cur *c) { while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) c->p++; }

static int hexval(unsigned char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

/* a JSON string into out (at most n - 1 bytes, NUL-terminated). -1 = broken, -2 = too long, -3 = holds U+0000 */
static int str(bd_cur *c, char *out, size_t n)
{
    size_t o = 0;
    if (c->p >= c->end || *c->p != '"') return -1;
    c->p++;
    while (c->p < c->end && *c->p != '"') {
        unsigned ch = *c->p++;
        if (ch < 0x20) return -1;                    /* a raw control character: not JSON */
        if (ch == '\\') {
            if (c->p >= c->end) return -1;
            ch = *c->p++;
            switch (ch) {
            case '"': case '\\': case '/': break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'u': {
                unsigned cp = 0;
                int k;
                if (c->end - c->p < 4) return -1;
                for (k = 0; k < 4; k++) { int h = hexval(c->p[k]); if (h < 0) return -1; cp = cp * 16 + (unsigned)h; }
                c->p += 4;
                if (!cp) return -3;
                if (cp >= 0x80) {   /* no request word is outside ASCII: keep a stand-in, the word then matches nothing */
                    if (cp >= 0xd800 && cp <= 0xdfff) return -1;   /* half of a pair: refused rather than guessed */
                    ch = '?';
                } else ch = cp;
                break;
            }
            default: return -1;
            }
        }
        if (o + 1 >= n) return -2;
        out[o++] = (char)ch;
    }
    if (c->p >= c->end) return -1;
    c->p++;
    out[o] = 0;
    return 0;
}

static int lit(bd_cur *c, const char *w)
{
    size_t l = strlen(w);
    if ((size_t)(c->end - c->p) < l || memcmp(c->p, w, l)) return 0;
    c->p += l;
    return 1;
}

/* a JSON number (its whole grammar); the value itself is not needed by any method of this version */
static int num(bd_cur *c)
{
    int digits = 0;
    if (c->p < c->end && *c->p == '-') c->p++;
    if (c->p < c->end && *c->p == '0') { c->p++; digits = 1; }
    else while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 40) return 0; }
    if (!digits) return 0;
    if (c->p < c->end && *c->p == '.') {
        c->p++;
        digits = 0;
        while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 40) return 0; }
        if (!digits) return 0;
    }
    if (c->p < c->end && (*c->p == 'e' || *c->p == 'E')) {
        c->p++;
        if (c->p < c->end && (*c->p == '+' || *c->p == '-')) c->p++;
        digits = 0;
        while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 6) return 0; }
        if (!digits) return 0;
    }
    return 1;
}

/* a word from the request, made safe to repeat in an answer: printable ASCII only, at most 40 letters */
static void shown(const char *s, char *out, size_t n)
{
    size_t o = 0;
    for (; *s && o + 4 < n && o < 40; s++) out[o++] = (*s >= 0x20 && *s < 0x7f && *s != '"' && *s != '\\') ? *s : '?';
    if (*s && o + 4 < n) { memcpy(out + o, "...", 3); o += 3; }
    out[o] = 0;
}

static const struct { int id; const char *name; const char *fields[3]; } methods[] = {
    { BDM_STATUS, "status", { NULL } },
    { BDM_GPU_CAPABILITIES, "gpu_capabilities", { "pci", "wake", NULL } },
    { BDM_GPU_TELEMETRY, "gpu_telemetry", { "pci", "wake", NULL } },
};

const char *bd_method_name(int method)
{
    size_t i;
    for (i = 0; i < sizeof methods / sizeof methods[0]; i++) if (methods[i].id == method) return methods[i].name;
    return "";
}

#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); return -1; } while (0)

int bd_parse(const char *line, size_t len, bd_request *rq, char *err, size_t errn)
{
    bd_field f[BD_MAX_FIELDS];
    bd_cur c;
    int nf = 0, i, m = -1, r;
    size_t k;
    char w[64];
    memset(rq, 0, sizeof *rq);
    if (errn) err[0] = 0;
    if (!line || len > BD_MAX_LINE) FAIL("the request line is longer than %d bytes", BD_MAX_LINE);
    if (memchr(line, 0, len)) FAIL("the request holds a NUL byte");
    c.p = (const unsigned char *)line;
    c.end = c.p + len;
    ws(&c);
    if (c.p >= c.end || *c.p != '{') FAIL("a request must be one JSON object, such as {\"method\":\"status\"}");
    c.p++;
    ws(&c);
    if (c.p < c.end && *c.p == '}') c.p++;
    else for (;;) {
        bd_field *x;
        if (nf >= BD_MAX_FIELDS) FAIL("the request has more than %d fields", BD_MAX_FIELDS);
        x = &f[nf];
        memset(x, 0, sizeof *x);
        if ((r = str(&c, x->key, sizeof x->key)) == -2) FAIL("a field name in the request is too long");
        if (r == -3) FAIL("a field name holds the character U+0000");
        if (r) FAIL("the request is not valid JSON (a field name was expected)");
        for (i = 0; i < nf; i++)
            if (!strcmp(f[i].key, x->key)) { shown(x->key, w, sizeof w); FAIL("the field %s appears twice in the request", w); }
        ws(&c);
        if (c.p >= c.end || *c.p != ':') FAIL("the request is not valid JSON (':' was expected)");
        c.p++;
        ws(&c);
        if (c.p >= c.end) FAIL("the request is not valid JSON (it ends too early)");
        if (*c.p == '"') {
            x->type = JV_STR;
            if ((r = str(&c, x->str, sizeof x->str)) == -2) { shown(x->key, w, sizeof w); FAIL("the value of %s is too long", w); }
            if (r == -3) FAIL("a value holds the character U+0000");
            if (r) FAIL("the request is not valid JSON (a broken string)");
        } else if (lit(&c, "true")) x->type = JV_TRUE;
        else if (lit(&c, "false")) x->type = JV_FALSE;
        else if (lit(&c, "null")) x->type = JV_NULL;
        else if (*c.p == '{' || *c.p == '[') { shown(x->key, w, sizeof w); FAIL("the field %s holds a list or an object; this service accepts only plain values", w); }
        else if (num(&c)) x->type = JV_NUM;
        else FAIL("the request is not valid JSON (a value was expected)");
        nf++;
        ws(&c);
        if (c.p < c.end && *c.p == ',') { c.p++; ws(&c); continue; }
        if (c.p < c.end && *c.p == '}') { c.p++; break; }
        FAIL("the request is not valid JSON (',' or '}' was expected)");
    }
    ws(&c);
    if (c.p != c.end) FAIL("there is more after the request object; send one object per line");

    for (i = 0; i < nf; i++) if (!strcmp(f[i].key, "method")) break;
    if (i == nf || f[i].type != JV_STR || !f[i].str[0]) FAIL("request method is required");
    for (k = 0; k < sizeof methods / sizeof methods[0]; k++) if (!strcmp(methods[k].name, f[i].str)) m = (int)k;
    if (m < 0) {
        shown(f[i].str, w, sizeof w);
        FAIL("unknown method: %s (this srs-burnerd only reads; it knows status, gpu_capabilities and gpu_telemetry, and nothing that changes a card)", w);
    }
    rq->method = methods[m].id;
    for (i = 0; i < nf; i++) {
        const bd_field *x = &f[i];
        int known = 0, j;
        if (!strcmp(x->key, "method")) continue;
        for (j = 0; methods[m].fields[j]; j++) if (!strcmp(methods[m].fields[j], x->key)) known = 1;
        if (!known) { shown(x->key, w, sizeof w); FAIL("unknown request field: %s", w); }
        if (!strcmp(x->key, "pci")) {
            if (x->type != JV_STR || !bc_pci_ok(x->str)) FAIL("the field pci must be a PCI address such as 0000:03:00.0");
            for (j = 0; x->str[j]; j++) rq->pci[j] = (char)(x->str[j] >= 'A' && x->str[j] <= 'F' ? x->str[j] + 32 : x->str[j]);
            rq->pci[j] = 0;
            rq->has_pci = 1;
        } else if (!strcmp(x->key, "wake")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field wake must be true or false");
            rq->wake = x->type == JV_TRUE;
        }
    }
    return 0;
}
