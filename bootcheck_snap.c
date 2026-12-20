/* bootcheck_snap.c - Boot Check's items, snapshot file and comparison (SRS 4.3). See bootcheck.h.
 *
 * The item table (kind, tolerance, label per key), the text snapshot file (one line per item, written through a temp file
 * and renamed, read back defensively: bounded copies, '#' comments, unknown keys kept) and the tolerance-aware compare.
 * An item that could not be read (ok 0), or whose part (root/user) the other snapshot does not have, or that is missing on one
 * side while that side holds an unread group over it (an ok=0 "cpu.co" for "cpu.co.3"), is never a change.
 * File lines: header, seq, boot_id, t_root, t_user, parts, item, end, end.why/waiting/detail/fch/tail, and end.counts
 * ("end.counts <mce_corr> <mce_other> <pstore> <gpu_resets> <from_root> [<quiet_boots>]", written only when one is nonzero; the
 * sixth number only when it is not 0). Pure: no hardware, only the snapshot file it is given.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bootcheck.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>

/* ---- the item table ------------------------------------------------------------------------------------------------ */
/* key: exact key; ends with '.' = prefix row ("cpu.co." matches "cpu.co.3", the rest is %s in the label);
 * starts with "gpu*." = per card ("gpu*.vbios" matches "gpu0.vbios"; the card number is %s in the label). */
typedef struct { const char *key; int kind; double tol; const char *label; } bc_row;
static const bc_row rows[] = {
    /* identity */
    { "board",              BC_IDENTITY, 0, "Board" },
    { "bios.version",       BC_IDENTITY, 0, "BIOS version" },
    { "bios.date",          BC_IDENTITY, 0, "BIOS date" },
    { "bios.agesa",         BC_IDENTITY, 0, "AGESA version" },
    { "cpu.model",          BC_IDENTITY, 0, "CPU model" },
    { "mem.dimms",          BC_IDENTITY, 0, "Memory modules (DIMMs)" },
    { "gpu*.vbios",         BC_IDENTITY, 0, "GPU %s VBIOS version" },
    /* settings */
    { "mem.mts",            BC_SETTING, 0, "Memory speed" },
    { "mem.fclk",           BC_SETTING, BC_FABRIC_TOL_MHZ, "FCLK (fabric clock)" },
    { "mem.uclk",           BC_SETTING, BC_FABRIC_TOL_MHZ, "UCLK (memory controller clock)" },
    { "mem.mclk",           BC_SETTING, BC_FABRIC_TOL_MHZ, "MCLK (memory clock)" },
    { "mem.ratio",          BC_SETTING, 0, "UCLK:MCLK ratio" },
    { "mem.expo",           BC_SETTING, 0, "EXPO/XMP profile" },
    { "mem.timing.",        BC_SETTING, 0, "Memory timing %s" },
    { "mem.interleave",     BC_SETTING, 0, "Memory interleaving" },
    { "cpu.co.",            BC_SETTING, 0, "Curve Optimizer core %s" },
    { "cpu.pbo.ppt",        BC_SETTING, 0, "PBO power limit (PPT)" },
    { "cpu.pbo.tdc",        BC_SETTING, 0, "PBO current limit (TDC)" },
    { "cpu.pbo.edc",        BC_SETTING, 0, "PBO peak current limit (EDC)" },
    { "cpu.boost",          BC_SETTING, 0, "Boost" },
    { "cpu.fmax",           BC_SETTING, 0, "Boost clock limit (Fmax)" },
    { "cpu.epp",            BC_SETTING, 0, "Energy preference (EPP)" },
    { "cpu.pstate_driver",  BC_SETTING, 0, "CPU frequency driver" },
    { "gpu*.od.voltage_mv", BC_SETTING, 0, "GPU %s voltage offset" },
    { "gpu*.od.sclk_off",   BC_SETTING, 0, "GPU %s core clock offset" },
    { "gpu*.od.mclk_max",   BC_SETTING, 0, "GPU %s memory clock limit" },
    { "gpu*.power_cap_w",   BC_SETTING, 0, "GPU %s power limit" },
    /* measured */
    { "cpu.eclk",           BC_MEASURED, BC_ECLK_TOL_MHZ, "Base clock (eCLK)" },
    /* software */
    { "cpu.microcode",      BC_SOFTWARE, 0, "CPU microcode" },
    { "os.kernel",          BC_SOFTWARE, 0, "Kernel" },
    { "os.cmdline",         BC_SOFTWARE, 0, "Kernel command line" },
    { "os.scheduler",       BC_SOFTWARE, 0, "CPU scheduler" },
    { "os.mesa",            BC_SOFTWARE, 0, "Mesa" },
    { "os.amdgpu_fw",       BC_SOFTWARE, 0, "amdgpu firmware" },
    { "os.x3d_mode",        BC_SOFTWARE, 0, "X3D cache preference switch" },   /* 4.3 Task 28: amd_x3d_vcache's amd_x3d_mode, only where it exists */
};

/* the row for key; *arg = the part a prefix / per-card row stands for (NULL when there is none) */
static const bc_row *row_of(const char *key, char *arg, size_t an)
{
    if (arg && an) arg[0] = 0;
    if (!key || !*key) return NULL;
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        const char *rk = rows[i].key;
        size_t l = strlen(rk);
        if (!strncmp(rk, "gpu*.", 5)) {
            if (strncmp(key, "gpu", 3)) continue;
            const char *p = key + 3;
            while (isdigit((unsigned char)*p)) p++;
            if (p == key + 3 || *p != '.' || strcmp(p, rk + 4)) continue;
            if (arg && an) snprintf(arg, an, "%.*s", (int)(p - (key + 3)), key + 3);
            return &rows[i];
        }
        if (rk[l - 1] == '.') {
            if (!strncmp(key, rk, l) && key[l]) { if (arg && an) snprintf(arg, an, "%s", key + l); return &rows[i]; }
            continue;
        }
        if (!strcmp(key, rk)) return &rows[i];
    }
    return NULL;
}

int bc_kind_of(const char *key)
{
    char a[BC_KEY];
    const bc_row *r = row_of(key, a, sizeof a);
    return r ? r->kind : -1;
}

double bc_tol_of(const char *key)
{
    char a[BC_KEY];
    const bc_row *r = row_of(key, a, sizeof a);
    return r ? r->tol : 0;
}

void bc_label(const char *key, char *out, size_t n)
{
    char a[BC_KEY];
    if (!out || !n) return;
    const bc_row *r = row_of(key, a, sizeof a);
    if (!r) { snprintf(out, n, "%s", key ? key : ""); return; }
    if (strstr(r->label, "%s")) snprintf(out, n, r->label, a);   /* labels hold at most one %s, argument only */
    else snprintf(out, n, "%s", r->label);
}

/* ---- the in-memory snapshot ---------------------------------------------------------------------------------------- */
static int key_ok(const char *key)
{
    if (!key || !*key || strlen(key) >= BC_KEY) return 0;
    for (const char *p = key; *p; p++)
        if ((unsigned char)*p <= ' ' || (unsigned char)*p == 0x7f) return 0;
    return 1;
}

int bc_snap_set(bc_snap *s, const char *key, int part, int ok, const char *val)
{
    if (!s || !key_ok(key)) return -1;
    bc_item *it = NULL;
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->it[i].key, key)) { it = &s->it[i]; break; }
    if (!it) {
        if (s->n >= BC_MAX_ITEMS) return -1;
        it = &s->it[s->n++];
        memset(it, 0, sizeof *it);
        snprintf(it->key, sizeof it->key, "%s", key);
    }
    int k = bc_kind_of(key);
    it->kind = k < 0 ? BC_SOFTWARE : k;   /* an unknown key is informational: shown, never notified */
    it->part = part;
    it->ok = ok ? 1 : 0;
    snprintf(it->val, sizeof it->val, "%s", val ? val : "");
    return 0;
}

const bc_item *bc_snap_get(const bc_snap *s, const char *key)
{
    if (!s || !key) return NULL;
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->it[i].key, key)) return &s->it[i];
    return NULL;
}

/* ---- the file ------------------------------------------------------------------------------------------------------ */
static void put_clean(FILE *f, const char *s)   /* tabs, newlines and other control characters become spaces */
{
    for (; *s; s++) fputc((unsigned char)*s < ' ' || *s == 0x7f ? ' ' : *s, f);
}

static void put_line(FILE *f, const char *tag, const char *s)
{
    fprintf(f, "%s ", tag);
    put_clean(f, s);
    fputc('\n', f);
}

static void write_body(FILE *f, const bc_snap *s)
{
    fprintf(f, "srs-boot-check %d\nseq %d\nboot_id %s\nt_root %lld\nt_user %lld\nparts %d\n", BC_FORMAT, s->seq,
            s->boot_id, s->t_root, s->t_user, s->parts);
    for (int i = 0; i < s->n; i++) {
        const bc_item *it = &s->it[i];
        fprintf(f, "item %s %d %s ", it->part == BC_PART_USER ? "user" : "root", it->ok ? 1 : 0, it->key);
        put_clean(f, it->val);
        fputc('\n', f);
    }
    if (s->parts & BC_PART_END) {
        const be_result *e = &s->end;
        fprintf(f, "end %s %d %d %lld %lld ", be_class_key(e->cls), e->certain, e->kind, e->last_us, e->event_us);
        put_clean(f, e->client[0] ? e->client : "-");
        fputc('\n', f);
        if (e->why[0]) put_line(f, "end.why", e->why);
        if (e->waiting[0]) put_line(f, "end.waiting", e->waiting);
        if (e->detail[0]) put_line(f, "end.detail", e->detail);
        if (e->fch_have) {
            fprintf(f, "end.fch %x ", e->fch);
            put_clean(f, e->fch_text);
            fputc('\n', f);
        }
        if (e->quiet_boots > 0)   /* (4.3 final review, B14: a sixth number, which a reader of five ignores) */
            fprintf(f, "end.counts %d %d %d %d %d %d\n", e->mce_corr, e->mce_other, e->pstore, e->gpu_resets, e->from_root, e->quiet_boots);
        else if (e->mce_corr || e->mce_other || e->pstore || e->gpu_resets || e->from_root)
            fprintf(f, "end.counts %d %d %d %d %d\n", e->mce_corr, e->mce_other, e->pstore, e->gpu_resets, e->from_root);
        int nt = e->ntail < 0 ? 0 : e->ntail > BE_TAIL ? BE_TAIL : e->ntail;
        for (int i = 0; i < nt; i++)
            if (e->tail[i][0]) put_line(f, "end.tail", e->tail[i]);
    }
}

int bc_snap_write(const char *path, const bc_snap *s)
{
    if (!path || !*path || !s) return -1;
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp) return -1;
    int fd = mkstemp(tmp);   /* same folder; created 0600 */
    if (fd < 0) return -1;
    if (fchmod(fd, 0600) < 0) { close(fd); unlink(tmp); return -1; }
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(tmp); return -1; }
    write_body(f, s);
    int bad = ferror(f) || fflush(f) != 0 || fsync(fd) != 0;
    if (fclose(f) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* one space-separated token from *p (advances past it and one separator); NULL at the end of the line */
static char *tok(char **p)
{
    char *s = *p;
    if (!s || !*s) return NULL;
    char *e = strchr(s, ' ');
    if (e) { *e = 0; *p = e + 1; } else *p = s + strlen(s);
    return s;
}

static int to_ll(const char *s, long long *v)
{
    char *e;
    errno = 0;
    long long x = strtoll(s, &e, 10);
    if (errno || e == s || *e) return -1;
    *v = x;
    return 0;
}

static void cpy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src); }

static int hex32(const char *s)
{
    if (strlen(s) != 32) return 0;
    for (; *s; s++)
        if (!isxdigit((unsigned char)*s) || isupper((unsigned char)*s)) return 0;
    return 1;
}

static void read_end(bc_snap *t, char *rest, int *have_end)
{
    char *ck = tok(&rest), *c = tok(&rest), *k = tok(&rest), *l = tok(&rest), *ev = tok(&rest);
    long long certain, kind, last, event;
    if (!ck || !c || !k || !l || !ev || to_ll(c, &certain) || to_ll(k, &kind) || to_ll(l, &last) || to_ll(ev, &event)) return;
    int cls = be_class_of_key(ck);
    if (cls < 0) return;
    memset(&t->end, 0, sizeof t->end);
    t->end.cls = cls;
    t->end.certain = certain != 0;
    t->end.kind = (int)kind;
    t->end.last_us = last;
    t->end.event_us = event;
    if (rest && *rest && strcmp(rest, "-")) cpy(t->end.client, sizeof t->end.client, rest);
    *have_end = 1;
}

int bc_snap_read(const char *path, bc_snap *s)
{
    if (!path || !s) return -1;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    bc_snap *t = calloc(1, sizeof *t);
    if (!t) { fclose(f); return -1; }
    char *buf = NULL;
    size_t cap = 0;
    int header = 0, have_parts = 0, have_end = 0, lines = 0, bad = 0;
    ssize_t r;
    while (!bad && (r = getline(&buf, &cap, f)) > 0) {
        if (memchr(buf, 0, (size_t)r)) continue;   /* a line with a NUL in it is dropped; the next one is read */
        size_t l = (size_t)r;
        while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) l--;
        if (l > 1023) l = 1023;   /* over-long: the rest is cut */
        buf[l] = 0;
        char *line = buf;
        if (++lines > 4000) break;
        if (!l || line[0] == '#') continue;
        char *p = line, *w = tok(&p);
        if (!w) continue;
        if (!header) {   /* the first real line must be the format marker */
            long long fmt;
            if (strcmp(w, "srs-boot-check") || !(w = tok(&p)) || to_ll(w, &fmt) || fmt != BC_FORMAT) bad = 1;
            else { header = 1; t->format = BC_FORMAT; }
            continue;
        }
        long long v;
        if (!strcmp(w, "seq")) { if ((w = tok(&p)) && !to_ll(w, &v) && v >= INT_MIN && v <= INT_MAX) t->seq = (int)v; }
        else if (!strcmp(w, "boot_id")) {
            if ((w = tok(&p)) && hex32(w)) cpy(t->boot_id, sizeof t->boot_id, w); else bad = 1;
        }
        else if (!strcmp(w, "t_root")) { if ((w = tok(&p)) && !to_ll(w, &v)) t->t_root = v; }
        else if (!strcmp(w, "t_user")) { if ((w = tok(&p)) && !to_ll(w, &v)) t->t_user = v; }
        else if (!strcmp(w, "parts")) {
            if ((w = tok(&p)) && !to_ll(w, &v) && v >= 0) { t->parts = (int)(v & 7); have_parts = 1; } else bad = 1;
        }
        else if (!strcmp(w, "item")) {
            char *who = tok(&p), *ok = tok(&p), *key = tok(&p);
            if (!who || !ok || !key || !key_ok(key)) continue;
            int part = !strcmp(who, "user") ? BC_PART_USER : BC_PART_ROOT;
            bc_snap_set(t, key, part, !strcmp(ok, "1"), p ? p : "");   /* full: the rest is dropped */
        }
        else if (!strcmp(w, "end")) read_end(t, p, &have_end);
        else if (have_end && !strcmp(w, "end.why")) cpy(t->end.why, sizeof t->end.why, p);
        else if (have_end && !strcmp(w, "end.waiting")) cpy(t->end.waiting, sizeof t->end.waiting, p);
        else if (have_end && !strcmp(w, "end.detail")) cpy(t->end.detail, sizeof t->end.detail, p);
        else if (have_end && !strcmp(w, "end.fch")) {
            char *h = tok(&p), *e;
            if (h) {
                unsigned long x = strtoul(h, &e, 16);
                if (e != h && !*e) { t->end.fch_have = 1; t->end.fch = (unsigned)x; cpy(t->end.fch_text, sizeof t->end.fch_text, p ? p : ""); }
            }
        }
        else if (have_end && !strcmp(w, "end.counts")) {
            int a[6] = { 0 }, i = 0;
            char *x;
            while (i < 6 && (x = tok(&p)) && !to_ll(x, &v) && v >= 0 && v <= INT_MAX) a[i++] = (int)v;
            if (i >= 5) {
                t->end.mce_corr = a[0]; t->end.mce_other = a[1]; t->end.pstore = a[2]; t->end.gpu_resets = a[3]; t->end.from_root = a[4];
                t->end.quiet_boots = a[5];
            }
        }
        else if (have_end && !strcmp(w, "end.tail")) {
            if (t->end.ntail < BE_TAIL) cpy(t->end.tail[t->end.ntail++], sizeof t->end.tail[0], p);
        }
        /* any other line: ignored */
    }
    free(buf);
    fclose(f);
    if (bad || !header || !have_parts) { free(t); return -1; }
    if (!have_end) t->parts &= ~BC_PART_END;
    else t->parts |= BC_PART_END;
    memcpy(s, t, sizeof *s);
    free(t);
    return 0;
}

/* ---- comparison ---------------------------------------------------------------------------------------------------- */
static int num_of(const char *s, double *v)
{
    char *e;
    errno = 0;
    double x = strtod(s, &e);
    if (e == s || errno || !isfinite(x)) return 0;
    *v = x;
    return 1;
}

int bc_same(const bc_item *a, const bc_item *b)
{
    if (!a || !b || !a->ok || !b->ok) return 0;
    double tol = bc_tol_of(a->key);
    if (tol > 0) {
        double x, y;
        if (num_of(a->val, &x) && num_of(b->val, &y)) return fabs(x - y) <= tol + 1e-9;
    }
    return !strcmp(a->val, b->val);
}

static void add_diff(bc_diffs *o, const bc_item *it, int state, const char *was, const char *now)
{
    if (o->n >= BC_MAX_ITEMS) return;
    bc_diff *d = &o->d[o->n++];
    memset(d, 0, sizeof *d);
    cpy(d->key, sizeof d->key, it->key);
    d->kind = it->kind;
    d->state = state;
    cpy(d->was, sizeof d->was, was);
    cpy(d->now, sizeof d->now, now);
}

/* s holds an unread group over key: an ok=0 item whose key is a dot-prefix parent of key ("cpu.co" for "cpu.co.3", "gpu0"
   for "gpu0.od.voltage_mv"; a full dot boundary, so "cpu.co" is no parent of "cpu.core.x") */
static int unread_group(const bc_snap *s, const char *key)
{
    for (int i = 0; i < s->n; i++) {
        const bc_item *p = &s->it[i];
        size_t l = strlen(p->key);
        if (!p->ok && !strncmp(key, p->key, l) && key[l] == '.') return 1;
    }
    return 0;
}

int bc_compare(const bc_snap *base, const bc_snap *now, bc_diffs *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!base || !now) return 0;
    for (int i = 0; i < base->n; i++) {
        const bc_item *a = &base->it[i], *b = bc_snap_get(now, a->key);
        if (!b) {
            if (a->ok && (now->parts & a->part) && !unread_group(now, a->key)) add_diff(out, a, BC_D_REMOVED, a->val, "");
            else out->unreadable++;
        } else if (!a->ok || !b->ok) out->unreadable++;
        else if (!bc_same(a, b)) add_diff(out, a, BC_D_CHANGED, a->val, b->val);
    }
    for (int i = 0; i < now->n; i++) {
        const bc_item *b = &now->it[i];
        if (bc_snap_get(base, b->key)) continue;
        if (b->ok && (base->parts & b->part) && !unread_group(base, b->key)) add_diff(out, b, BC_D_ADDED, "", b->val);
        else out->unreadable++;
    }
    return out->n;
}
