/* burner_profile.c - SRS Burner's profiles: the user's profile files, a search result or a Tux Burner profile made
 * into one, and "Save for LACT" (a new file in SRS's own folder). See burner_profile.h.
 *
 * Reads only what other programs wrote with the small JSON reader (tjson.c): every number is bounded, every string
 * cut to its field, a file longer than BPF_MAX_FILE is not read. Writes only the user's own files, whole and synced.
 *
 * Tux Burner (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek, GPL-3.0-or-later): the shape of
 * its saved AMD profiles and of its LACT entries was read (facts only); no code was copied.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner_profile.h"
#include "tjson.h"
#include "srs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define W(...) do { if (why && n) snprintf(why, n, __VA_ARGS__); } while (0)

/* ------------------------------------------------------------------ names, tiers, values */
/* ASCII only, whatever the locale: the window runs in the user's locale (gtk_init calls setlocale), the command line
   and the service in "C". With <ctype.h> a Turkish locale would lower "I" to a dotless i (another file name than the
   command line's) and an ISO 8859 locale would take bytes above 0x7f as letters */
static int a_digit(int c) { return c >= '0' && c <= '9'; }
static int a_alnum(int c) { return a_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int a_hex(int c) { return a_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int a_lower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
static int a_casecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = a_lower((unsigned char)*a), y = a_lower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}

static int name_char(int c) { return a_alnum(c) || c == ' ' || c == '-' || c == '_' || c == '.' || c == '+' || c == '(' || c == ')'; }

int bpf_name_ok(const char *name, char *why, size_t n)
{
    size_t l, i;
    char slug[BPF_NAME_MAX + 8];
    if (!name || !(l = strlen(name))) { W("a profile needs a name"); return 0; }
    if (l > BPF_NAME_MAX) { W("a profile name has at most %d characters", BPF_NAME_MAX); return 0; }
    if (name[0] == ' ' || name[l - 1] == ' ') { W("a profile name does not start or end with a space"); return 0; }
    for (i = 0; i < l; i++)
        if (!name_char((unsigned char)name[i])) { W("a profile name may hold letters, digits, spaces and - _ . + ( ) only"); return 0; }
    bpf_slug(name, slug, sizeof slug);
    if (strspn(slug, "-.") == strlen(slug)) { W("a profile name needs at least one letter or digit"); return 0; }
    return 1;
}

void bpf_slug(const char *name, char *out, size_t n)
{
    size_t i, o = 0;
    if (!n) return;
    for (i = 0; name && name[i] && o + 1 < n; i++) {
        unsigned char c = (unsigned char)name[i];
        char d = a_alnum(c) ? (char)a_lower(c) : c == '.' || c == '_' ? (char)c : '-';
        if (d == '-' && o && out[o - 1] == '-') continue;
        out[o++] = d;
    }
    out[o] = 0;
    if (out[0] == '.') out[0] = '-';   /* never a hidden file, never "." or ".." */
}

static const char *const tier_words[] = { "", "efficiency", "balanced", "performance" };
static const char *const tier_labels[] = { "-", "Efficiency", "Balanced", "Performance" };
const char *bpf_tier_word(int t) { return t >= BPT_NONE && t <= BPT_PERFORMANCE ? tier_words[t] : ""; }
const char *bpf_tier_label(int t) { return t >= BPT_NONE && t <= BPT_PERFORMANCE ? tier_labels[t] : "-"; }
int bpf_tier_parse(const char *s)
{
    int t;
    if (!s) return -1;
    if (!*s || !a_casecmp(s, "none") || !strcmp(s, "-")) return BPT_NONE;
    for (t = BPT_EFFICIENCY; t <= BPT_PERFORMANCE; t++) if (!a_casecmp(s, tier_words[t])) return t;
    return -1;
}

int bpf_count(const bpf_profile *p)
{
    int i, k = 0;
    for (i = 0; i < BPV_N; i++) k += p->v[i] != BPF_NONE;
    return k;
}

void bpf_values_text(const bpf_profile *p, char *b, size_t n)
{
    size_t l = 0;
    if (!n) return;
    b[0] = 0;
#define V(i, f) if (p->v[i] != BPF_NONE && l < n) l += (size_t)snprintf(b + l, n - l, f, l ? ", " : "", p->v[i])
    V(BPV_VO, "%svoltage offset %+d mV");
    V(BPV_SCLK, "%score clock offset %+d MHz");
    V(BPV_MCLK, "%smemory clock %d MHz");
    V(BPV_POWER, "%spower limit %d W");
#undef V
    if (!l) snprintf(b, n, "no values");
}

/* ------------------------------------------------------------------ JSON in and out */
static const char *const keys[BPV_N] = { "voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w" };
/* the bounds a value must have to be read at all (the service checks the card's own ranges) */
static const int vmin[BPV_N] = { -2000, -10000, 1, 1 }, vmax[BPV_N] = { 2000, 10000, 100000, 100000 };

static int whole_json(const char *text)
{
    const char *e;
    if (!text) return 0;
    e = tj_skip(tj_ws(text), 0);
    return e && !*tj_ws(e);
}

/* "0000:03:00.0": a hex digit in every 'h' place, as burner_card.c bc_pci_ok (RTM Gemini p4 G1: sscanf's %x let
   spaces, + and - signs and a 0x through, so "-001:-1:-1.0" was read as an address) */
static int pci_ok(const char *s)
{
    static const char shape[] = "hhhh:hh:hh.h";
    size_t i;
    if (!s || strlen(s) != sizeof shape - 1) return 0;
    for (i = 0; shape[i]; i++)
        if (shape[i] == 'h' ? !a_hex((unsigned char)s[i]) : s[i] != shape[i]) return 0;
    return 1;
}

/* "0x1002": 0x and exactly four hex digits (G1: strtoul let "0x+123", "0x  12" and "0x0x12" through) */
static int hexid(const char *v, unsigned *out)
{
    char t[16];
    int i;
    if (!tj_text(v, t, sizeof t) || strncmp(t, "0x", 2) || strlen(t) != 6) return 0;
    for (i = 2; i < 6; i++) if (!a_hex((unsigned char)t[i])) return 0;
    *out = (unsigned)strtoul(t + 2, NULL, 16);
    return 1;
}

static void clean(char *s)   /* one line of plain text: control characters become spaces */
{
    for (; *s; s++) if ((unsigned char)*s < 0x20 || *s == 0x7f) *s = ' ';
}

static int card_read(const char *c, bpf_profile *p, char *why, size_t n)
{
    if (!c || !tj_text(tj_key(c, "pci"), p->pci, sizeof p->pci) || !pci_ok(p->pci)) { W("the card's PCI address is missing or wrong"); return -1; }
    if (!hexid(tj_key(c, "vendor_id"), &p->vid) || !hexid(tj_key(c, "device_id"), &p->did) ||
        !hexid(tj_key(c, "subsystem_vendor_id"), &p->svid) || !hexid(tj_key(c, "subsystem_device_id"), &p->sdid)) {
        W("the card's four PCI ids are missing or wrong");
        return -1;
    }
    tj_text(tj_key(c, "name"), p->card_name, sizeof p->card_name);
    clean(p->card_name);
    return 0;
}

static int values_read(const char *v, bpf_profile *p, char *why, size_t n)
{
    int i;
    if (!v || *tj_ws(v) != '{') { W("the profile has no values"); return -1; }
    for (i = 0; i < BPV_N; i++) {
        const char *x = tj_key(v, keys[i]);
        int k;
        p->v[i] = BPF_NONE;
        if (!x || !strncmp(tj_ws(x), "null", 4)) continue;
        if (!tj_num(x, &k) || k < vmin[i] || k > vmax[i]) { W("the value %s is not a number SRS accepts", keys[i]); return -1; }
        p->v[i] = k;
    }
    return 0;
}

static void blank(bpf_profile *p)
{
    int i;
    memset(p, 0, sizeof *p);
    for (i = 0; i < BPV_N; i++) p->v[i] = p->with[i] = BPF_NONE;
}

/* "checked with": the values that are not the profile's own (a number, or null for one SRS could not read). 0 = read
   (also: none there); -1 = not a list SRS accepts (why) */
static int with_read(const char *w, bpf_profile *p, char *why, size_t n)
{
    int i;
    for (i = 0; i < BPV_N; i++) p->with[i] = BPF_NONE;
    p->with_have = 0;
    if (!w || !strncmp(tj_ws(w), "null", 4)) return 0;
    if (*tj_ws(w) != '{') { W("the profile's \"checked with\" values are not a list SRS accepts"); return -1; }
    for (i = 0; i < BPV_N; i++) {
        const char *x = tj_key(w, keys[i]);
        int k;
        if (!x || !strncmp(tj_ws(x), "null", 4) || p->v[i] != BPF_NONE) continue;   /* (its own value is never one of them) */
        if (!tj_num(x, &k) || k < (i == BPV_VO ? -2000 : i == BPV_SCLK ? -10000 : 0) || k > vmax[i]) {
            W("the \"checked with\" value %s is not a number SRS accepts", keys[i]);
            return -1;
        }
        p->with[i] = k;
    }
    p->with_have = 1;
    return 0;
}

void bpf_with_text(const bpf_profile *p, char *b, size_t n)
{
    size_t l = 0;
    if (!n) return;
    b[0] = 0;
    if (!p->with_have) { snprintf(b, n, "not recorded"); return; }
#define V(i, f) if (p->v[i] == BPF_NONE && p->with[i] != BPF_NONE && l < n) l += (size_t)snprintf(b + l, n - l, f, l ? ", " : "", p->with[i])
    V(BPV_VO, "%svoltage offset %+d mV");
    V(BPV_SCLK, "%score clock offset %+d MHz");
    V(BPV_MCLK, "%smemory clock %d MHz");
    V(BPV_POWER, "%spower limit %d W");
#undef V
    if (!l) snprintf(b, n, "no other value SRS could read");
}

void bpf_checked_text(const bpf_profile *p, char *b, size_t n)
{
    static const char *const what[BPV_N] = { "voltage offset", "core clock offset", "memory clock", "power limit" };
    char wt[300], nul[160] = "";
    size_t l = 0;
    int i;
    if (!n) return;
    if (!p->checked) { snprintf(b, n, "no (it did not pass SRS's final check, or was never put to it)"); return; }
    if (!p->with_have) {
        snprintf(b, n, "no (it does not say which other values the card had during the search that checked it - an earlier SRS made it -, "
                       "so SRS cannot tell what \"checked\" covers)");
        return;
    }
    for (i = 0; i < BPV_N; i++)
        if (p->v[i] == BPF_NONE && p->with[i] == BPF_NONE && l < sizeof nul)
            l += (size_t)snprintf(nul + l, sizeof nul - l, "%s%s", l ? ", " : "", what[i]);
    bpf_with_text(p, wt, sizeof wt);
    snprintf(b, n, "%s - only together with: %s%s%s; with other values it is not checked", p->checked_by, wt,
             nul[0] ? " (the search could not read the card's " : "", nul[0] ? nul : "");
    if (nul[0] && strlen(b) + 2 < n) {   /* close the bracket before "; with other values" */
        char *x = strstr(b, "; with other values");
        if (x) { memmove(x + 1, x, strlen(x) + 1); *x = ')'; }
    }
}

int bpf_checked_for(const bpf_profile *p, const int card[BPV_N], unsigned skip, char *why, size_t n)
{
    static const char *const what[BPV_N] = { "voltage offset", "core clock offset", "memory clock", "power limit" };
    static const char *const unit[BPV_N] = { "mV", "MHz", "MHz", "W" };
    int i;
    if (n) why[0] = 0;
    if (!p->checked) { W("it is not checked"); return 0; }
    if (!p->with_have) {
        W("it does not say which other values the card had during the search that checked it (an earlier SRS made it), so SRS cannot "
          "tell what \"checked\" covers");
        return 0;
    }
    for (i = 0; i < BPV_N; i++) {
        int c = card[i], w = p->with[i], bad;
        char a[24], b[24];
        if (p->v[i] != BPF_NONE || (skip & (1u << i))) continue;
        if (w == BPF_NONE) {
            /* RTM review L75: the search could not read it (null) - unknown, not "anything goes". Only a value SRS cannot
               read now either (a card without that control) passes */
            if (c == BPF_NONE) continue;
            snprintf(a, sizeof a, i <= BPV_SCLK ? "%+d %s" : "%d %s", c, unit[i]);
            W("the search that checked it could not read the card's %s, so SRS cannot tell whether \"checked\" covers the %s it has now", what[i], a);
            return 0;
        }
        if (c == BPF_NONE) { W("SRS cannot read the card's %s, and the profile was checked with %d %s", what[i], w, unit[i]); return 0; }
        bad = i == BPV_VO ? c < w : i == BPV_POWER ? c != w : c > w;
        if (!bad) continue;
        snprintf(a, sizeof a, i <= BPV_SCLK ? "%+d %s" : "%d %s", c, unit[i]);
        snprintf(b, sizeof b, i <= BPV_SCLK ? "%+d %s" : "%d %s", w, unit[i]);
        W("the card's %s is %s, but the search that checked this profile ran at %s (%s): that combination was never tested", what[i], a, b,
          i == BPV_VO ? "a deeper undervolt now" : i == BPV_POWER ? "another power limit now" : "a higher value now");
        return 0;
    }
    return 1;
}

int bpf_parse(const char *text, bpf_profile *p, char *why, size_t n)
{
    char fmt[40], tier[24];
    int ver;
    blank(p);
    if (!whole_json(text)) { W("not a JSON file"); return -1; }
    if (!tj_text(tj_key(text, "format"), fmt, sizeof fmt) || strcmp(fmt, "srs-burner-profile")) { W("not an SRS Burner profile"); return -1; }
    if (!tj_num(tj_key(text, "format_version"), &ver) || ver != 1) { W("a profile format this SRS does not know (a newer SRS wrote it?)"); return -1; }
    if (!tj_text(tj_key(text, "name"), p->name, sizeof p->name) || !bpf_name_ok(p->name, why, n)) { if (why && n && !why[0]) W("the profile has no name"); return -1; }
    if (card_read(tj_key(text, "card"), p, why, n) || values_read(tj_key(text, "values"), p, why, n)) return -1;
    if (!bpf_count(p)) { W("the profile sets no value"); return -1; }
    if (with_read(tj_key(text, "checked_with"), p, why, n)) return -1;
    tier[0] = 0;
    tj_text(tj_key(text, "tier"), tier, sizeof tier);
    if ((p->tier = bpf_tier_parse(tier)) < 0) { W("the tier '%s' is not Efficiency, Balanced or Performance", tier); return -1; }
    p->checked = tj_true(tj_key(text, "checked"));
    tj_text(tj_key(text, "checked_by"), p->checked_by, sizeof p->checked_by);
    tj_text(tj_key(text, "source"), p->source, sizeof p->source);
    tj_text(tj_key(text, "origin"), p->origin, sizeof p->origin);
    tj_text(tj_key(text, "created"), p->created, sizeof p->created);
    tj_text(tj_key(text, "srs_version"), p->srs_version, sizeof p->srs_version);
    tj_text(tj_key(text, "note"), p->note, sizeof p->note);
    clean(p->checked_by); clean(p->source); clean(p->origin); clean(p->created); clean(p->srs_version); clean(p->note);
    /* a profile file is the user's own and anybody with their login could edit it: "checked" is believed only
       with a "checked by" text, and is shown with it every time */
    if (p->checked && !p->checked_by[0]) p->checked = 0;
    return 0;
}

static void js(char *out, size_t n, size_t *l, const char *k, const char *s)
{
    size_t o = *l;
    if (o >= n) return;
    o += (size_t)snprintf(out + o, n - o, ",\"%s\":\"", k);
    for (; s && *s && o + 8 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, n - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    if (o + 2 < n) { out[o++] = '"'; out[o] = 0; }
    else o = n;
    *l = o;
}

int bpf_format(const bpf_profile *p, char *out, size_t n)
{
    size_t l;
    int i, first = 1;
    if (n < 64) return -1;
    l = (size_t)snprintf(out, n, "{\"format\":\"srs-burner-profile\",\"format_version\":1");
    js(out, n, &l, "name", p->name);
    if (l < n) l += (size_t)snprintf(out + l, n - l, ",\"card\":{\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
                                     "\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
                                     p->pci, p->vid & 0xffff, p->did & 0xffff, p->svid & 0xffff, p->sdid & 0xffff);
    js(out, n, &l, "name", p->card_name);
    if (l < n) l += (size_t)snprintf(out + l, n - l, "},\"values\":{");
    for (i = 0; i < BPV_N && l < n; i++)
        if (p->v[i] != BPF_NONE) { l += (size_t)snprintf(out + l, n - l, "%s\"%s\":%d", first ? "" : ",", keys[i], p->v[i]); first = 0; }
    if (l < n) l += (size_t)snprintf(out + l, n - l, "}");
    if (p->tier == BPT_NONE) { if (l < n) l += (size_t)snprintf(out + l, n - l, ",\"tier\":null"); }
    else js(out, n, &l, "tier", bpf_tier_word(p->tier));
    if (l < n) l += (size_t)snprintf(out + l, n - l, ",\"checked\":%s", p->checked ? "true" : "false");
    js(out, n, &l, "checked_by", p->checked_by);
    if (p->with_have && l < n) {   /* "checked with" (3.0 phase 8 triple check) */
        int f = 1;
        l += (size_t)snprintf(out + l, n - l, ",\"checked_with\":{");
        for (i = 0; i < BPV_N && l < n; i++)
            if (p->v[i] == BPF_NONE) {
                if (p->with[i] == BPF_NONE) l += (size_t)snprintf(out + l, n - l, "%s\"%s\":null", f ? "" : ",", keys[i]);
                else l += (size_t)snprintf(out + l, n - l, "%s\"%s\":%d", f ? "" : ",", keys[i], p->with[i]);
                f = 0;
            }
        if (l < n) l += (size_t)snprintf(out + l, n - l, "}");
    }
    js(out, n, &l, "source", p->source);
    js(out, n, &l, "origin", p->origin);
    js(out, n, &l, "created", p->created);
    js(out, n, &l, "srs_version", p->srs_version);
    js(out, n, &l, "note", p->note);
    if (l + 3 >= n) return -1;
    l += (size_t)snprintf(out + l, n - l, "}\n");
    return 0;
}

/* ------------------------------------------------------------------ files */
static int mkdirs(const char *path)
{
    char p[512];
    size_t i;
    snprintf(p, sizeof p, "%s", path);
    for (i = 1; p[i]; i++) if (p[i] == '/') { p[i] = 0; mkdir(p, 0700); p[i] = '/'; }
    return mkdir(p, 0700) && errno != EEXIST ? -1 : 0;
}

static const char *base(char *b, size_t n, const char *env, const char *dflt, const char *sub, int make)
{
    const char *x = getenv(env), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs/%s", x, sub);
    else snprintf(b, n, "%s/%s/srs/%s", h && *h ? h : ".", dflt, sub);
    if (make) mkdirs(b);
    return b;
}
const char *bpf_dir(char *b, size_t n, int make) { return base(b, n, "XDG_CONFIG_HOME", ".config", "gpu-profiles", make); }
/* (4.0 chain D Task 9) the same base rule as bpf_dir for another folder under srs/ (never creates it) */
const char *bpf_cfg_path(char *b, size_t n, const char *sub) { return base(b, n, "XDG_CONFIG_HOME", ".config", sub, 0); }
const char *bpf_lact_dir(char *b, size_t n, int make) { return base(b, n, "XDG_DATA_HOME", ".local/share", "lact-export", make); }

const char *bpf_tux_dir(int i, char *b, size_t n)
{
    static const char *const names[] = { "TuxBurner", "PenguinBurner" };
    const char *h = getenv("HOME");
    if (i < 0 || i > 1) return NULL;
    snprintf(b, n, "%s/.config/%s/auto-uv-profiles", h && *h ? h : ".", names[i]);   /* Tux Burner uses the home folder, not XDG_CONFIG_HOME */
    return b;
}

char *bpf_slurp(const char *path, size_t max, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
    struct stat st;
    char *b;
    size_t got = 0;
    ssize_t r;
    if (len) *len = 0;
    if (fd < 0) return NULL;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > (off_t)max || !(b = malloc(max + 1))) { close(fd); return NULL; }
    while (got < max && (r = read(fd, b + got, max - got)) > 0) got += (size_t)r;
    close(fd);
    b[got] = 0;
    if (memchr(b, 0, got)) { free(b); return NULL; }   /* text only */
    if (len) *len = got;
    return b;
}

int bpf_write_file(const char *path, const char *body, int excl)
{
    char tmp[600], dir[600], *sl;
    int fd, rc = 0, e = 0;
    size_t l = strlen(body), o = 0;
    struct stat st;
    if (excl && !lstat(path, &st)) { errno = EEXIST; return -1; }
    snprintf(tmp, sizeof tmp, "%s.new%ld", path, (long)getpid());
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0 && errno == EEXIST) {   /* a leftover of an earlier SRS that had this process number and was killed mid-write */
        unlink(tmp);
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0 && errno == EEXIST) errno = EBUSY;   /* never reported as "the profile exists already" */
    }
    if (fd < 0) return -1;
    while (o < l) {
        ssize_t w = write(fd, body + o, l - o);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; e = w < 0 ? errno : ENOSPC; rc = -1; break; }
        o += (size_t)w;
    }
    if (!rc && fsync(fd)) { e = errno; rc = -1; }
    close(fd);
    if (!rc && excl) {   /* link() refuses an existing name: never over a file another program made meanwhile */
        if (link(tmp, path)) { e = errno; rc = -1; }
        unlink(tmp);
    } else if (!rc && rename(tmp, path)) { e = errno; rc = -1; }
    if (rc) { unlink(tmp); errno = e; return -1; }
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) { *sl = 0; if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(fd); close(fd); } }
    return 0;
}

static void path_of(const char *name, char *b, size_t n, int make)
{
    char d[400], s[BPF_NAME_MAX + 8];
    bpf_slug(name, s, sizeof s);
    snprintf(b, n, "%s/%s.json", bpf_dir(d, sizeof d, make), s);
}

static int cmp_name(const void *a, const void *b) { return a_casecmp(((const bpf_profile *)a)->name, ((const bpf_profile *)b)->name); }

static int list_more;   /* the last bpf_list: files beyond BPF_MAX that were not read */
int bpf_list_more(void) { return list_more; }

int bpf_exists(const char *name)
{
    char path[600];
    struct stat st;
    path_of(name, path, sizeof path, 0);
    return !lstat(path, &st);
}

int bpf_same_file(const char *a, const char *b)
{
    char x[BPF_NAME_MAX + 8], y[BPF_NAME_MAX + 8];
    bpf_slug(a, x, sizeof x);
    bpf_slug(b, y, sizeof y);
    return !strcmp(x, y);
}

int bpf_list(bpf_profile **out, int *n, int *broken, char *why, size_t wn)
{
    char d[400], path[700];
    DIR *dir;
    struct dirent *e;
    bpf_profile *v;
    int k = 0;
    *out = NULL;
    *n = 0;
    if (broken) *broken = 0;
    list_more = 0;
    bpf_dir(d, sizeof d, 0);
    if (!(dir = opendir(d))) {
        if (errno == ENOENT) return 0;
        snprintf(why, wn, "%s cannot be read (%s)", d, strerror(errno));
        return -1;
    }
    if (!(v = calloc(BPF_MAX, sizeof *v))) { closedir(dir); snprintf(why, wn, "out of memory"); return -1; }
    while ((e = readdir(dir))) {
        size_t l = strlen(e->d_name);
        char *t, w[200];
        if (l < 6 || e->d_name[0] == '.' || strcmp(e->d_name + l - 5, ".json")) continue;
        if (k >= BPF_MAX) { list_more++; continue; }   /* said by the callers: never left out silently */
        snprintf(path, sizeof path, "%s/%s", d, e->d_name);
        if (!(t = bpf_slurp(path, BPF_MAX_FILE, NULL))) { if (broken) (*broken)++; continue; }
        if (bpf_parse(t, &v[k], w, sizeof w)) { if (broken) (*broken)++; free(t); continue; }
        free(t);
        {   /* the file must be the one its name gives (a copied file would be a second profile of that name) */
            char s[BPF_NAME_MAX + 8], want[BPF_NAME_MAX + 16];
            bpf_slug(v[k].name, s, sizeof s);
            snprintf(want, sizeof want, "%s.json", s);
            if (strcmp(want, e->d_name)) { if (broken) (*broken)++; continue; }
        }
        snprintf(v[k].file, sizeof v[k].file, "%s", path);
        k++;
    }
    closedir(dir);
    qsort(v, (size_t)k, sizeof *v, cmp_name);
    *out = v;
    *n = k;
    return 0;
}

int bpf_load(const char *name, bpf_profile *p, char *why, size_t n)
{
    char path[600], *t, w[300];
    blank(p);
    if (!bpf_name_ok(name, why, n)) return -1;
    path_of(name, path, sizeof path, 0);
    if (!(t = bpf_slurp(path, BPF_MAX_FILE, NULL))) { W("there is no profile named \"%s\" (see burner profile list)", name); return -1; }
    if (bpf_parse(t, p, w, sizeof w)) { free(t); W("the profile file %s cannot be used: %s", path, w); return -1; }
    free(t);
    snprintf(p->file, sizeof p->file, "%s", path);
    return 0;
}

int bpf_save(bpf_profile *p, int replace, char *why, size_t n)
{
    char path[600], body[4096];
    struct stat st;
    if (!bpf_name_ok(p->name, why, n)) return -1;
    if (!pci_ok(p->pci)) { W("the profile names no card"); return -1; }
    if (!bpf_count(p)) { W("a profile must set at least one value"); return -1; }
    if (!p->srs_version[0]) snprintf(p->srs_version, sizeof p->srs_version, "%s", SRS_VERSION);
    if (!p->created[0]) {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(p->created, sizeof p->created, "%Y-%m-%dT%H:%M:%S%z", &tm);
    }
    if (bpf_format(p, body, sizeof body)) { W("the profile is too long to write"); return -1; }
    path_of(p->name, path, sizeof path, 1);
    if (!replace && !lstat(path, &st)) { W("a profile named \"%s\" exists already (choose another name, or delete or rename that one first)", p->name); return -1; }
    if (bpf_write_file(path, body, !replace)) {
        if (errno == EEXIST) W("a profile named \"%s\" exists already", p->name);
        else W("%s cannot be written (%s)", path, strerror(errno));
        return -1;
    }
    snprintf(p->file, sizeof p->file, "%s", path);
    return 0;
}

int bpf_rename(const char *old, const char *newname, char *why, size_t n)
{
    bpf_profile p;
    char a[200], b[200], op[600];
    if (bpf_load(old, &p, why, n)) return -1;
    if (!bpf_name_ok(newname, why, n)) return -1;
    bpf_slug(old, a, sizeof a);
    bpf_slug(newname, b, sizeof b);
    snprintf(op, sizeof op, "%s", p.file);
    snprintf(p.name, sizeof p.name, "%s", newname);
    if (!strcmp(a, b)) return bpf_save(&p, 1, why, n);   /* only the spelling changes: the same file */
    if (bpf_save(&p, 0, why, n)) return -1;
    if (unlink(op)) { W("the profile was copied to \"%s\", but %s could not be removed (%s)", newname, op, strerror(errno)); return -1; }
    return 0;
}

int bpf_delete(const char *name, char *why, size_t n)
{
    bpf_profile p;
    if (bpf_load(name, &p, why, n)) return -1;
    if (unlink(p.file)) { W("%s cannot be removed (%s)", p.file, strerror(errno)); return -1; }
    return 0;
}

/* ------------------------------------------------------------------ a search result -> a profile */
int bpf_from_result(const char *text, const char *name, bpf_profile *p, char *why, size_t n)
{
    char fmt[40], kind[24], test[120], fin[200], run[80], mtxt[60] = "";
    const char *v, *cb;
    int ver, i, k, secs = 0, fs = 0, step = 0, margin = 0, set = 0, want;
    blank(p);
    if (!whole_json(text)) { W("not a JSON file"); return -1; }
    if (!tj_text(tj_key(text, "format"), fmt, sizeof fmt) || strcmp(fmt, "srs-burner-result")) { W("not a search result of SRS Burner"); return -1; }
    if (!tj_num(tj_key(text, "format_version"), &ver) || ver != 1) { W("a result format this SRS does not know"); return -1; }
    if (card_read(tj_key(text, "card"), p, why, n)) return -1;
    kind[0] = 0;
    tj_text(tj_key(text, "kind"), kind, sizeof kind);
    if (!(v = tj_key(text, "values")) || *tj_ws(v) != '{') { W("the result has no values"); return -1; }
    /* ONLY the searched value. "other_values_during_search" is what the card had while the search ran - it can be a
       power limit above factory that another program set - and is never folded into a profile */
    for (i = 0; i < BPV_N; i++) {
        const char *x = tj_key(v, keys[i]);
        if (!x) continue;
        if (!tj_num(x, &k) || k < vmin[i] || k > vmax[i]) { W("the result's value %s is not a number SRS accepts", keys[i]); return -1; }
        p->v[i] = k;
        set++;
    }
    if (set != 1) { W("a result names exactly one value (the one the search found)"); return -1; }
    /* 3.0 phase 8: the ONE value must be the one its kind of search finds - undervolt: the voltage offset; overclock:
       the core clock offset; efficiency: the power limit (a record without a kind is the undervolt's). A record that
       names another value was not written by SRS's search */
    want = !strcmp(kind, "overclock") ? BPV_SCLK : !strcmp(kind, "efficiency") ? BPV_POWER : !strcmp(kind, "vram") ? BPV_MCLK :
           !kind[0] || !strcmp(kind, "undervolt") ? BPV_VO : -1;
    if (want < 0) { W("the result is of a search this SRS does not know"); return -1; }
    if (p->v[want] == BPF_NONE) {
        if (want == BPV_VO) W("the result names a value other than the voltage offset: no search of this SRS finds one");
        else W("the result names a value that its search (%s) does not find", kind);
        return -1;
    }
    if (want == BPV_VO && (p->v[BPV_VO] > 0 || p->v[BPV_VO] < -110)) {
        /* a suggestion of SRS's is never deeper than -110 mV and never above 0 (design 7.u.2): anything else was not
           written by SRS's search */
        W("the result's voltage offset %+d mV is not one SRS's search suggests (0 to -110 mV)", p->v[BPV_VO]);
        return -1;
    }
    if (want == BPV_SCLK) {
        /* an overclock suggestion is above 0, and above the suggested cap (+500 MHz) only when the record says the
           number was typed at that search's pause */
        if (p->v[BPV_SCLK] < 1 || p->v[BPV_SCLK] > 5000) { W("the result's core clock offset %+d MHz is not one SRS's search suggests", p->v[BPV_SCLK]); return -1; }
        if (p->v[BPV_SCLK] > 500 && !tj_true(tj_key(text, "past_cap_confirmed"))) {
            W("the result's core clock offset %+d MHz is above the suggested cap (+500 MHz), and the record does not say that going past the cap "
              "was confirmed at the search's pause: SRS's search does not suggest such a value", p->v[BPV_SCLK]);
            return -1;
        }
    }
    if (want == BPV_POWER) {
        /* an efficiency suggestion is BELOW the limit the card had and at or below its factory limit: SRS never suggests
           more power. The record must say both numbers (bpf_result_power_ok tests the card's own factory limit too) */
        int fac = 0, st = 0;
        if (!tj_num(tj_key(text, "factory_power_w"), &fac) || !tj_num(tj_key(text, "start_power_w"), &st) || fac < 1 || st < 1) {
            W("the result names a power limit but not the card's factory limit and the limit it had: SRS's search writes both"); return -1;
        }
        if (p->v[BPV_POWER] > fac || p->v[BPV_POWER] >= st) {
            W("the result's power limit %d W is not below the limit the card had (%d W) and at or below its factory limit (%d W): SRS never "
              "suggests more power", p->v[BPV_POWER], st, fac);
            return -1;
        }
    }
    if (want == BPV_MCLK) {
        /* 3.0 phase 9: a VRAM suggestion is a highest memory clock ABOVE the one the card had when the search began (one
           step below the step with the best bandwidth, never the start itself); the record must say that start */
        int st = 0, best = 0, step = 0;
        if (!tj_num(tj_key(text, "start_mclk_mhz"), &st) || st < 1) { W("the result names a memory clock but not the memory clock its search started from: SRS's search writes it"); return -1; }
        if (p->v[BPV_MCLK] <= st || p->v[BPV_MCLK] > 5000) {
            W("the result's memory clock %d MHz is not above the memory clock its search started from (%d MHz): SRS's search does not suggest such a value",
              p->v[BPV_MCLK], st);
            return -1;
        }
        /* 3.0 phase 9 triple check: and it is exactly one step below the step with the best bandwidth, as the search writes */
        if (!tj_num(tj_key(text, "best_mhz"), &best) || !tj_num(tj_key(tj_key(text, "checked_by"), "step"), &step) || step < 5 || step > 100 ||
            best <= st || p->v[BPV_MCLK] != best - step) {
            W("the result's memory clock %d MHz is not one step below the step with the best bandwidth it names (best_mhz %d, step %d MHz): SRS's search "
              "suggests exactly that", p->v[BPV_MCLK], best, step);
            return -1;
        }
    }
    /* 3.0 phase 8 triple check: the other values the card had during the search are NOT values of the profile, but they
       are what "checked" holds for: kept as "checked with" (and said in the note) */
    {
        const char *ov = tj_key(text, "other_values_during_search");
        if (ov && with_read(ov, p, why, n)) return -1;
    }
    if (name && name[0]) {   /* the name given is checked as given (RTM Gemini p4 G2: it was cut to 48 characters first) */
        if (!bpf_name_ok(name, why, n)) return -1;
        snprintf(p->name, sizeof p->name, "%s", name);
    } else {
        char stamp[16] = "";
        tj_text(tj_key(text, "run"), run, sizeof run);
        for (i = 0, k = 0; run[i] && k < 14; i++) if (a_digit((unsigned char)run[i])) stamp[k++] = run[i];
        stamp[k] = 0;
        for (i = 0; kind[i]; i++) if (!a_alnum((unsigned char)kind[i])) kind[i] = '-';
        if (k == 14) snprintf(p->name, sizeof p->name, "%s %.8s %.6s", kind[0] ? kind : "undervolt", stamp, stamp + 8);   /* "undervolt 20261125 101010" */
        else snprintf(p->name, sizeof p->name, "%s result", kind[0] ? kind : "undervolt");
    }
    if (!bpf_name_ok(p->name, why, n)) return -1;
    p->checked = tj_true(tj_key(text, "checked"));
    cb = tj_key(text, "checked_by");
    test[0] = fin[0] = 0;
    tj_text(tj_key(cb, "test"), test, sizeof test);
    tj_num(tj_key(cb, "seconds_per_step"), &secs);
    tj_num(tj_key(cb, "final_check_s"), &fs);
    tj_num(tj_key(cb, "step"), &step);
    tj_num(tj_key(cb, "margin"), &margin);
    tj_text(tj_key(cb, "final_check"), fin, sizeof fin);
    clean(test); clean(fin);
    if (want == BPV_POWER) {
        int keep = 0;
        if (tj_num(tj_key(text, "keeps_percent"), &keep) && keep >= 50 && keep <= 100) snprintf(mtxt, sizeof mtxt, "best work per watt keeping %d %% of the speed", keep);
        else snprintf(mtxt, sizeof mtxt, "best work per watt");
    } else if (want == BPV_MCLK) snprintf(mtxt, sizeof mtxt, "one step (%d MHz) below the best bandwidth", step);
    else snprintf(mtxt, sizeof mtxt, "%d %s margin", margin, want == BPV_SCLK ? "MHz" : "mV");
    if (p->checked && fs > 0 && test[0])
        snprintf(p->checked_by, sizeof p->checked_by, "%s, %d s per step, %s, final check %d min: %s", test, secs, mtxt,
                 (fs + 59) / 60, fin[0] ? fin : "passed");
    else {
        p->checked = 0;
        snprintf(p->checked_by, sizeof p->checked_by, "not checked (search result without a passed final check%s%s)", test[0] ? ": " : "", test);
    }
    snprintf(p->source, sizeof p->source, "search");
    if (p->with_have) {
        char wt[200];
        bpf_with_text(p, wt, sizeof wt);
        snprintf(p->note, sizeof p->note, "Checked with %s (the other values during its search; they are not part of the profile).", wt);
    }
    tj_text(tj_key(text, "srs_version"), p->srs_version, sizeof p->srs_version);
    clean(p->srs_version);
    p->created[0] = 0;
    return 0;
}

int bpf_result_power_ok(const bpf_profile *p, int factory_w, char *why, size_t n)
{
    if (p->v[BPV_POWER] == BPF_NONE) return 1;
    if (factory_w == BPF_NONE || factory_w < 1) {
        W("the result names a power limit, and SRS cannot read the factory power limit of the card it is for (the card at PCI %s is not "
          "in this PC as that model, is asleep, or does not report it), so it cannot check that the value is not above factory", p->pci);
        return 0;
    }
    if (p->v[BPV_POWER] > factory_w) {
        W("the result's power limit %d W is above the card's factory limit (%d W): SRS never suggests more power", p->v[BPV_POWER], factory_w);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ a Tux Burner profile -> a profile */
static void norm_pci(const char *in, char *out, size_t n)   /* "00000000:03:00.0" (NVML) or "0000:03:00.0" -> "0000:03:00.0" */
{
    size_t l = strlen(in);
    char t[16];
    out[0] = 0;
    if (l < 12 || l > 16) return;
    snprintf(t, sizeof t, "%s", in + l - 12);
    for (l = 0; t[l]; l++) t[l] = (char)a_lower((unsigned char)t[l]);
    if (pci_ok(t)) snprintf(out, n, "%s", t);
}

/* a number of another program's file, cut toward 0 (never rounded to a deeper undervolt or a higher clock) */
static int num0(const char *v, int *out)
{
    const char *e;
    double d = 0;
    *out = BPF_NONE;
    if (!v) return 0;
    v = tj_ws(v);
    if (*v != '-' && !a_digit((unsigned char)*v)) return 0;
    e = tj_decimal(v, &d);
    if (e == v || d > 1e9 || d < -1e9) return 0;
    *out = (int)d;
    return 1;
}

int bpf_tux_model_ok(const bpf_profile *p, unsigned vid, unsigned did, char *why, size_t n)
{
    if (!p->did) { W("it does not say which card model it was made for (no gpu_identity.pci_device_id)"); return 0; }
    if (p->did != (did & 0xffff) || (p->vid && p->vid != (vid & 0xffff))) {
        W("it was made for another card model (%s%s%sPCI id %04x:%04x; the card at that address now is %04x:%04x)", p->card_name[0] ? "\"" : "",
          p->card_name, p->card_name[0] ? "\", " : "", p->vid, p->did, vid & 0xffff, did & 0xffff);
        return 0;
    }
    return 1;
}

int bpf_tux_power(const char *text)
{
    int w;
    if (!whole_json(text) || !tj_num(tj_key(text, "power_limit_w"), &w) || w < 1 || w > 100000) return BPF_NONE;
    return w;
}

int bpf_from_tux(const char *text, bpf_profile *p, char *why, size_t n)
{
    const char *amd, *gi, *ver;
    char id[80], disp[200], tier[24], vs[120], vb[200], pci[40];
    int k, pw;
    size_t i, o;
    blank(p);
    if (!whole_json(text) || *tj_ws(text) != '{') { W("not a JSON file"); return -1; }
    if (!tj_key(text, "profile_id") && !tj_key(text, "profile_source")) { W("not a Tux Burner profile"); return -1; }
    amd = tj_key(text, "amd");
    if (!amd || *tj_ws(amd) != '{') {
        W(tj_key(text, "points") || tj_key(text, "plan") ? "an NVIDIA voltage/clock curve profile: SRS cannot import those yet"
                                                       : "a profile without AMD values");
        return 1;
    }
    if (!num0(tj_key(amd, "voltage_offset_mv"), &k) || k < vmin[BPV_VO] || k > vmax[BPV_VO]) { W("its AMD voltage offset is missing or not a number"); return 1; }
    if (k > 0) { W("its voltage offset is positive (%+d mV, a raised voltage): SRS only lowers the voltage", k); return 1; }
    p->v[BPV_VO] = k;
    if (num0(tj_key(amd, "sclk_offset_mhz"), &k) && k != 0) {
        if (k < vmin[BPV_SCLK] || k > vmax[BPV_SCLK]) { W("its core clock offset is not a number SRS accepts"); return 1; }
        p->v[BPV_SCLK] = k;
    }
    if (num0(tj_key(amd, "mclk_max_mhz"), &k)) {
        if (k < vmin[BPV_MCLK] || k > vmax[BPV_MCLK]) { W("its memory clock is not a number SRS accepts"); return 1; }
        p->v[BPV_MCLK] = k;
    }
    gi = tj_key(text, "gpu_identity");
    pci[0] = 0;
    tj_text(tj_key(gi, "pci_bus_id"), pci, sizeof pci);
    norm_pci(pci, p->pci, sizeof p->pci);
    tj_text(tj_key(gi, "name"), p->card_name, sizeof p->card_name);
    clean(p->card_name);
    {   /* the card model the profile was made for: "0x75501002" (device and vendor id in one, as NVML gives it and Tux
           Burner writes it) or "0x7550" (the device id alone). 0 = the file does not say */
        char ds[24], *e;
        const char *dv = tj_key(gi, "pci_device_id");
        unsigned long u = 0;
        int di;
        ds[0] = 0;
        p->vid = p->did = 0;
        if (dv && tj_text(dv, ds, sizeof ds) && ds[0]) {
            errno = 0;
            u = strtoul(ds, &e, 16);
            if (errno || *e || e == ds) u = 0;
        } else if (dv && tj_num(dv, &di) && di > 0) u = (unsigned long)di;
        if (u > 0xffff && u <= 0xffffffffUL) { p->did = (unsigned)(u >> 16); p->vid = (unsigned)(u & 0xffff); }
        else if (u && u <= 0xffff) p->did = (unsigned)u;
    }
    id[0] = disp[0] = tier[0] = vs[0] = vb[0] = 0;
    tj_text(tj_key(text, "profile_id"), id, sizeof id);
    tj_text(tj_key(text, "display_name"), disp, sizeof disp);
    tj_text(tj_key(text, "profile_tier"), tier, sizeof tier);
    tj_text(tj_key(text, "verification_status"), vs, sizeof vs);
    ver = tj_key(text, "verification");
    tj_text(tj_key(ver, "verified_by"), vb, sizeof vb);
    clean(id); clean(disp); clean(vs); clean(vb);
    p->tier = bpf_tier_parse(tier);
    if (p->tier < 0) p->tier = BPT_NONE;
    /* the SRS name: "tb " and Tux Burner's profile id, only the characters an SRS name may have */
    o = (size_t)snprintf(p->name, sizeof p->name, "tb ");
    for (i = 0; id[i] && o < BPF_NAME_MAX; i++) p->name[o++] = name_char((unsigned char)id[i]) ? id[i] : '-';
    p->name[o] = 0;
    while (o > 3 && p->name[o - 1] == ' ') p->name[--o] = 0;
    if (o == 3) snprintf(p->name, sizeof p->name, "tb profile");
    p->checked = 0;   /* SRS did not check it: never "checked", whatever Tux Burner says (so it cannot become a start-up profile) */
    snprintf(p->checked_by, sizeof p->checked_by, "not checked by SRS (imported from Tux Burner%s%s)", vs[0] || vb[0] ? ", which says: " : "",
             vb[0] ? vb : vs);
    snprintf(p->source, sizeof p->source, "tux-burner");
    pw = bpf_tux_power(text);
    if (pw != BPF_NONE)
        snprintf(p->note, sizeof p->note, "Tux Burner's name: %.150s; it also set the power limit to %d W (not taken over: set it yourself "
                 "in Try a setting)", disp[0] ? disp : id, pw);
    else snprintf(p->note, sizeof p->note, "Tux Burner's name: %.150s", disp[0] ? disp : id);
    return 0;
}

/* ------------------------------------------------------------------ LACT */
static void unq(char *s)
{
    size_t l;
    while (*s == ' ') memmove(s, s + 1, strlen(s));
    l = strlen(s);
    while (l && (s[l - 1] == ' ' || s[l - 1] == '\r')) s[--l] = 0;
    if (l >= 2 && ((s[0] == '\'' && s[l - 1] == '\'') || (s[0] == '"' && s[l - 1] == '"'))) { memmove(s, s + 1, l - 2); s[l - 2] = 0; }
}

/* the key of a "key: value" / "key:" line at indentation ind (NULL = none) */
static int line_key(const char *line, int *ind, char *k, size_t kn, const char **val)
{
    const char *c;
    int in = 0;
    while (line[in] == ' ') in++;
    if (!line[in] || line[in] == '#' || line[in] == '-') return 0;
    if (line[in] == '\'' || line[in] == '"') {
        const char *q = strchr(line + in + 1, line[in]);
        c = q ? strchr(q, ':') : NULL;
    } else {
        c = line + in;
        while ((c = strchr(c, ':')) && c[1] && c[1] != ' ') c++;
    }
    if (!c) return 0;
    snprintf(k, kn, "%.*s", (int)(c - line - in < (long)kn - 1 ? c - line - in : (long)kn - 1), line + in);
    unq(k);
    *ind = in;
    *val = c + 1;
    return 1;
}

int bpf_lact_has(const char *yaml, const char *name, const char *want, char *gpu_key, size_t kn, int *other)
{
    const char *p = yaml, *wa = want ? strrchr(want, '-') : NULL;   /* (wa: the PCI address part of the wanted key) */
    int top = -1, sub = -1, seen = 0, has = 0;   /* top: 1 = in "profiles:", 2 = in "gpus:"; sub: the indentation of their keys */
    if (gpu_key && kn) gpu_key[0] = 0;
    if (other) *other = 0;
    if (!yaml) return -1;
    /* LACT writes plain block-style YAML with Unix line ends. Anything else (Windows line ends, tabs, several documents,
       flow-style "profiles: {Game: ...}", complex keys, escapes in a quoted key, anchors) is YAML this small reader could
       misread, so it says "cannot tell" and the caller writes nothing */
    if (strchr(yaml, '\r')) return -1;
    while (*p) {
        size_t l = strcspn(p, "\n");
        char line[600], key[200];
        const char *val;
        int in = 0;
        if (l >= sizeof line - 1) return -1;
        memcpy(line, p, l);
        line[l] = 0;
        p += l + (p[l] == '\n');
        while (line[in] == ' ') in++;
        if (line[in] == '\t') return -1;
        if (!in && (!strncmp(line, "---", 3) || !strncmp(line, "...", 3) || line[0] == '%')) return -1;
        if (line[in] == '?' || (line[in] == '"' && strchr(line, '\\'))) return -1;
        if (!line_key(line, &in, key, sizeof key, &val)) continue;
        if (in == 0) {
            char v[64];
            snprintf(v, sizeof v, "%s", val);
            unq(v);
            top = !strcmp(key, "profiles") ? 1 : !strcmp(key, "gpus") ? 2 : 0;
            sub = -1;
            if (top) seen = 1;
            if (top && v[0] && v[0] != '#' && strcmp(v, "{}") && strcmp(v, "null") && strcmp(v, "~")) return -1;   /* flow style, an alias, ... */
            continue;
        }
        if (top <= 0) continue;
        if (sub < 0) sub = in;
        if (in < sub) return -1;   /* the indentation goes back to a level SRS did not see open */
        if (in != sub) continue;
        if (key[0] == '&' || key[0] == '*' || key[0] == '!' || !strcmp(key, "<<") || strlen(key) >= sizeof key - 1) return -1;
        if (top == 1 && name && !strcmp(key, name)) has = 1;
        if (top == 2 && want && want[0]) {
            /* RTM review L74: only the key of THIS card (its four ids and its address, any case). LACT never removes an
               entry: a key with the same address but other ids is an earlier card in that slot - never taken, only noted */
            const char *ka = strrchr(key, '-');
            if (!a_casecmp(key, want)) { if (gpu_key && kn) snprintf(gpu_key, kn, "%s", key); }
            else if (ka && wa && !a_casecmp(ka, wa) && other) *other = 1;
        }
    }
    if (!seen && !strstr(yaml, "daemon:")) return -1;
    return has;
}

int bpf_lact_fan_block(const char *yaml, const char *want, char *out, size_t n)
{
    static const char *const fan_keys[] = { "fan_control_enabled", "fan_control_settings", "pmfw_options", NULL };
    const char *p = yaml;
    int top = -1, sub = -1, card = -1, child = -1, copy = 0, copied = 0;
    size_t l = 0;
    if (n) out[0] = 0;
    if (!yaml || !want || !want[0] || n < 2) return -1;
    if (bpf_lact_has(yaml, NULL, NULL, NULL, 0, NULL) < 0) return -1;   /* (YAML this small reader could misread: nothing copied) */
    while (*p) {
        size_t ll = strcspn(p, "\n");
        char line[600], key[200];
        const char *val;
        int in = 0;
        if (ll >= sizeof line - 1) return -1;
        memcpy(line, p, ll);
        line[ll] = 0;
        p += ll + (p[ll] == '\n');
        while (line[in] == ' ') in++;
        if (!line[in] || line[in] == '#') continue;
        if (card >= 0) {   /* inside this card's entry of the main "gpus:" */
            if (in <= card) break;   /* its entry ended */
            if (child < 0) child = in;
            if (in < child) return -1;
            if (in == child && line[in] != '-') {
                int k;
                if (!line_key(line, &in, key, sizeof key, &val)) return -1;
                for (copy = 0, k = 0; fan_keys[k]; k++) if (!strcmp(key, fan_keys[k])) copy = 1;
            }
            if (copy) {   /* exactly as found, at the entry's indentation in the new file (8 spaces) */
                int w = snprintf(out + l, n - l, "        %s\n", line + child);
                if (w < 0 || (size_t)w >= n - l) return -1;
                l += (size_t)w;
                copied = 1;
            }
            continue;
        }
        if (!line_key(line, &in, key, sizeof key, &val)) continue;
        if (in == 0) { top = !strcmp(key, "gpus") ? 2 : 0; sub = -1; continue; }
        if (top != 2) continue;
        if (sub < 0) sub = in;
        if (in == sub && !a_casecmp(key, want)) card = in;
    }
    if (!copied) out[0] = 0;
    return copied;
}

void bpf_lact_key(const bpf_profile *p, char *b, size_t n)
{
    snprintf(b, n, "%04X:%04X-%04X:%04X-%s", p->vid & 0xffff, p->did & 0xffff, p->svid & 0xffff, p->sdid & 0xffff, p->pci);
}

int bpf_lact_name_ok(const char *name)
{
    size_t l = name ? strlen(name) : 0;
    return l >= 1 && l <= 64 && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == l && name[0] != '.' && name[0] != '-';
}

void bpf_lact_default_name(const bpf_profile *p, const char *yyyymmdd, char *b, size_t n)
{
    char s[BPF_NAME_MAX + 8];
    size_t i;
    bpf_slug(p->name, s, sizeof s);
    for (i = 0; s[i]; i++) if (!a_alnum((unsigned char)s[i]) && s[i] != '-' && s[i] != '_') s[i] = '-';
    snprintf(b, n, "srs-%.40s-%s", s, yyyymmdd);
}

int bpf_lact_fragment(const bpf_profile *p, const char *lact_name, const char *gpu_key, const char *fan, const char *when, char *out, size_t n)
{
    size_t l;
    char vals[300], chk[700];
    if (!bpf_count(p) || !bpf_lact_name_ok(lact_name) || !gpu_key || !gpu_key[0] || strpbrk(gpu_key, "'\"\n\r#")) return -1;
    bpf_values_text(p, vals, sizeof vals);
    bpf_checked_text(p, chk, sizeof chk);   /* (RTM review M21: never an unqualified pass - only with what it was checked with) */
    l = (size_t)snprintf(out, n,
        "# A LACT profile made by SRS (SRS Burner, \"Save for LACT\") on %s.\n"
        "# SRS profile \"%s\", card at PCI %s:\n"
        "#   %s\n"
        "# Passed SRS's final check: %s\n"
        "#\n"
        "# SRS did NOT change LACT's settings file and did not restart LACT. To use these values:\n"
        "#   1. keep a copy of /etc/lact/config.yaml;\n"
        "#   2. as the administrator, add the profile below to it, under \"profiles:\";\n"
        "#   3. choose the profile \"%s\" in LACT.\n"
        "# Not yet tried with a real LACT: keep the copy, and if LACT does not start or does not\n"
        "# show the profile, put the copy back.\n"
        "# Only the values named here are set. While this profile is chosen LACT uses ONLY these\n"
        "# values for this card (in LACT 0.10.1 a profile's \"gpus:\" replaces the main one; not yet\n"
        "# tried with a real LACT): the power limit and other values of LACT's main settings or of\n"
        "# another LACT profile are NOT taken over - add them to this entry yourself if you want them.\n"
        "%s"
        "# When this file was made, SRS tested these values against this card's ranges and SRS's own limits\n"
        "# (no undervolt below the floor, no raised voltage, no power limit above factory, no clock\n"
        "# offset above the suggested limit). They can still make the card unstable or let it run\n"
        "# hotter: at your own risk (the warnings of SRS Burner apply).\n"
        "profiles:\n"
        "  '%s':\n"
        "    gpus:\n"
        "      %s:\n",
        when, p->name, p->pci, vals, chk, lact_name,
        fan && fan[0] ?
        "# The fan settings (fan_control_enabled, fan_control_settings, pmfw_options) are copied\n"
        "# unchanged from LACT's main settings for this card, so choosing this profile keeps the fan\n"
        "# as it is now. SRS did not change or check them.\n" :
        "# LACT's main settings have no fan settings for this card, so this entry has none: while\n"
        "# it is chosen LACT does not control the fan (fan_control_enabled is false when left out)\n"
        "# and the card's own automatic fan curve runs.\n",
        lact_name, gpu_key);
    if (l < n && fan && fan[0]) l += (size_t)snprintf(out + l, n - l, "%s", fan);   /* (the owner's decision of 2026-11-28) */
    if (l >= n) return -1;
    if (p->v[BPV_POWER] != BPF_NONE) l += (size_t)snprintf(out + l, n - l, "        power_cap: %d.0\n", p->v[BPV_POWER]);
    if (l < n && p->v[BPV_MCLK] != BPF_NONE) l += (size_t)snprintf(out + l, n - l, "        max_memory_clock: %d\n", p->v[BPV_MCLK]);
    if (l < n && p->v[BPV_SCLK] != BPF_NONE) l += (size_t)snprintf(out + l, n - l, "        gpu_clock_offsets:\n          0: %d\n", p->v[BPV_SCLK]);
    if (l < n && p->v[BPV_VO] != BPF_NONE) l += (size_t)snprintf(out + l, n - l, "        voltage_offset: %d\n", p->v[BPV_VO]);
    return l < n ? 0 : -1;
}

/* ------------------------------------------------------------------ the start-up profile's autostart entry */
const char *bpf_autostart_path(char *b, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/autostart/srs-burner-startup.desktop", x);
    else snprintf(b, n, "%s/.config/autostart/srs-burner-startup.desktop", h && *h ? h : ".");
    return b;
}

int bpf_autostart_exists(void)
{
    char p[600];
    struct stat st;
    return !lstat(bpf_autostart_path(p, sizeof p), &st);
}

int bpf_autostart_remove(void)
{
    char p[600];
    if (unlink(bpf_autostart_path(p, sizeof p)) && errno != ENOENT) return -1;
    return 0;
}

int bpf_autostart_write(const char *exe, int delay_s, char *why, size_t n)
{
    char p[600], d[600], prog[600], body[2000], *sl;
    size_t l;
    struct stat st;
    if (!exe || exe[0] != '/') { W("SRS could not find its own program file"); return -1; }
    if ((getenv("APPIMAGE") && *getenv("APPIMAGE")) || !strncmp(exe, "/tmp/.mount_", 12)) {
        /* an AppImage runs from a temporary mount that is gone after a restart: the entry would point nowhere */
        W("SRS runs as an AppImage, whose program file is only there while it runs; the start-up profile needs SRS installed "
          "as a package");
        return -1;
    }
    snprintf(prog, sizeof prog, "%s", exe);
    l = strlen(prog);
    if (l >= 8 && !strcmp(prog + l - 8, "/srs-gui")) {   /* the window: its command-line twin beside it, if there */
        snprintf(prog + l - 7, sizeof prog - (l - 7), "sysreport-search");
        if (access(prog, X_OK)) snprintf(prog, sizeof prog, "%s", exe);
    }
    if (strspn(prog, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._-+") != strlen(prog)) {
        W("the program's path (%s) holds characters an autostart entry cannot carry safely", prog);
        return -1;
    }
    if (delay_s < 0 || delay_s > 600) delay_s = 30;
    snprintf(body, sizeof body,
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=SRS Burner start-up profile\n"
             "Comment=Asks SRS's GPU service to apply your start-up GPU profile once, after the desktop is up. Turn it off with: "
             "sysreport-search burner startup off (or the Profiles page of the SRS Burner tab)\n"
             "Exec=%s burner startup run --delay %d\n"
             "Terminal=false\n"
             "NoDisplay=true\n"
             "X-KDE-autostart-phase=2\n"
             "X-SRS-Burner-Startup=1\n", prog, delay_s);
    bpf_autostart_path(p, sizeof p);
    snprintf(d, sizeof d, "%s", p);
    if ((sl = strrchr(d, '/'))) { *sl = 0; mkdirs(d); }
    if (!lstat(p, &st) && !S_ISREG(st.st_mode)) { W("%s is there but not a plain file", p); return -1; }
    if (bpf_write_file(p, body, 0)) { W("%s cannot be written (%s)", p, strerror(errno)); return -1; }
    return 0;
}

/* ------------------------------------------------------------------ importing from Tux Burner, shared by the CLI and the window */
static int cmp_item(const void *a, const void *b) { return strcmp(((const bpf_tux_item *)a)->file, ((const bpf_tux_item *)b)->file); }
static int cmp_fname(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int tux_more;

int bpf_tux_more(void) { return tux_more; }

int bpf_tux_scan(const char *dir, bpf_tux_item *out, int max)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char **names = NULL;
    size_t nn = 0, cap = 0, i;
    int k = 0;
    tux_more = 0;
    if (!d) return -1;
    /* RTM review L76: every name first, sorted, then the first max of them - which files are left out is not readdir's
       order, and how many is said (bpf_tux_more) */
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || e->d_name[0] == '.' || strcmp(e->d_name + l - 5, ".json") || l >= sizeof out->file) continue;
        if (nn == cap) {
            char **g = realloc(names, (cap = cap ? cap * 2 : 64) * sizeof *names);
            if (!g) break;
            names = g;
        }
        if (!(names[nn] = strdup(e->d_name))) break;
        nn++;
    }
    closedir(d);
    if (nn) qsort(names, nn, sizeof *names, cmp_fname);
    for (i = 0; i < nn; i++) {
        char path[1200], *t;
        bpf_tux_item *it = &out[k];
        if (k >= max) { tux_more++; free(names[i]); continue; }
        memset(it, 0, sizeof *it);
        snprintf(it->file, sizeof it->file, "%s", names[i]);
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        free(names[i]);
        k++;
        if (!(t = bpf_slurp(path, BPF_MAX_FILE, NULL))) { snprintf(it->why, sizeof it->why, "cannot be read"); continue; }
        it->ok = bpf_from_tux(t, &it->p, it->why, sizeof it->why) == 0;
        free(t);
        if (it->ok) snprintf(it->p.origin, sizeof it->p.origin, "%s", path);
    }
    free(names);
    qsort(out, (size_t)k, sizeof *out, cmp_item);
    return k;
}

int bpf_unique_name(bpf_profile *p, const bpf_profile *batch, int nb, char *had, size_t hn)
{
    char base[BPF_NAME_MAX + 1], w[200];
    bpf_profile q;
    int s, j;
    if (had && hn) had[0] = 0;
    snprintf(base, sizeof base, "%.44s", p->name);
    for (s = 1; s < 10; s++) {
        int clash = 0;
        if (s > 1) snprintf(p->name, sizeof p->name, "%s %d", base, s);
        if (!bpf_load(p->name, &q, w, sizeof w)) {
            if (p->origin[0] && !strcmp(q.origin, p->origin)) { if (had && hn) snprintf(had, hn, "%s", q.name); return 1; }
            clash = 1;
        }
        for (j = 0; j < nb; j++) {
            char a[BPF_NAME_MAX + 8], b[BPF_NAME_MAX + 8];
            bpf_slug(batch[j].name, a, sizeof a);
            bpf_slug(p->name, b, sizeof b);
            if (!strcmp(a, b)) clash = 1;
        }
        if (!clash) return 0;
    }
    return -1;
}

const char *bpf_startup_warning(void)
{
    return "Use a profile at start-up - read this first\n"
           "\n"
           "SRS's GPU service will apply this profile to your graphics card after every start of the PC: once, after you have "
           "logged in and the desktop is up (SRS asks for it from your desktop session), not while the PC starts.\n"
           "\n"
           "What can go wrong: if these values are not stable on your card, the screen can freeze, programs and games can "
           "crash, the PC can restart, unsaved work can be lost, and results can be silently wrong - and that again after "
           "the next start. A card that runs outside its factory settings can run hotter, and changing its voltage can lead to "
           "overheating or damage of the graphics card or its power cables.\n"
           "\n"
           "Warranty: the maker of your card may refuse warranty for damage caused by settings outside its factory values. "
           "This is your decision and your responsibility.\n"
           "\n"
           "What protects you: only a profile marked as checked can be chosen (it passed SRS's final check; SRS cannot tell "
           "whether a profile file of yours was edited afterwards), and none past a rated limit (no power limit above factory, "
           "no clock offset above the suggested cap, no undervolt deeper than -110 mV). It is skipped while LACT runs or is set "
           "to start. If the PC went down without shutting down after SRS had changed the card, it is SKIPPED once, in the next "
           "start, and stays on: the start after that applies it again if the one before shut down cleanly (so a profile that "
           "freezes the PC after every apply freezes it every second start until you turn it off). It is TURNED OFF by itself "
           "if the kernel reports a reset of the graphics card after it was applied, if an earlier start-up apply never "
           "finished, or if it fails or is refused; then nothing is applied until you turn it on again.\n"
           "\n"
           "How to undo: sysreport-search burner startup off, or Stop using at start-up on the Profiles page: the service "
           "forgets it and the autostart entry is removed. That does not change the card: to get the card back at once, use "
           "Go back to factory settings (sysreport-search burner restore stock) or restart the PC. If the PC froze and you "
           "had to hold the power button or press reset, the start-up profile is skipped at the next start (only that one). If you could still "
           "shut down or restart normally (also with a short press of the power button), it is STILL ON: turn it off before "
           "you log in to the desktop - from a text console (Ctrl+Alt+F3, log in, run sysreport-search burner startup off) - "
           "or remove ~/.config/autostart/srs-burner-startup.desktop. With automatic login you have only the delay after "
           "login (about 30 s) to do that. The card always starts at its factory settings (or LACT's) until the profile is "
           "applied, a short while after login.";
}
