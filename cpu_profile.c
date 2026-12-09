/* cpu_profile.c - CPU profiles (.srscpu files): parse, check, format, file and plan. Pure code: see cpu_profile.h.
 * Nothing here sends a request, reads /sys or writes a CPU setting.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_profile.h"

#include "burner_profile.h"
#include "cpu_smu.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define W(...) do { if (why && n) snprintf(why, n, __VA_ARGS__); } while (0)

#define LIM_CODENAME 20      /* the only CPU with limit rows (Raphael): cs_lim_arg's table is the range check, as in the service */
#define MHZ_MIN 100          /* burnerd_req.c: max_mhz is 100 .. 10000 */
#define MHZ_MAX 10000

static const char *const SEC_NAME[] = { "CPU profile", "Curve Optimizer", "Limits", "Boost" };
enum { S_PROF, S_CO, S_LIM, S_BOOST, S_N };
static const char *const LIM_KEY[CS_LIM_N] = { "ppt_w", "tdc_a", "edc_a", "tctl_c" };
static const char *const EPP_WORD[] = { "performance", "balance_performance", "balance_power", "power" };

static int epp_ok(const char *w)
{
    size_t i;
    for (i = 0; i < sizeof EPP_WORD / sizeof *EPP_WORD; i++) if (!strcmp(w, EPP_WORD[i])) return 1;
    return 0;
}

static int lim_value_ok(int which, int v)
{
    unsigned a;
    return which >= 0 && which < CS_LIM_N && !cs_lim_arg(LIM_CODENAME, which, v, &a);
}

/* printable ASCII only */
static int text_ok(const char *s, size_t max)
{
    size_t i;
    for (i = 0; s[i]; i++) if (i >= max || (unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7e) return 0;
    return 1;
}

/* the one check for a profile: the parser's end, the formatter, the planner and save all run it */
static int valid(const cpw_profile *p, char *why, size_t n)
{
    int i;
    char w[200];
    const char *s;
    if (!bpf_name_ok(p->name, w, sizeof w)) { W("%s", w); return 0; }
    if (!text_ok(p->cpu, sizeof p->cpu - 1)) { W("the CPU name holds a character that is not allowed"); return 0; }
    if (!text_ok(p->saved, sizeof p->saved - 1)) { W("the saved time holds a character that is not allowed"); return 0; }
    if (p->codename < -1 || p->codename > 9999) { W("the codename %d is not a codename", p->codename); return 0; }
    if (p->ncores < 0 || p->ncores > CT_MAX_CORES) { W("the core count %d is not believable", p->ncores); return 0; }
    if (p->v.n < 0 || p->v.n > CT_MAX_CORES) { W("the value count is not believable"); return 0; }
    for (i = 0; i < CT_MAX_CORES; i++) {
        int c = p->v.co[i], m = p->v.max_mhz[i];
        if (c != CS_CO_NONE) {
            if (c > 0) { W("core%d: a Curve Optimizer value above 0 is never accepted (SRS never sets a CO above 0)", i); return 0; }
            if (c < CS_CO_MIN) { W("core%d: %d is below the Curve Optimizer range (%d .. 0)", i, c, CS_CO_MIN); return 0; }
            if (p->ncores > 0 && i >= p->ncores) { W("core%d is not a core of a %d-core CPU", i, p->ncores); return 0; }
        }
        if (m != -1) {
            if (m < MHZ_MIN || m > MHZ_MAX) { W("max_mhz_core%d: %d MHz is outside %d .. %d", i, m, MHZ_MIN, MHZ_MAX); return 0; }
            if (p->ncores > 0 && i >= p->ncores) { W("core%d is not a core of a %d-core CPU", i, p->ncores); return 0; }
        }
    }
    for (i = 0; i < CS_LIM_N; i++)
        if (p->v.lim[i] != -1 && !lim_value_ok(i, p->v.lim[i])) { W("%s: %d is outside this limit's range", LIM_KEY[i], p->v.lim[i]); return 0; }
    if (p->v.boost < -1 || p->v.boost > 1) { W("boost must be on or off"); return 0; }
    if (memchr(p->v.epp, 0, sizeof p->v.epp) == NULL || (p->v.epp[0] && !epp_ok(p->v.epp))) {
        W("epp must be one of performance, balance_performance, balance_power, power"); return 0;
    }
    if (memchr(p->notes, 0, sizeof p->notes) == NULL) { W("the notes are not text"); return 0; }
    for (s = p->notes; *s; ) {   /* every notes line is a comment, so the notes cannot add a value */
        const char *e = strchr(s, '\n');
        size_t l = e ? (size_t)(e - s) : strlen(s);
        size_t k;
        if (!l) { s = e ? e + 1 : s + l; continue; }
        if (s[0] != '#' || l > CPW_PROF_MAX_LINE) { W("a notes line must be a comment"); return 0; }
        for (k = 0; k < l; k++) if ((unsigned char)s[k] < 0x20 || (unsigned char)s[k] > 0x7e) { W("a notes line holds a character that is not allowed"); return 0; }
        s += l; if (*s == '\n') s++;
    }
    return 1;
}

static void empty(cpw_profile *p)
{
    memset(p, 0, sizeof *p);
    ctune_values_clear(&p->v);
    p->codename = -1;
}

/* a whole number: [-]digits, no leading zero, no "-0", at most 7 digits. 0 = fine */
static int whole(const char *s, long *out)
{
    size_t i = 0, d;
    int neg = 0;
    long v = 0;
    if (s[0] == '-') { neg = 1; i = 1; }
    d = strlen(s + i);
    if (d < 1 || d > 7) return -1;
    if (s[i] == '0' && (d > 1 || neg)) return -1;
    for (; s[i]; i++) { if (s[i] < '0' || s[i] > '9') return -1; v = v * 10 + (s[i] - '0'); }
    *out = neg ? -v : v;
    return 0;
}

/* "core" / "max_mhz_core" + canonical digits -> index, or -1 */
static int core_idx(const char *key, const char *prefix)
{
    size_t pl = strlen(prefix);
    long v;
    if (strncmp(key, prefix, pl) || key[pl] < '0' || key[pl] > '9') return -1;
    if (key[pl] == '0' && key[pl + 1]) return -1;
    if (strlen(key + pl) > 3 || whole(key + pl, &v) || v < 0 || v >= CT_MAX_CORES) return -1;
    return (int)v;
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
    return s;
}

int cpw_prof_parse(const char *text, cpw_profile *p, char *why, size_t n)
{
    unsigned char seen_co[CT_MAX_CORES], seen_mx[CT_MAX_CORES];
    int sec_seen[S_N] = { 0 }, key_seen[S_N][8] = { { 0 } };
    int sec = -1, line_no = 0;
    size_t len;
    const char *s;
    empty(p);
    if (why && n) why[0] = 0;
    if (!text) { W("there is no text"); return -1; }
    len = strlen(text);
    if (len > CPW_PROF_MAX_FILE) { W("the profile is larger than 64 KiB"); return -1; }
    memset(seen_co, 0, sizeof seen_co);
    memset(seen_mx, 0, sizeof seen_mx);
#define FAIL(...) do { char m_[240]; snprintf(m_, sizeof m_, __VA_ARGS__); W("line %d: %s", line_no, m_); empty(p); return -1; } while (0)
    for (s = text; *s; ) {
        const char *e = strchr(s, '\n');
        size_t l = e ? (size_t)(e - s) : strlen(s), k;
        char line[CPW_PROF_MAX_LINE + 2], *t, *eq, *key, *val;
        long iv;
        line_no++;
        if (l && s[l - 1] == '\r') l--;   /* CRLF: one CR before the newline */
        if (l > CPW_PROF_MAX_LINE) FAIL("the line is too long (at most %d characters)", CPW_PROF_MAX_LINE);
        memcpy(line, s, l);
        line[l] = 0;
        s = e ? e + 1 : s + strlen(s);
        for (k = 0; k < l; k++)
            if (((unsigned char)line[k] < 0x20 && line[k] != '\t') || (unsigned char)line[k] > 0x7e) FAIL("the line holds a character that is not allowed (control or non-ASCII byte, or a stray CR)");
        t = trim(line);
        if (!*t || *t == '#' || *t == ';') continue;
        if (*t == '[') {
            size_t tl = strlen(t);
            int i, found = -1;
            if (t[tl - 1] != ']') FAIL("a section line must end with ]");
            t[tl - 1] = 0;
            t = trim(t + 1);
            for (i = 0; i < S_N; i++) if (!strcmp(t, SEC_NAME[i])) found = i;
            if (found < 0) FAIL("the section [%s] is not known", t);
            if (sec < 0 && found != S_PROF) FAIL("the file must begin with [%s]", SEC_NAME[S_PROF]);
            if (sec_seen[found]) FAIL("the section [%s] is there twice", t);
            sec_seen[found] = 1;
            sec = found;
            continue;
        }
        if (sec < 0) FAIL("a setting before any section (the file must begin with [%s])", SEC_NAME[S_PROF]);
        if (!(eq = strchr(t, '='))) FAIL("this is not a setting (KEY = VALUE)");
        *eq = 0;
        key = trim(t);
        val = trim(eq + 1);
        if (!*key) FAIL("a setting has no key");
        if (!*val) FAIL("%s has no value", key);
        if (sec == S_PROF) {
            int ki = !strcmp(key, "name") ? 0 : !strcmp(key, "cpu") ? 1 : !strcmp(key, "codename") ? 2 : !strcmp(key, "cores") ? 3 : !strcmp(key, "saved") ? 4 : -1;
            if (ki < 0) FAIL("%s is not a setting of [%s]", key, SEC_NAME[sec]);
            if (key_seen[sec][ki]++) FAIL("%s is there twice", key);
            if (ki == 0) { char w[200]; if (!bpf_name_ok(val, w, sizeof w)) FAIL("%s", w); snprintf(p->name, sizeof p->name, "%s", val); }
            else if (ki == 1) { if (strlen(val) >= sizeof p->cpu) FAIL("cpu is too long"); snprintf(p->cpu, sizeof p->cpu, "%s", val); }
            else if (ki == 2) { if (whole(val, &iv) || iv < 0 || iv > 9999) FAIL("codename must be a whole number (0 .. 9999)"); p->codename = (int)iv; }
            else if (ki == 3) { if (whole(val, &iv) || iv < 1 || iv > CT_MAX_CORES) FAIL("cores must be a whole number (1 .. %d)", CT_MAX_CORES); p->ncores = (int)iv; }
            else { if (strlen(val) >= sizeof p->saved) FAIL("saved is too long"); snprintf(p->saved, sizeof p->saved, "%s", val); }
        } else if (sec == S_CO) {
            int c = core_idx(key, "core");
            if (c < 0) FAIL("%s is not a setting of [%s] (core0 = -10 ...)", key, SEC_NAME[sec]);
            if (seen_co[c]++) FAIL("%s is there twice", key);
            if (whole(val, &iv)) FAIL("%s must be a whole number", key);
            if (iv > 0) FAIL("%s: a Curve Optimizer value above 0 is never accepted (SRS never sets a CO above 0)", key);
            if (iv < CS_CO_MIN) FAIL("%s: %ld is below the Curve Optimizer range (%d .. 0)", key, iv, CS_CO_MIN);
            p->v.co[c] = (int)iv;
        } else if (sec == S_LIM) {
            int w = -1, i;
            for (i = 0; i < CS_LIM_N; i++) if (!strcmp(key, LIM_KEY[i])) w = i;
            if (w < 0) FAIL("%s is not a setting of [%s] (ppt_w, tdc_a, edc_a, tctl_c)", key, SEC_NAME[sec]);
            if (key_seen[sec][w]++) FAIL("%s is there twice", key);
            if (whole(val, &iv)) FAIL("%s must be a whole number", key);
            if (!lim_value_ok(w, (int)iv)) FAIL("%s: %ld is outside this limit's range", key, iv);
            p->v.lim[w] = (int)iv;
        } else {
            int c;
            if (!strcmp(key, "boost")) {
                if (key_seen[sec][0]++) FAIL("boost is there twice");
                if (!strcmp(val, "on")) p->v.boost = 1; else if (!strcmp(val, "off")) p->v.boost = 0; else FAIL("boost must be on or off");
            } else if (!strcmp(key, "epp")) {
                if (key_seen[sec][1]++) FAIL("epp is there twice");
                if (!epp_ok(val)) FAIL("epp must be one of performance, balance_performance, balance_power, power");
                snprintf(p->v.epp, sizeof p->v.epp, "%s", val);
            } else if ((c = core_idx(key, "max_mhz_core")) >= 0) {
                if (seen_mx[c]++) FAIL("%s is there twice", key);
                if (whole(val, &iv) || iv < MHZ_MIN || iv > MHZ_MAX) FAIL("%s must be a whole number of MHz (%d .. %d)", key, MHZ_MIN, MHZ_MAX);
                p->v.max_mhz[c] = (int)iv;
            } else FAIL("%s is not a setting of [%s] (boost, epp, max_mhz_coreN)", key, SEC_NAME[sec]);
        }
    }
#undef FAIL
    line_no = 0;
    if (!sec_seen[S_PROF] || !p->name[0]) { W("the file has no [%s] name", SEC_NAME[S_PROF]); empty(p); return -1; }
    {   int i, hi = -1;
        for (i = 0; i < CT_MAX_CORES; i++) if (p->v.co[i] != CS_CO_NONE || p->v.max_mhz[i] != -1) hi = i;
        p->v.n = p->ncores > 0 ? p->ncores : hi + 1;
    }
    if (!valid(p, why, n)) { empty(p); return -1; }   /* the same check as the formatter's (e.g. core99 in an 8-core profile) */
    return 0;
}

int cpw_prof_format(const cpw_profile *p, char *out, size_t n)
{
    size_t l = 0;
    int i, any;
    char why[200];
    if (!out || !n) return -1;
    out[0] = 0;
    if (!valid(p, why, sizeof why)) return -1;
#define PUT(...) do { int r_ = snprintf(out + l, n - l, __VA_ARGS__); if (r_ < 0 || (size_t)r_ >= n - l) { out[0] = 0; return -1; } l += (size_t)r_; } while (0)
    PUT("[%s]\nname = %s\n", SEC_NAME[S_PROF], p->name);
    if (p->cpu[0]) PUT("cpu = %s\n", p->cpu);
    if (p->codename >= 0) PUT("codename = %d\n", p->codename);
    if (p->ncores > 0) PUT("cores = %d\n", p->ncores);
    if (p->saved[0]) PUT("saved = %s\n", p->saved);
    for (any = i = 0; i < CT_MAX_CORES; i++) any |= p->v.co[i] != CS_CO_NONE;
    if (any || p->notes[0]) {
        PUT("[%s]\n", SEC_NAME[S_CO]);
        if (p->notes[0]) { PUT("%s", p->notes); if (p->notes[strlen(p->notes) - 1] != '\n') PUT("\n"); }
        for (i = 0; i < CT_MAX_CORES; i++) if (p->v.co[i] != CS_CO_NONE) PUT("core%d = %d\n", i, p->v.co[i]);
    }
    for (any = i = 0; i < CS_LIM_N; i++) any |= p->v.lim[i] != -1;
    if (any) {
        PUT("[%s]\n", SEC_NAME[S_LIM]);
        for (i = 0; i < CS_LIM_N; i++) if (p->v.lim[i] != -1) PUT("%s = %d\n", LIM_KEY[i], p->v.lim[i]);
    }
    for (any = i = 0; i < CT_MAX_CORES; i++) any |= p->v.max_mhz[i] != -1;
    if (any || p->v.boost != -1 || p->v.epp[0]) {
        PUT("[%s]\n", SEC_NAME[S_BOOST]);
        if (p->v.boost != -1) PUT("boost = %s\n", p->v.boost ? "on" : "off");
        if (p->v.epp[0]) PUT("epp = %s\n", p->v.epp);
        for (i = 0; i < CT_MAX_CORES; i++) if (p->v.max_mhz[i] != -1) PUT("max_mhz_core%d = %d\n", i, p->v.max_mhz[i]);
    }
#undef PUT
    if (l > CPW_PROF_MAX_FILE) { out[0] = 0; return -1; }
    return 0;
}

/* ------------------------------------------------------------------ the folder and the files */
static int mkdirs(const char *path)
{
    char q[512];
    size_t i;
    snprintf(q, sizeof q, "%s", path);
    for (i = 1; q[i]; i++) if (q[i] == '/') { q[i] = 0; mkdir(q, 0700); q[i] = '/'; }
    return mkdir(q, 0700) && errno != EEXIST ? -1 : 0;
}

/* 0 = a real folder of yours; 1 = not there (make = 0 only); -1 = cannot be used (why). make = 1 creates it and closes it up to 0700. The folder
   itself is never followed if it is a link; a folder others can write is not read (make = 0) and is chmod'ed to 0700 (make = 1, it is yours). */
static int dir_check(const char *d, int make, char *why, size_t n)
{
    struct stat st;
    if (lstat(d, &st)) {
        if (errno != ENOENT) { W("%s cannot be looked at (%s)", d, strerror(errno)); return -1; }
        if (!make) return 1;
        if (mkdirs(d) || lstat(d, &st)) { W("%s cannot be created (%s)", d, strerror(errno)); return -1; }
    }
    if (S_ISLNK(st.st_mode)) { W("%s is a link, not a folder (SRS does not follow it)", d); return -1; }
    if (!S_ISDIR(st.st_mode)) { W("%s is not a folder", d); return -1; }
    if (st.st_uid != geteuid()) { W("%s belongs to someone else", d); return -1; }
    if (st.st_mode & 077) {
        if (make) { if (chmod(d, 0700)) { W("%s cannot be set to 0700 (%s)", d, strerror(errno)); return -1; } }
        else if (st.st_mode & 022) { W("%s can be written by other users (a profile there could be changed behind your back): save a profile once, or chmod 700 it", d); return -1; }
    }
    return 0;
}

/* the folder's path by bpf_dir's base rule, but never relative to the current folder: 0 = fine, -1 = no usable base (why) */
static int base_path(char *b, size_t bn, char *why, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    b[0] = 0;
    if (!(x && *x == '/') && !(h && *h == '/')) { W("the profile folder cannot be found: HOME is not set (and XDG_CONFIG_HOME is not an absolute path)"); return -1; }
    bpf_cfg_path(b, bn, "cpu-profiles");
    return b[0] == '/' ? 0 : -1;
}

const char *cpw_prof_dir(char *b, size_t n, int make)
{
    if (base_path(b, n, NULL, 0) < 0) return NULL;
    if (make && dir_check(b, 1, NULL, 0) < 0) return NULL;
    return b;
}

static int path_of(const char *name, char *b, size_t bn, int make, char *why, size_t n)
{
    char d[420], s[BPF_NAME_MAX + 8];
    if (!bpf_name_ok(name, why, n)) return -1;
    if (base_path(d, sizeof d, why, n) < 0) return -1;
    if (dir_check(d, make, why, n) < 0) return -1;
    bpf_slug(name, s, sizeof s);
    snprintf(b, bn, "%s/%s" CPW_PROF_EXT, d, s);
    return 0;
}

static int cmp_name(const void *a, const void *b) { return strcasecmp(((const cpw_profile *)a)->name, ((const cpw_profile *)b)->name); }

int cpw_prof_list(cpw_profile **out, int *cnt, int *broken, char *why, size_t n)
{
    char d[420], path[700];
    DIR *dir;
    struct dirent *e;
    cpw_profile *v;
    int k = 0, rc;
    *out = NULL;
    *cnt = 0;
    if (broken) *broken = 0;
    if (base_path(d, sizeof d, why, n) < 0) return -1;
    if ((rc = dir_check(d, 0, why, n)) < 0) return -1;
    if (rc == 1) return 0;
    if (!(dir = opendir(d))) { W("%s cannot be read (%s)", d, strerror(errno)); return -1; }
    if (!(v = calloc(CPW_PROF_MAX, sizeof *v))) { closedir(dir); W("out of memory"); return -1; }
    while ((e = readdir(dir))) {
        size_t l = strlen(e->d_name), el = strlen(CPW_PROF_EXT);
        char *t, w[200], s[BPF_NAME_MAX + 8], want[BPF_NAME_MAX + 16];
        if (l <= el || e->d_name[0] == '.' || strcmp(e->d_name + l - el, CPW_PROF_EXT)) continue;
        if (k >= CPW_PROF_MAX) { if (broken) (*broken)++; continue; }
        snprintf(path, sizeof path, "%s/%s", d, e->d_name);
        if (!(t = bpf_slurp(path, CPW_PROF_MAX_FILE, NULL))) { if (broken) (*broken)++; continue; }   /* a link, a big file, a non-file */
        rc = cpw_prof_parse(t, &v[k], w, sizeof w);
        free(t);
        if (rc) { if (broken) (*broken)++; continue; }
        bpf_slug(v[k].name, s, sizeof s);   /* the file must be the one its name gives */
        snprintf(want, sizeof want, "%s%s", s, CPW_PROF_EXT);
        if (strcmp(want, e->d_name)) { if (broken) (*broken)++; continue; }
        k++;
    }
    closedir(dir);
    qsort(v, (size_t)k, sizeof *v, cmp_name);
    *out = v;
    *cnt = k;
    return 0;
}

int cpw_prof_load(const char *name, cpw_profile *p, char *why, size_t n)
{
    char path[760], *t, w[240];
    struct stat st;
    empty(p);
    if (path_of(name, path, sizeof path, 0, why, n) < 0) return -1;
    if (lstat(path, &st)) { W("there is no CPU profile named \"%s\"", name); return -1; }
    if (S_ISLNK(st.st_mode)) { W("the profile file %s is a link: SRS does not follow it", path); return -1; }
    if (!(t = bpf_slurp(path, CPW_PROF_MAX_FILE, NULL))) { W("the profile file %s cannot be read (not a plain text file, or larger than 64 KiB)", path); return -1; }
    if (cpw_prof_parse(t, p, w, sizeof w)) { free(t); W("the profile file %s cannot be used: %s", path, w); empty(p); return -1; }
    free(t);
    return 0;
}

static int count_values(const cpw_profile *p)
{
    int i, c = 0;
    for (i = 0; i < CT_MAX_CORES; i++) c += (p->v.co[i] != CS_CO_NONE) + (p->v.max_mhz[i] != -1);
    for (i = 0; i < CS_LIM_N; i++) c += p->v.lim[i] != -1;
    return c + (p->v.boost != -1) + (p->v.epp[0] != 0);
}

int cpw_prof_save(cpw_profile *p, int replace, char *why, size_t n)
{
    char path[760], body[CPW_PROF_MAX_FILE + 16];
    struct stat st;
    if (!valid(p, why, n)) return -1;
    if (!p->cpu[0] || p->ncores < 1 || p->codename < 0) { W("a CPU profile records the CPU it was made on (model, codename, core count)"); return -1; }
    if (!count_values(p)) { W("a profile must set at least one value"); return -1; }
    if (!p->saved[0]) {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(p->saved, sizeof p->saved, "%Y-%m-%d %H:%M", &tm);
    }
    if (cpw_prof_format(p, body, sizeof body)) { W("the profile is too long to write"); return -1; }
    if (path_of(p->name, path, sizeof path, 1, why, n) < 0) return -1;
    if (!lstat(path, &st) && S_ISREG(st.st_mode)) {   /* the same file for a different name ("A b" and "A-b" share one slug): never overwritten */
        char *t = bpf_slurp(path, CPW_PROF_MAX_FILE, NULL);
        cpw_profile o;
        if (t && !cpw_prof_parse(t, &o, NULL, 0) && strcasecmp(o.name, p->name)) { free(t); W("a profile with a similar name exists: %s", o.name); return -1; }
        free(t);
    }
    if (!replace && !lstat(path, &st)) { W("a CPU profile named \"%s\" exists already (choose another name, or delete or rename that one first)", p->name); return -1; }
    if (replace && !lstat(path, &st) && !S_ISREG(st.st_mode)) { W("%s is not a plain file: SRS does not replace it", path); return -1; }
    if (bpf_write_file(path, body, !replace)) {
        if (errno == EEXIST) W("a CPU profile named \"%s\" exists already", p->name);
        else W("%s cannot be written (%s)", path, strerror(errno));
        return -1;
    }
    return 0;
}

int cpw_prof_rename(const char *old, const char *newname, char *why, size_t n)
{
    char po[760], pn[760], body[CPW_PROF_MAX_FILE + 16];
    cpw_profile p;
    struct stat st;
    int same_file;
    if (path_of(old, po, sizeof po, 0, why, n) < 0 || path_of(newname, pn, sizeof pn, 1, why, n) < 0) return -1;
    if (cpw_prof_load(old, &p, why, n) < 0) return -1;
    same_file = !strcmp(po, pn);
    if (!same_file && !lstat(pn, &st)) { W("a CPU profile named \"%s\" exists already", newname); return -1; }
    snprintf(p.name, sizeof p.name, "%s", newname);
    if (cpw_prof_format(&p, body, sizeof body)) { W("the profile cannot be written under that name"); return -1; }
    if (bpf_write_file(pn, body, !same_file)) { W("%s cannot be written (%s)", pn, strerror(errno)); return -1; }
    if (!same_file && unlink(po)) { W("the new file is written, but %s could not be removed (%s)", po, strerror(errno)); return -1; }
    return 0;
}

int cpw_prof_delete(const char *name, char *why, size_t n)
{
    char path[760];
    struct stat st;
    if (path_of(name, path, sizeof path, 0, why, n) < 0) return -1;
    if (lstat(path, &st)) { W("there is no CPU profile named \"%s\"", name); return -1; }
    if (!S_ISREG(st.st_mode)) { W("%s is not a plain file: SRS does not delete it as a profile", path); return -1; }
    if (unlink(path)) { W("%s cannot be deleted (%s)", path, strerror(errno)); return -1; }
    return 0;
}

/* ------------------------------------------------------------------ fit, save-from-values, plan, compare */
int cpw_prof_fits(const cpw_profile *p, const char *cpu, int codename, int ncores, char *why, size_t n)
{
    if (!p->cpu[0] || p->ncores < 1 || p->codename < 0) { W("this profile does not say which CPU it was made on, so it is not applied"); return 0; }
    if (!cpu || !cpu[0]) { W("the CPU in this computer is not known, so the profile is not applied"); return 0; }
    if (strcmp(p->cpu, cpu) || p->codename != codename || p->ncores != ncores) {
        W("made on another CPU (%s, %d cores)", p->cpu, p->ncores);
        return 0;
    }
    return 1;
}

int cpw_prof_from_values(const ctune_values *v, cpw_profile *p, char *note, size_t n)
{
    int i, bad = 0;
    size_t nl = 0, ql = 0;
    if (note && n) note[0] = 0;
    p->v = *v;
    p->notes[0] = 0;
    if (p->v.n > 0 && p->v.n <= CT_MAX_CORES) p->ncores = p->v.n;
#define DROP(...) do { char one[160], line[200]; snprintf(one, sizeof one, __VA_ARGS__); bad++; \
        snprintf(line, sizeof line, "# %s\n", one); \
        if (ql + strlen(line) < sizeof p->notes) { memcpy(p->notes + ql, line, strlen(line) + 1); ql += strlen(line); } \
        if (note && n && nl + strlen(one) + 3 < n) nl += (size_t)snprintf(note + nl, n - nl, "%s%s", nl ? "; " : "", one); } while (0)
    for (i = 0; i < CT_MAX_CORES; i++) {
        int c = v->co[i], m = v->max_mhz[i];
        if (c != CS_CO_NONE && !(c <= 0 && c >= CS_CO_MIN)) {
            p->v.co[i] = CS_CO_NONE;
            if (c > 0) DROP("core%d: BIOS CO +%d is not saved (SRS never sets a CO above 0)", i, c);
            else DROP("core%d: BIOS CO %d is not saved (outside %d .. 0)", i, c, CS_CO_MIN);
        }
        if (m != -1 && (m < MHZ_MIN || m > MHZ_MAX)) { p->v.max_mhz[i] = -1; DROP("core%d: highest clock %d MHz is not saved (outside %d .. %d)", i, m, MHZ_MIN, MHZ_MAX); }
    }
    for (i = 0; i < CS_LIM_N; i++)
        if (v->lim[i] != -1 && !lim_value_ok(i, v->lim[i])) { p->v.lim[i] = -1; DROP("%s: %d is not saved (outside this limit's range)", LIM_KEY[i], v->lim[i]); }
    if (v->boost < -1 || v->boost > 1) { p->v.boost = -1; DROP("boost: the value %d is not saved", v->boost); }
    if (memchr(v->epp, 0, sizeof v->epp) == NULL || (v->epp[0] && !epp_ok(v->epp))) { p->v.epp[0] = 0; p->v.epp[sizeof p->v.epp - 1] = 0; DROP("epp: the start value is not one of the four words and is not saved"); }
#undef DROP
    return bad;
}

static int co_toward(int now, int want) { return now != CS_CO_NONE && want > now; }

int cpw_prof_plan(const cpw_profile *p, const ctune_values *now, cpw_step *s, int max, char *why, size_t wn)
{
    int i, k = 0, pass;
    char w[200];
    ctune_values none;
    if (why && wn) why[0] = 0;
    if (!valid(p, w, sizeof w)) { if (why && wn) snprintf(why, wn, "%s", w); return -2; }
    if (!now) { ctune_values_clear(&none); now = &none; }
#define ADD(K, I, V, E) do { if (k >= max || !s) { if (why && wn) snprintf(why, wn, "the profile needs more than %d steps", max); return -1; } s[k].kind = (K); s[k].idx = (I); s[k].value = (V); snprintf(s[k].epp, sizeof s[k].epp, "%s", (E)); k++; } while (0)
    for (pass = 0; pass < 4; pass++) {   /* 0 CO toward 0, 1 limits lowered, 2 CO away, 3 limits raised */
        if (pass == 0 || pass == 2) {
            for (i = 0; i < CT_MAX_CORES; i++) {
                int w = p->v.co[i];
                if (w == CS_CO_NONE || w == now->co[i]) continue;
                if (co_toward(now->co[i], w) == (pass == 0)) ADD(CPW_STEP_CO, i, w, "");
            }
        } else {
            for (i = 0; i < CS_LIM_N; i++) {
                int w = p->v.lim[i], c = now->lim[i];
                if (w == -1 || w == c) continue;
                if ((c != -1 && w < c) == (pass == 1)) ADD(CPW_STEP_LIM, i, w, "");
            }
        }
    }
    if (p->v.boost != -1 && p->v.boost != now->boost) ADD(CPW_STEP_BOOST, -1, p->v.boost, "");
    if (p->v.epp[0] && strcmp(p->v.epp, now->epp)) ADD(CPW_STEP_EPP, -1, 0, p->v.epp);
    for (i = 0; i < CT_MAX_CORES; i++)
        if (p->v.max_mhz[i] != -1 && p->v.max_mhz[i] != now->max_mhz[i]) ADD(CPW_STEP_MAX, i, p->v.max_mhz[i], "");
#undef ADD
    return k;
}

static void cell(char *b, size_t n, int have, const char *fmt, int v) { if (have) snprintf(b, n, fmt, v); else snprintf(b, n, "-"); }

void cpw_prof_compare_text(const cpw_profile *p, const ctune_values *start, const ctune_values *now, char *b, size_t n)
{
    size_t l = 0;
    int i;
    char a[40], c[40], d[40];
    if (!b || !n) return;
    b[0] = 0;
#define ROW(NAME, A, C, D) do { if (l < n) { int r_ = snprintf(b + l, n - l, "%-22s %-20s %-20s %-20s\n", (NAME), (A), (C), (D)); if (r_ > 0) l += (size_t)r_; } } while (0)
    ROW("Setting", "Profile", "BIOS", "Now");
    for (i = 0; i < CT_MAX_CORES; i++) {
        char nm[40];
        if (p->v.co[i] == CS_CO_NONE) continue;
        snprintf(nm, sizeof nm, "Core %d CO", i);
        cell(a, sizeof a, 1, "%d", p->v.co[i]);
        cell(c, sizeof c, start && start->co[i] != CS_CO_NONE, "%d", start ? start->co[i] : 0);
        cell(d, sizeof d, now && now->co[i] != CS_CO_NONE, "%d", now ? now->co[i] : 0);
        ROW(nm, a, c, d);
    }
    {   static const char *const nm[CS_LIM_N] = { "PPT (W)", "TDC (A)", "EDC (A)", "Tctl (C)" };
        for (i = 0; i < CS_LIM_N; i++) {
            if (p->v.lim[i] == -1) continue;
            cell(a, sizeof a, 1, "%d", p->v.lim[i]);
            cell(c, sizeof c, start && start->lim[i] != -1, "%d", start ? start->lim[i] : 0);
            cell(d, sizeof d, now && now->lim[i] != -1, "%d", now ? now->lim[i] : 0);
            ROW(nm[i], a, c, d);
        }
    }
    if (p->v.boost != -1) {
        cell(a, sizeof a, 1, "%d", p->v.boost);
        snprintf(a, sizeof a, "%s", p->v.boost ? "on" : "off");
        snprintf(c, sizeof c, "%s", !start || start->boost == -1 ? "-" : start->boost ? "on" : "off");
        snprintf(d, sizeof d, "%s", !now || now->boost == -1 ? "-" : now->boost ? "on" : "off");
        ROW("Boost", a, c, d);
    }
    if (p->v.epp[0]) ROW("EPP", p->v.epp, start && start->epp[0] ? start->epp : "-", now && now->epp[0] ? now->epp : "-");
    for (i = 0; i < CT_MAX_CORES; i++) {
        char nm[40];
        if (p->v.max_mhz[i] == -1) continue;
        snprintf(nm, sizeof nm, "Core %d highest MHz", i);
        cell(a, sizeof a, 1, "%d", p->v.max_mhz[i]);
        cell(c, sizeof c, start && start->max_mhz[i] != -1, "%d", start ? start->max_mhz[i] : 0);
        cell(d, sizeof d, now && now->max_mhz[i] != -1, "%d", now ? now->max_mhz[i] : 0);
        ROW(nm, a, c, d);
    }
#undef ROW
    if (l >= n) b[n - 1] = 0;
}

/* ------------------------------------------------------------------ (Task 15) the steps in words */
void cpw_step_text(const cpw_step *s, char *b, size_t n)
{
    if (!b || !n) return;
    switch (s->kind) {
    case CPW_STEP_CO: snprintf(b, n, "Core %d CO %d", s->idx, s->value); break;
    case CPW_STEP_LIM: snprintf(b, n, "%s %d %s", ctune_lim_name(s->idx), s->value, ctune_lim_unit(s->idx)); break;
    case CPW_STEP_BOOST: snprintf(b, n, "boost %s", s->value ? "on" : "off"); break;
    case CPW_STEP_EPP: snprintf(b, n, "EPP %s", s->epp); break;
    case CPW_STEP_MAX: snprintf(b, n, "Core %d's highest clock %d MHz", s->idx, s->value); break;
    default: snprintf(b, n, "a step this build does not know"); break;
    }
}

void cpw_plan_text(const cpw_step *s, int n, char *b, size_t bn)
{
    size_t l;
    int i;
    char one[120];
    if (!b || !bn) return;
    l = (size_t)snprintf(b, bn, "The plan (safe steps first): %d step%s.\n", n, n == 1 ? "" : "s");
    for (i = 0; i < n && l < bn; i++) {
        cpw_step_text(&s[i], one, sizeof one);
        l += (size_t)snprintf(b + l, bn - l, "  %d. %s\n", i + 1, one);
    }
    if (l >= bn) b[bn - 1] = 0;
}
