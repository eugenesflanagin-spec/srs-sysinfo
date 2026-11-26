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
    if (!buf || gt_metrics_decode(buf, len, &m) || !m.present || m.v[GT_M_INDEP_THROTTLE_STATUS] == GT_NA) {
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

int bl_read(const char *root, const char *pci, bl_sample *s)
{
    bc_card cards[BC_MAXGPU];
    char p[700], lb[32];
    int n, i, ok, k;
    double t = s->t_s;
    memset(s, 0, sizeof *s);
    s->t_s = t;
    s->clock_mhz = s->vddgfx_mv = s->junction_c = s->edge_c = s->mem_c = s->power_w = s->fan_rpm = -1;
    s->fan_pct = -1;
    snprintf(s->limited, sizeof s->limited, "not reported");
    n = bc_cards(root, cards, BC_MAXGPU, 0);   /* never wakes a card */
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, pci)) break;
    if (i == n) return -1;
    if (cards[i].asleep) { s->asleep = 1; snprintf(s->limited, sizeof s->limited, "asleep (not read)"); return 0; }
    s->clock_mhz = cards[i].clock_mhz;
    s->vddgfx_mv = cards[i].vddgfx_mv;
    s->junction_c = cards[i].junction_c;
    s->edge_c = cards[i].edge_c;
    s->power_w = cards[i].power_w;
    s->fan_rpm = cards[i].fan_rpm;
    if (cards[i].hwmon[0]) {
        long pwm, mx;
        int ok2;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/pwm1", root, cards[i].card, cards[i].hwmon);
        pwm = num_of(p, &ok);
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/pwm1_max", root, cards[i].card, cards[i].hwmon);
        mx = num_of(p, &ok2);
        if (!ok2 || mx <= 0) mx = 255;
        if (ok && pwm >= 0 && pwm <= mx) s->fan_pct = (int)(pwm * 100 / mx);
        for (k = 1; k <= 4; k++) {
            snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_label", root, cards[i].card, cards[i].hwmon, k);
            if (!small(p, lb, sizeof lb) || strcmp(lb, "mem")) continue;
            snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_input", root, cards[i].card, cards[i].hwmon, k);
            {
                long v = num_of(p, &ok);
                if (ok) s->mem_c = v / 1000.0;
            }
        }
    }
    {   /* the firmware's limiter: gpu_metrics (binary) */
        unsigned char buf[4096];
        int fd;
        ssize_t r;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/gpu_metrics", root, cards[i].card);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK)) >= 0) {
            r = read(fd, buf, sizeof buf);
            close(fd);
            if (r > 0) bl_limited(buf, (size_t)r, s->limited, sizeof s->limited, s->reasons, sizeof s->reasons);
        }
    }
    return 0;
}

void bl_csv_text(const char *s, char *out, size_t n)
{
    size_t o = 0;
    int quote = strpbrk(s, ",\"\r\n") != NULL, lead = strchr("=+-@", s[0]) && s[0];
    if (!n) return;
    if (quote && o + 1 < n) out[o++] = '"';
    if (lead && o + 1 < n) out[o++] = '\'';
    for (; *s && o + 2 < n; s++) {
        if (*s == '"') out[o++] = '"';
        out[o++] = *s == '\r' || *s == '\n' ? ' ' : *s;
    }
    if (quote && o + 1 < n) out[o++] = '"';
    out[o] = 0;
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
    const char *steps, *st, *plan;
    char kind[24] = "", run[80] = "", unit[8] = "", t[200], c[300];
    int i, v;
    if (wn) why[0] = 0;
    if (!json || !(steps = tj_key(json, "steps")) || *tj_ws(steps) != '[' || !tj_text(tj_key(json, "kind"), kind, sizeof kind)) {
        snprintf(why, wn, "this is not a search's run record (no kind and no steps)");
        return -1;
    }
    tj_text(tj_key(json, "run"), run, sizeof run);
    plan = tj_key(json, "plan");
    (void)plan;
    snprintf(unit, sizeof unit, "%s", !strcmp(kind, "undervolt") ? "mV" : !strcmp(kind, "efficiency") ? "W" : "MHz");
    fprintf(out, "run,search,value_%s,final_check,verdict,failure,seconds,gflops,errors,hottest_c,power_w,clock_mhz,watts,bandwidth_gbs,detail\n",
            !strcmp(unit, "mV") ? "mv" : !strcmp(unit, "W") ? "w" : "mhz");
    for (i = 0; (st = tj_at(steps, i)); i++) {
        double d;
        bl_csv_text(run, c, sizeof c);
        fprintf(out, "%s,%s", c, kind);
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

int bl_set_load(const char *path, bl_set *set, char *why, size_t wn)
{
    FILE *f = fopen(path, "re");
    char line[700];
    int first = 1;
    set->n = 0;
    if (wn) why[0] = 0;
    if (!f) { snprintf(why, wn, "%s cannot be read: %s", path, strerror(errno)); return -1; }
    while (fgets(line, sizeof line, f)) {
        char *p = line, *e;
        double sec, mhz, mv;
        if (first) {
            first = 0;
            if (strncmp(line, "seconds,clock_mhz,voltage_mv,", 29)) { fclose(f); snprintf(why, wn, "%s is not a sample set SRS saved", path); return -1; }
            continue;
        }
        sec = strtod(p, &e);
        if (e == p || *e != ',') continue;
        p = e + 1;
        mhz = strtod(p, &e);
        if (e == p || *e != ',') continue;
        p = e + 1;
        mv = strtod(p, &e);
        if (e == p || *e != ',') continue;
        (void)sec;
        if (!isfinite(mhz) || !isfinite(mv) || mhz <= 0 || mhz > 10000 || mv <= 0 || mv > 3000) continue;
        if (set->n < BL_MAXS) { set->mhz[set->n] = (float)mhz; set->mv[set->n] = (float)mv; set->n++; }
    }
    fclose(f);
    return 0;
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

const char *bl_launch_exe(char *b, size_t n)
{
    const char *a = getenv("APPIMAGE");
    struct stat sb;
    if (a && a[0] == '/' && strlen(a) < n && !strpbrk(a, "'\"\\$`\n") && !stat(a, &sb) && S_ISREG(sb.st_mode)) snprintf(b, n, "%s", a);
    else snprintf(b, n, "sysreport-search");
    return b;
}

int bl_launch_text(const char *exe, const char *name, char *steam, size_t sn, char *wrap, size_t wn, char *why, size_t yn)
{
    if (yn) why[0] = 0;
    if (!name || !bl_name_ok(name)) {
        snprintf(why, yn, "the profile's name cannot be put into a launch line safely (letters, digits, spaces and - _ . + ( ) only)");
        return -1;
    }
    if (!exe || !exe[0] || strpbrk(exe, "'\"\\$`\n ")) { snprintf(why, yn, "the program's path cannot be put into a launch line safely"); return -1; }
    snprintf(steam, sn, "%s burner profile apply '%s' --until-exit --yes -- %%command%%", exe, name);
    snprintf(wrap, wn, "%s burner profile apply '%s' --until-exit --yes --", exe, name);
    return 0;
}
