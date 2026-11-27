/* burner_live.c - SRS Burner's read-only comfort features (see burner_live.h): nothing here writes to a graphics card.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "burner_live.h"
#include "burner_card.h"
#include "gpu_top.h"
#include "tjson.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* a small file, as text (at most n - 1 bytes); 0 = none */
static int small(const char *p, char *b, size_t n)
{
    int fd = open(p, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    ssize_t r;
    if (fd < 0) return 0;
    r = read(fd, b, n - 1);
    close(fd);
    if (r <= 0) return 0;
    b[r] = 0;
    b[strcspn(b, "\n")] = 0;
    return 1;
}

static long num_of(const char *p, int *ok)
{
    char b[64], *e;
    long v;
    *ok = 0;
    if (!small(p, b, sizeof b)) return 0;
    v = strtol(b, &e, 10);
    if (e == b || *e) return 0;
    *ok = 1;
    return v;
}

void bl_limited(const unsigned char *buf, size_t len, char *words, size_t wn, char *names, size_t nn)
{
    gt_metrics m;
    int i, pw = 0, cu = 0, te = 0, ot = 0;
    size_t o = 0, q = 0;
    if (wn) words[0] = 0;
    if (nn) names[0] = 0;
    /* 3.0 phase 10 triple check: the header's own size must be the bytes read (amdgpu gives exactly structure_size bytes;
       one real RX 9070 XT: 120 and 120) - a blob whose size field disagrees is not decoded */
    if (!buf || len < 4 || (size_t)(buf[0] | buf[1] << 8) != len || gt_metrics_decode(buf, len, &m) || !m.present ||
        m.v[GT_M_INDEP_THROTTLE_STATUS] == GT_NA) {
        snprintf(words, wn, "not reported");
        return;
    }
    for (i = 0; i < m.nthr; i++) {
        const char *t = m.thr[i];
        if (!strncmp(t, "PPT", 3) || !strcmp(t, "SPL") || !strcmp(t, "FPPT") || !strncmp(t, "SPPT", 4)) pw = 1;
        else if (!strncmp(t, "TDC_", 4) || !strncmp(t, "EDC_", 4) || !strcmp(t, "APCC")) cu = 1;
        else if (!strncmp(t, "TEMP_", 5) || !strncmp(t, "VRHOT", 5) || !strncmp(t, "PROCHOT", 7)) te = 1;
        else ot = 1;
        if (q < nn) q += (size_t)snprintf(names + q, nn - q, "%s%s", q ? ", " : "", t);
    }
#define W(x) do { if (o < wn) o += (size_t)snprintf(words + o, wn - o, "%s%s", o ? ", " : "", x); } while (0)
    if (pw) W("power");
    if (cu) W("current");
    if (te) W("temperature");
    if (ot) W("other (the firmware's own reasons)");
#undef W
    if (!o) snprintf(words, wn, "nothing holds it back");
}

/* a reading inside lo .. hi, else -1 (not reported): a value a sensor file cannot mean is never shown as read (3.0 phase 10
   triple check: a temp3_input of 99999999999999999999 showed as 9223372036854776 C) */
static double bound(double v, double lo, double hi) { return isfinite(v) && v >= lo && v <= hi ? v : -1; }

int bl_read(const char *root, const char *pci, bl_sample *s)
{
    bc_card c;
    char p[700], lb[32];
    int ok, k;
    double t = s->t_s;
    memset(s, 0, sizeof *s);
    s->t_s = t;
    s->clock_mhz = s->vddgfx_mv = s->junction_c = s->edge_c = s->mem_c = s->power_w = s->fan_rpm = -1;
    s->fan_pct = -1;
    snprintf(s->limited, sizeof s->limited, "not reported");
    /* 3.0 phase 10 triple check: this card alone - its ids and sleep state, then only its sensors (no OverDrive table, no
       file of another card beyond its ids): every read of an awake card's sensors keeps it from sleeping for a while */
    if (bc_find_card(root, pci, &c)) return -1;
    if (c.asleep) { s->asleep = 1; snprintf(s->limited, sizeof s->limited, "asleep (not read)"); return 0; }
    bc_live(root, &c, 0);   /* never wakes a card */
    if (c.asleep) { s->asleep = 1; snprintf(s->limited, sizeof s->limited, "asleep (not read)"); return 0; }
    s->clock_mhz = bound(c.clock_mhz, 1, 10000);
    s->vddgfx_mv = bound(c.vddgfx_mv, 1, 3000);
    s->junction_c = bound(c.junction_c, 0, 200);
    s->edge_c = bound(c.edge_c, 0, 200);
    s->power_w = bound(c.power_w, 0, 2000);
    s->fan_rpm = bound(c.fan_rpm, 0, 30000);
    if (c.hwmon[0]) {
        long pwm, mx;
        int ok2;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/pwm1", root, c.card, c.hwmon);
        pwm = num_of(p, &ok);
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/pwm1_max", root, c.card, c.hwmon);
        mx = num_of(p, &ok2);
        if (!ok2 || mx <= 0 || mx > 100000) mx = 255;
        if (ok && pwm >= 0 && pwm <= mx) s->fan_pct = (int)(pwm * 100 / mx);
        for (k = 1; k <= 4; k++) {
            snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_label", root, c.card, c.hwmon, k);
            if (!small(p, lb, sizeof lb) || strcmp(lb, "mem")) continue;
            snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_input", root, c.card, c.hwmon, k);
            {
                long v = num_of(p, &ok);
                if (ok) s->mem_c = bound(v / 1000.0, 0, 200);
            }
        }
    }
    {   /* the firmware's limiter: gpu_metrics (binary) */
        unsigned char buf[4096];
        int fd;
        ssize_t r;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/gpu_metrics", root, c.card);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK)) >= 0) {
            r = read(fd, buf, sizeof buf);
            close(fd);
            if (r > 0) bl_limited(buf, (size_t)r, s->limited, sizeof s->limited, s->reasons, sizeof s->reasons);
        }
    }
    return 0;
}

int bl_sleep_gap_ms(const char *root, const char *pci)
{
    bc_card c;
    int ms = 5000;
    if (bc_find_card(root, pci, &c) || !bc_can_sleep(root, &c, &ms)) return 0;
    return ms + 1000;
}

void bl_csv_text(const char *s, char *out, size_t n)
{
    size_t o = 0, tail;
    int quote, lead;
    if (!n) return;
    out[0] = 0;
    if (!s) return;
    quote = strpbrk(s, ",\"\r\n") != NULL;
    lead = s[0] && strchr("=+-@\t\r", s[0]);   /* (3.0 phase 10 triple check: a leading tab or CR too) */
    tail = quote ? 2 : 1;                       /* the closing quote and the NUL always fit (3.0 phase 10 triple check) */
    if (quote) { if (n < 3) return; out[o++] = '"'; }
    if (lead && o + 1 + tail <= n) out[o++] = '\'';
    for (; *s; s++) {
        size_t need = *s == '"' ? 2 : 1;
        if (o + need + tail > n) break;
        if (*s == '"') out[o++] = '"';
        out[o++] = *s == '\r' || *s == '\n' || *s == '\t' ? ' ' : *s;
    }
    if (quote) out[o++] = '"';
    out[o] = 0;
}

FILE *bl_open_read(const char *path, char *why, size_t wn)
{
    struct stat st;
    FILE *f;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW);
    if (wn) why[0] = 0;
    if (fd < 0) { snprintf(why, wn, "%s cannot be read: %s", path, strerror(errno)); return NULL; }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        snprintf(why, wn, "%s is not a plain file (a pipe, a device or a folder is not read)", path);
        return NULL;
    }
    if (!(f = fdopen(fd, "r"))) { snprintf(why, wn, "%s cannot be read: %s", path, strerror(errno)); close(fd); return NULL; }
    return f;
}

FILE *bl_create(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    FILE *f;
    if (fd < 0) return NULL;
    if (!(f = fdopen(fd, "w"))) { close(fd); return NULL; }
    return f;
}

void bl_csv_header(FILE *f)
{
    fputs("seconds,clock_mhz,voltage_mv,hotspot_c,edge_c,memory_c,power_w,fan_rpm,fan_percent,limited_by,firmware_reasons\n", f);
}

static void cnum(FILE *f, double v, int dec)
{
    if (v < 0 || !isfinite(v)) fputc(',', f);
    else fprintf(f, ",%.*f", dec, v);
}

void bl_csv_row(FILE *f, const bl_sample *s)
{
    char a[200], b[300];
    fprintf(f, "%.1f", s->t_s);
    cnum(f, s->clock_mhz, 0);
    cnum(f, s->vddgfx_mv, 0);
    cnum(f, s->junction_c, 1);
    cnum(f, s->edge_c, 1);
    cnum(f, s->mem_c, 1);
    cnum(f, s->power_w, 1);
    cnum(f, s->fan_rpm, 0);
    if (s->fan_pct >= 0) fprintf(f, ",%d", s->fan_pct); else fputc(',', f);
    bl_csv_text(s->limited, a, sizeof a);
    bl_csv_text(s->reasons, b, sizeof b);
    fprintf(f, ",%s,%s\n", a, b);
}

/* a JSON number at v (NULL = none): 1 = read */
static int dnum(const char *v, double *d)
{
    const char *e;
    if (!v) return 0;
    v = tj_ws(v);
    e = tj_decimal(v, d);
    return e != v && isfinite(*d);
}

int bl_csv_run(const char *json, FILE *out, char *why, size_t wn)
{
    const char *steps, *e, *p;
    char kind[24] = "", run[80] = "", unit[8] = "", t[200], c[300];
    int v, pass, rows = 0;
    if (wn) why[0] = 0;
    /* 3.0 phase 10 triple check: the whole record must be one JSON value first (a broken one is refused before a line is
       written, never a short CSV); the steps are walked once, at most BL_MAX_ROWS of them */
    if (!json || !(e = tj_skip(json, 0)) || *tj_ws(e)) { snprintf(why, wn, "this is not a search's run record (it is not whole JSON)"); return -1; }
    if (!(steps = tj_key(json, "steps")) || *tj_ws(steps) != '[' || !tj_text(tj_key(json, "kind"), kind, sizeof kind)) {
        snprintf(why, wn, "this is not a search's run record (no kind and no steps)");
        return -1;
    }
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            tj_text(tj_key(json, "run"), run, sizeof run);
            snprintf(unit, sizeof unit, "%s", !strcmp(kind, "undervolt") ? "mV" : !strcmp(kind, "efficiency") ? "W" : "MHz");
            fprintf(out, "run,search,value_%s,final_check,verdict,failure,seconds,gflops,errors,hottest_c,power_w,clock_mhz,watts,bandwidth_gbs,detail\n",
                    !strcmp(unit, "mV") ? "mv" : !strcmp(unit, "W") ? "w" : "mhz");
        }
        p = tj_ws(tj_ws(steps) + 1);
        while (*p != ']') {
            const char *st = p, *en = tj_skip(p, 0);
            double d;
            if (!en) { snprintf(why, wn, "this run record's steps are broken"); return -1; }
            p = tj_ws(en);
            if (*p == ',') p = tj_ws(p + 1);
            else if (*p != ']') { snprintf(why, wn, "this run record's steps are broken"); return -1; }
            if (pass == 0) {
                if (++rows > BL_MAX_ROWS) { snprintf(why, wn, "this run record has more than %d steps", BL_MAX_ROWS); return -1; }
                continue;
            }
            bl_csv_text(run, c, sizeof c);
            fprintf(out, "%s", c);
            bl_csv_text(kind, c, sizeof c);   /* (3.0 phase 10 triple check: the kind is a text field too) */
            fprintf(out, ",%s", c);
            if (tj_num(tj_key(st, "value"), &v) && v != TJ_NONE) fprintf(out, ",%d", v); else fputc(',', out);
            fprintf(out, ",%s", tj_true(tj_key(st, "final")) ? "yes" : "no");
            t[0] = 0; tj_text(tj_key(st, "verdict"), t, sizeof t); bl_csv_text(t, c, sizeof c); fprintf(out, ",%s", c);
            t[0] = 0; tj_text(tj_key(st, "failure"), t, sizeof t); bl_csv_text(t, c, sizeof c); fprintf(out, ",%s", c);
            if (dnum(tj_key(st, "seconds"), &d)) fprintf(out, ",%.0f", d); else fputc(',', out);
            if (dnum(tj_key(st, "gflops"), &d)) fprintf(out, ",%.1f", d); else fputc(',', out);
            if (tj_num(tj_key(st, "errors"), &v) && v != TJ_NONE) fprintf(out, ",%d", v); else fputc(',', out);
            if (tj_num(tj_key(st, "hot_c"), &v) && v != TJ_NONE) fprintf(out, ",%d", v); else fputc(',', out);
            if (tj_num(tj_key(st, "power_w"), &v) && v != TJ_NONE) fprintf(out, ",%d", v); else fputc(',', out);
            if (tj_num(tj_key(st, "clock_mhz"), &v) && v != TJ_NONE) fprintf(out, ",%d", v); else fputc(',', out);
            if (dnum(tj_key(st, "watts"), &d)) fprintf(out, ",%.1f", d); else fputc(',', out);
            if (dnum(tj_key(st, "bandwidth_gbs"), &d)) fprintf(out, ",%.1f", d); else fputc(',', out);
            t[0] = 0; tj_text(tj_key(st, "detail"), t, sizeof t); bl_csv_text(t, c, sizeof c); fprintf(out, ",%s\n", c);
        }
    }
    return 0;
}

int bl_name_ok(const char *name)
{
    size_t l = name ? strlen(name) : 0;
    return l && l <= BL_SET_NAME && name[0] != ' ' && name[l - 1] != ' ' && name[0] != '.' && name[0] != '-' &&
           strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_.+()") == l;
}

int bl_set_save(const char *dir, const char *name, const bl_sample *s, int n, char *path, size_t pn, char *why, size_t wn)
{
    FILE *f;
    int i;
    if (wn) why[0] = 0;
    if (!bl_name_ok(name)) { snprintf(why, wn, "a name of 1 to %d letters, digits, spaces and - _ . + ( ), not starting with a space, a dot or -", BL_SET_NAME); return -1; }
    if (n <= 0) { snprintf(why, wn, "there are no samples to keep yet"); return -1; }
    if (mkdir(dir, 0700) && errno != EEXIST) { snprintf(why, wn, "%s cannot be made: %s", dir, strerror(errno)); return -1; }
    snprintf(path, pn, "%s/%s.csv", dir, name);
    if (!(f = bl_create(path))) {
        snprintf(why, wn, errno == EEXIST ? "a sample set named \"%s\" exists already (pick another name)" : "%s cannot be written: %s", errno == EEXIST ? name : path,
                 strerror(errno));
        return -1;
    }
    bl_csv_header(f);
    for (i = 0; i < n; i++) bl_csv_row(f, &s[i]);
    if (fclose(f)) { snprintf(why, wn, "%s could not be written whole", path); unlink(path); return -1; }
    return 0;
}

int bl_set_read(FILE *f, const char *path, bl_set *set, char *why, size_t wn)
{
    char line[700];
    int first = 1;
    set->n = 0;
    if (wn) why[0] = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *e;
        double mhz, mv;
        if (first) {
            first = 0;
            if (strncmp(line, "seconds,clock_mhz,voltage_mv,", 29)) { snprintf(why, wn, "%s is not a sample set SRS saved", path); return -1; }
            continue;
        }
        (void)strtod(p, &e);
        if (e == p || *e != ',') continue;
        p = e + 1;
        mhz = strtod(p, &e);
        if (e == p || *e != ',') continue;
        p = e + 1;
        mv = strtod(p, &e);
        if (e == p || *e != ',') continue;
        if (!isfinite(mhz) || !isfinite(mv) || mhz <= 0 || mhz > 10000 || mv <= 0 || mv > 3000) continue;
        if (set->n < BL_MAXS) { set->mhz[set->n] = (float)mhz; set->mv[set->n] = (float)mv; set->n++; }
    }
    if (first) { snprintf(why, wn, "%s is empty", path); return -1; }
    return 0;
}

int bl_set_load(const char *path, bl_set *set, char *why, size_t wn)
{
    FILE *f = bl_open_read(path, why, wn);   /* (3.0 phase 10 triple check: a plain file only - a pipe would hold the window) */
    int r;
    set->n = 0;
    if (!f) return -1;
    r = bl_set_read(f, path, set, why, wn);
    fclose(f);
    return r;
}

static int cmpname(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

int bl_set_list(const char *dir, char names[][BL_SET_NAME + 1], int max)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while (n < max && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        char nm[BL_SET_NAME + 5];
        if (l < 5 || l > BL_SET_NAME + 4 || strcmp(e->d_name + l - 4, ".csv")) continue;
        memcpy(nm, e->d_name, l - 4);
        nm[l - 4] = 0;
        if (!bl_name_ok(nm)) continue;
        snprintf(names[n++], BL_SET_NAME + 1, "%s", nm);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], cmpname);
    return n;
}

/* is a the AppImage this program runs from? $APPIMAGE is set by the AppImage runtime, and so is $APPDIR, the folder it is
   mounted at: this program's own file (/proc/self/exe) must be inside $APPDIR (3.0 phase 10 triple check: started from
   inside ANOTHER AppImage's environment, the variables name that one) */
static int our_appimage(const char *a)
{
    const char *d = getenv("APPDIR");
    char me[PATH_MAX], dir[PATH_MAX];
    struct stat sb;
    size_t l;
    ssize_t r;
    if (!a || a[0] != '/' || stat(a, &sb) || !S_ISREG(sb.st_mode) || !d || d[0] != '/') return 0;
    if (!realpath(d, dir)) return 0;
    if ((r = readlink("/proc/self/exe", me, sizeof me - 1)) <= 0) return 0;
    me[r] = 0;
    l = strlen(dir);
    return l > 1 && !strncmp(me, dir, l) && me[l] == '/';
}

const char *bl_launch_exe(char *b, size_t n)
{
    const char *a = getenv("APPIMAGE");
    if (a && strlen(a) < n && our_appimage(a)) snprintf(b, n, "%s", a);
    else snprintf(b, n, "sysreport-search");
    return b;
}

int bl_launch_text(const char *exe, const char *name, char *steam, size_t sn, char *wrap, size_t wn, char *why, size_t yn)
{
    char q[600];
    const unsigned char *u;
    if (yn) why[0] = 0;
    if (!name || !bl_name_ok(name)) {
        snprintf(why, yn, "the profile's name cannot be put into a launch line safely (letters, digits, spaces and - _ . + ( ) only)");
        return -1;
    }
    /* 3.0 phase 10 triple check: the program's path is single-quoted unless it is a plain word (so "sysreport-search" stays
       as it was); only a single quote, a control character or % (Steam reads %...% itself) cannot be put in it */
    if (!exe || !exe[0] || strlen(exe) > 400 || strchr(exe, '\'') || strchr(exe, '%')) { snprintf(why, yn, "the program's path cannot be put into a launch line safely"); return -1; }
    for (u = (const unsigned char *)exe; *u; u++) if (*u < 0x20 || *u == 0x7f) { snprintf(why, yn, "the program's path cannot be put into a launch line safely"); return -1; }
    if (strspn(exe, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._+-") == strlen(exe)) snprintf(q, sizeof q, "%s", exe);
    else snprintf(q, sizeof q, "'%s'", exe);
    snprintf(steam, sn, "%s burner profile apply '%s' --until-exit --yes -- %%command%%", q, name);
    snprintf(wrap, wn, "%s burner profile apply '%s' --until-exit --yes --", q, name);
    return 0;
}
