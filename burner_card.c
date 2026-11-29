/* burner_card.c - read a graphics card's tuning state from the kernel's files (see burner_card.h). READ ONLY: every
 * file is opened O_RDONLY; there is no write, no program start, no network.
 *
 * Moved here from gpu_tune.c (SRS 2.6) in 3.0 so that the window and srs-burnerd share one reader.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner_card.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* a small file, whole (malloc), NUL-terminated; NULL = missing or unreadable (*err = errno) */
static char *bc_slurp(const char *path, size_t max, int *err)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    char *b;
    size_t n = 0;
    ssize_t r;
    if (err) *err = 0;
    if (fd < 0) { if (err) *err = errno; return NULL; }
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (n < max && (r = read(fd, b + n, max - n)) > 0) n += (size_t)r;
    close(fd);
    b[n] = 0;
    return b;
}

static int bc_line(const char *path, char *out, size_t n)
{
    char *b = bc_slurp(path, 255, NULL);
    out[0] = 0;
    if (!b) return 0;
    b[strcspn(b, "\n")] = 0;
    snprintf(out, n, "%s", b);
    free(b);
    return 1;
}

/* long long: on the i686 image long is 32 bits, and a clock in Hz (freq1_input) or a power in microwatts passes 2^31 */
static int bc_long(const char *path, long long *v)
{
    char b[64], *e;
    if (!bc_line(path, b, sizeof b) || !b[0]) return 0;
    errno = 0;
    *v = strtoll(b, &e, 0);
    return !errno && e != b;
}

int bc_pci_ok(const char *s)
{
    static const char shape[] = "hhhh:hh:hh.h";
    size_t i;
    if (!s || strlen(s) != sizeof shape - 1) return 0;
    for (i = 0; shape[i]; i++)
        if (shape[i] == 'h' ? !isxdigit((unsigned char)s[i]) : s[i] != shape[i]) return 0;
    return 1;
}

static int num_after(const char *s, int *out)   /* "  -110mV" / "1: 1375MHz" -> the number before the unit */
{
    char *e;
    long v;
    while (*s == ' ' || *s == '\t') s++;
    v = strtol(s, &e, 10);
    if (e == s || v > 1000000 || v < -1000000) return 0;
    *out = (int)v;
    return 1;
}

/* amdgpu's OverDrive table.
   RDNA 4:  OD_SCLK_OFFSET: / 300Mhz        OD_MCLK: / 0: 676Mhz / 1: 1375MHz       OD_VDDGFX_OFFSET: / -110mV
            OD_RANGE: / SCLK_OFFSET: -500Mhz 1000Mhz / MCLK: 97Mhz 1500Mhz / VDDGFX_OFFSET: -200mv 0mv
   RDNA 3:  OD_SCLK: / 0: 500Mhz / 1: 2900Mhz (lowest and highest core clock, no offset)   OD_MCLK: ...
            OD_VDDGFX_OFFSET: / 0mV         OD_RANGE: / SCLK: 500Mhz 5000Mhz / MCLK: ... / VDDGFX_OFFSET: -450mv 0mv
   Older cards list voltage points (OD_VDDC_CURVE:) and have no voltage offset: recognised, not handled yet. */
void bc_od_parse(bc_card *g, const char *text)
{
    char sec[32] = "", line[160];
    const char *p = text;
    int newer = 0, older = 0;
    while (*p) {
        size_t n = strcspn(p, "\n");
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
        p += n + (p[n] == '\n');
        if (!strncmp(line, "OD_", 3) && strchr(line, ':') && !strchr(line, ' ')) {
            snprintf(sec, sizeof sec, "%.*s", (int)strcspn(line, ":"), line);
            if (!strcmp(sec, "OD_SCLK") || !strcmp(sec, "OD_VDDC_CURVE")) older = 1;
            continue;
        }
        if (!strcmp(sec, "OD_SCLK")) {
            if (!strncmp(line, "1:", 2)) num_after(line + 2, &g->sclk_max_mhz);
            else if (!strncmp(line, "0:", 2)) num_after(line + 2, &g->sclk_min_mhz);
        }
        else if (!strcmp(sec, "OD_SCLK_OFFSET")) { if (num_after(line, &g->sclk_off_mhz)) newer = 1; }
        else if (!strcmp(sec, "OD_VDDGFX_OFFSET")) { if (num_after(line, &g->vo_mv)) newer = 1; }
        else if (!strcmp(sec, "OD_MCLK")) {
            if (!strncmp(line, "1:", 2)) num_after(line + 2, &g->mclk_max_mhz);
            else if (!strncmp(line, "0:", 2)) num_after(line + 2, &g->mclk_min_mhz);
        }
        else if (!strcmp(sec, "OD_RANGE")) {
            int *r = !strncmp(line, "SCLK_OFFSET:", 12) ? g->r_sclk : !strncmp(line, "MCLK:", 5) ? g->r_mclk : !strncmp(line, "VDDGFX_OFFSET:", 14) ? g->r_vo :
                     !strncmp(line, "SCLK:", 5) ? g->r_sclk_abs : NULL;
            const char *q = strchr(line, ':');
            char *e;
            if (r && q) {
                long a = strtol(q + 1, &e, 10), b;
                if (e != q + 1 && a > -1000000 && a < 1000000) {
                    while (*e && !isspace((unsigned char)*e)) e++;   /* the unit */
                    q = e;
                    b = strtol(q, &e, 10);
                    if (e != q && b > -1000000 && b < 1000000) { r[0] = (int)a; r[1] = (int)b; }
                }
            }
        }
    }
    g->od = newer ? BC_OD_OFFSETS : older ? BC_OD_OLDER : BC_OD_NONE;   /* an offset = a table SRS reads; only points = the older kind */
    if (g->od != BC_OD_OFFSETS) g->sclk_max_mhz = g->sclk_min_mhz = g->r_sclk_abs[0] = g->r_sclk_abs[1] = BC_NONE;
}

/* microwatts to whole watts. how: 0 = nearest (the limit now), -1 = down (the highest and the factory limit), +1 = up (the
   lowest): a limit SRS shows or checks against is never wider than the driver's (3.0 RTM final fixes, triage #13; amdgpu
   prints whole watts, so only an odd driver or a made-up file has a fraction; the NVIDIA reader rounds the same way) */
static int uw_round(long long v, int how)
{
    long long w = how < 0 ? v / 1000000 : how > 0 ? (v + 999999) / 1000000 : (v + 500000) / 1000000;
    return w <= 1000000 ? (int)w : BC_NONE;
}
static int uw_to_w(const char *path, int how)
{
    long long v;
    if (!bc_long(path, &v) || v < 0 || v > 4000000000000LL) return BC_NONE;
    return uw_round(v, how);
}

/* the card's hwmon folder ("" = none); name (may be NULL) gets its last part, such as hwmon4 */
static void hwmon_dir(const char *dev, char *dir, size_t n, char *name, size_t nn)
{
    char p[460];
    DIR *d;
    struct dirent *e;
    dir[0] = 0;
    if (name) name[0] = 0;
    snprintf(p, sizeof p, "%s/hwmon", dev);
    if (!(d = opendir(p))) return;
    while ((e = readdir(d)))
        if (!strncmp(e->d_name, "hwmon", 5) && strlen(e->d_name) < 20 && !strchr(e->d_name, '/')) {
            snprintf(dir, n, "%s/%.60s", p, e->d_name);
            if (name) snprintf(name, nn, "%s", e->d_name);
            break;
        }
    closedir(d);
}

static void read_live(bc_card *g, const char *hw)
{
    char p[600], lb[32];
    long long v;
    int i;
    g->edge_c = g->junction_c = g->power_w = g->clock_mhz = g->vddgfx_mv = g->fan_rpm = -1;
    if (!hw[0]) return;
#define HW(f) (snprintf(p, sizeof p, "%s/%s", hw, f), p)
    for (i = 1; i <= 4; i++) {
        char f[24];
        snprintf(f, sizeof f, "temp%d_label", i);
        if (!bc_line(HW(f), lb, sizeof lb)) continue;
        snprintf(f, sizeof f, "temp%d_input", i);
        if (!bc_long(HW(f), &v)) continue;
        if (!strcmp(lb, "edge")) g->edge_c = (double)v / 1000.0;
        else if (!strcmp(lb, "junction")) g->junction_c = (double)v / 1000.0;
    }
    if (bc_long(HW("power1_average"), &v) || bc_long(HW("power1_input"), &v)) g->power_w = (double)v / 1e6;
    if (bc_long(HW("freq1_input"), &v)) g->clock_mhz = (double)v / 1e6;
    if (bc_long(HW("in0_input"), &v)) g->vddgfx_mv = (double)v;
    if (bc_long(HW("fan1_input"), &v)) g->fan_rpm = (double)v;
#undef HW
}

static void hwmon_read(bc_card *g, const char *dev)
{
    char dir[520], p[600];
    hwmon_dir(dev, dir, sizeof dir, g->hwmon, sizeof g->hwmon);
    read_live(g, dir);
    if (!dir[0]) return;
    snprintf(p, sizeof p, "%s/power1_cap", dir);         g->cap_w = uw_to_w(p, 0);
    {
        long long v;
        if (g->cap_w != BC_NONE && bc_long(p, &v)) g->cap_uw = v;
    }
    snprintf(p, sizeof p, "%s/power1_cap_min", dir);     g->cap_min_w = uw_to_w(p, 1);
    snprintf(p, sizeof p, "%s/power1_cap_max", dir);     g->cap_max_w = uw_to_w(p, -1);
    snprintf(p, sizeof p, "%s/power1_cap_default", dir); g->cap_default_w = uw_to_w(p, -1);
}

static int card_cmp(const void *a, const void *b) { return atoi((const char *)a + 4) - atoi((const char *)b + 4); }

static void devdir(const char *root, const char *card, char *out, size_t n) { snprintf(out, n, "%s/sys/class/drm/%s/device", root, card); }

/* the reader's "asleep" (reading the card then would wake it, or race the kernel's own power-down). 3.0 triple check: it
   fails closed like the writer (bc_dirs_asleep) - only "active", and "unsupported" (no runtime power management: it
   cannot sleep), count as awake; "suspended", "suspending", "resuming", "error", any other word and a file that cannot
   be read count as asleep. A device without the file at all (ENOENT) has no runtime power management: awake */
static int is_asleep(const char *dev)
{
    char p[460], *b;
    int err = 0, a;
    snprintf(p, sizeof p, "%s/power/runtime_status", dev);
    if (!(b = bc_slurp(p, 63, &err))) return err != ENOENT;
    b[strcspn(b, "\n")] = 0;
    a = strcmp(b, "active") && strcmp(b, "unsupported");
    free(b);
    return a;
}

static int cards_scan(const char *root, bc_card *out, int max, int wake, int deep, const char *wake_pci);
int bc_cards(const char *root, bc_card *out, int max, int wake) { return cards_scan(root, out, max, wake, 1, NULL); }
int bc_cards_wake(const char *root, bc_card *out, int max, int wake, const char *wake_pci) { return cards_scan(root, out, max, wake, 1, wake_pci); }
int bc_cards_ids(const char *root, bc_card *out, int max) { return cards_scan(root, out, max, 0, 0, NULL); }
int bc_card_asleep(const char *root, const char *card)
{
    char dev[400];
    if (!card || !card[0] || strchr(card, '/') || strstr(card, "..")) return 1;
    devdir(root ? root : "", card, dev, sizeof dev);
    return is_asleep(dev);
}

/* 3.0 phase 10 triple check: one card by its PCI address, its ids and sleep state only - no sensor, no OverDrive table,
   nothing of any other card beyond its ids (the live strip reads the selected card alone; its sensors with bc_live) */
int bc_find_card(const char *root, const char *pci, bc_card *out)
{
    bc_card cards[BC_MAXGPU];
    int n = cards_scan(root, cards, BC_MAXGPU, 0, 0, NULL), i;
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, pci)) { *out = cards[i]; return 0; }
    return -1;
}

/* the Big Top's rule (gpu_top.c can_sleep): the kernel may put the card to sleep - its power/control says "auto" - and no
   screen is connected to it. 1 = it can sleep; ms (may be NULL) = its autosuspend delay (power/autosuspend_delay_ms;
   5000 when not given, 100 .. 60000) */
int bc_can_sleep(const char *root, const bc_card *c, int *ms)
{
    char dev[400], p[700], b[32];
    DIR *d;
    struct dirent *e;
    long long v;
    int connected = 0;
    if (ms) *ms = 5000;
    devdir(root, c->card, dev, sizeof dev);
    snprintf(p, sizeof p, "%s/power/control", dev);
    if (!bc_line(p, b, sizeof b) || strcmp(b, "auto")) return 0;
    snprintf(p, sizeof p, "%s/power/autosuspend_delay_ms", dev);
    if (ms && bc_long(p, &v) && v >= 100 && v <= 60000) *ms = (int)v;
    snprintf(p, sizeof p, "%s/sys/class/drm", root);
    if (!(d = opendir(p))) return 1;
    while (!connected && (e = readdir(d))) {
        size_t l = strlen(c->card);
        if (strncmp(e->d_name, c->card, l) || e->d_name[l] != '-' || strlen(e->d_name) > 60) continue;   /* card0-DP-1 */
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/status", root, e->d_name);
        if (bc_line(p, b, sizeof b) && !strcmp(b, "connected")) connected = 1;
    }
    closedir(d);
    return !connected;
}

static int cards_scan(const char *root, bc_card *out, int max, int wake, int deep, const char *wake_pci)
{
    char dir[300], names[32][16], p[520], dev[400];
    DIR *d;
    struct dirent *e;
    int n = 0, i, got = 0;
    snprintf(dir, sizeof dir, "%s/sys/class/drm", root);
    if (!(d = opendir(dir))) return 0;
    while ((e = readdir(d)) && n < 32) {
        const char *s = e->d_name + 4;
        if (strncmp(e->d_name, "card", 4) || !*s || strlen(e->d_name) > 9) continue;
        while (isdigit((unsigned char)*s)) s++;
        if (*s) continue;   /* card0-DP-1 is a connector, not a card */
        snprintf(names[n++], sizeof names[0], "%s", e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], card_cmp);
    for (i = 0; i < n && got < max; i++) {
        bc_card *g = &out[got];
        char *ue, *od;
        long long v;
        int err;
        devdir(root, names[i], dev, sizeof dev);
        snprintf(p, sizeof p, "%s/vendor", dev);
        if (!bc_long(p, &v)) continue;   /* a firmware framebuffer and the like: no PCI device behind it */
        memset(g, 0, sizeof *g);
        g->vendor_id = (unsigned)v;
        snprintf(g->card, sizeof g->card, "%s", names[i]);
        snprintf(p, sizeof p, "%s/device", dev);            if (bc_long(p, &v)) g->device_id = (unsigned)v;
        snprintf(p, sizeof p, "%s/subsystem_vendor", dev);  if (bc_long(p, &v)) g->sub_vendor = (unsigned)v;
        snprintf(p, sizeof p, "%s/subsystem_device", dev);  if (bc_long(p, &v)) g->sub_device = (unsigned)v;
        snprintf(p, sizeof p, "%s/revision", dev);          if (bc_long(p, &v)) g->revision = (unsigned)v;
        snprintf(p, sizeof p, "%s/uevent", dev);
        if ((ue = bc_slurp(p, 2048, NULL))) {
            char *l = ue;
            while (l && *l) {
                char *nl = strchr(l, '\n');
                if (nl) *nl = 0;
                if (!strncmp(l, "DRIVER=", 7)) snprintf(g->driver, sizeof g->driver, "%s", l + 7);
                else if (!strncmp(l, "PCI_SLOT_NAME=", 14) && bc_pci_ok(l + 14)) snprintf(g->pci, sizeof g->pci, "%s", l + 14);
                l = nl ? nl + 1 : NULL;
            }
            free(ue);
        }
        g->vendor = g->vendor_id == 0x1002 ? "amd" : g->vendor_id == 0x10de ? "nvidia" : g->vendor_id == 0x8086 ? "intel" : "other";
        g->vo_mv = g->sclk_off_mhz = g->mclk_max_mhz = g->mclk_min_mhz = g->cap_w = g->cap_min_w = g->cap_max_w = g->cap_default_w = BC_NONE;
        g->sclk_max_mhz = g->sclk_min_mhz = g->r_sclk_abs[0] = g->r_sclk_abs[1] = BC_NONE;
        g->r_vo[0] = g->r_vo[1] = g->r_sclk[0] = g->r_sclk[1] = g->r_mclk[0] = g->r_mclk[1] = BC_NONE;
        g->edge_c = g->junction_c = g->power_w = g->clock_mhz = g->vddgfx_mv = g->fan_rpm = -1;
        g->cap_uw = -1;
        bc_nv_clear(g);
        /* (the ids and uevent above never wake a card) only the named card is woken when one is named */
        g->asleep = !(wake && (!wake_pci || !wake_pci[0] || !strcasecmp(g->pci, wake_pci))) && is_asleep(dev);
        got++;
        if (g->asleep || !deep) continue;   /* reading its sensors or its OverDrive table would wake it */
        hwmon_read(g, dev);
        snprintf(p, sizeof p, "%s/pp_od_clk_voltage", dev);
        if ((od = bc_slurp(p, 16384, &err))) { bc_od_parse(g, od); free(od); }
        else if (err == EACCES || err == EPERM) g->od = BC_OD_UNREADABLE;
        /* NVIDIA (3.0): only inside srs-burnerd (the hook is NULL elsewhere), only an awake card of the nvidia driver -
           never an AMD card (libnvidia-ml.so.1 can be another program's stand-in, ZLUDA's for example); a sleeping card only
           when the request asked to wake it (NVML would wake it) */
        if (bc_nv_fill && g->vendor_id == 0x10de && !strcmp(g->driver, "nvidia") && !g->asleep) bc_nv_fill(g);
    }
    return got;
}

void bc_live(const char *root, bc_card *c, int wake)
{
    char dev[400], dir[520];
    devdir(root, c->card, dev, sizeof dev);
    c->asleep = !wake && is_asleep(dev);
    if (c->asleep) { c->edge_c = c->junction_c = c->power_w = c->clock_mhz = c->vddgfx_mv = c->fan_rpm = -1; return; }
    hwmon_dir(dev, dir, sizeof dir, c->hwmon, sizeof c->hwmon);   /* (and its name: 3.0 phase 10 triple check) */
    read_live(c, dir);
}

/* ------------------------------------------------------------------ LACT, CoreCtrl: is their service running */
/* a process whose name starts with prefix (names are given by any program, so this only ever makes SRS MORE careful).
   1 = there is one; 0 = none; -1 = the process list cannot be read (3.0 triple check: fails closed - the caller refuses) */
static int process_named_how(const char *root, const char *prefix, int nocase);
static int process_named(const char *root, const char *prefix) { return process_named_how(root, prefix, 0); }
static int process_named_how(const char *root, const char *prefix, int nocase)
{
    char dir[300], p[400], comm[32];
    DIR *d;
    struct dirent *e;
    int hit = 0;
    snprintf(dir, sizeof dir, "%s/proc", root);
    if (!(d = opendir(dir))) return -1;
    while (!hit && (e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        snprintf(p, sizeof p, "%s/%.40s/comm", dir, e->d_name);
        if (bc_line(p, comm, sizeof comm) && !(nocase ? strncasecmp : strncmp)(comm, prefix, strlen(prefix))) hit = 1;
    }
    closedir(d);
    return hit;
}

/* 3.0, NVIDIA: another NVIDIA tuning tool runs - GreenWithEnvy (its program is named "gwe"; exact name, so an image
   viewer such as gwenview does not count) or NVIDIA's own settings window (nvidia-settings). 1 = one runs (name: which),
   0 = none, -1 = the process list cannot be read */
int bc_nv_tool_running(const char *root, char *name, size_t n)
{
    static const char *const tools[][2] = { { "gwe", "GreenWithEnvy (gwe)" }, { "nvidia-settings", "NVIDIA's settings window (nvidia-settings)" } };
    char dir[300], p[400], comm[32];
    DIR *d;
    struct dirent *e;
    int hit = 0;
    size_t k;
    if (n) name[0] = 0;
    snprintf(dir, sizeof dir, "%s/proc", root);
    if (!(d = opendir(dir))) return -1;
    while (!hit && (e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        snprintf(p, sizeof p, "%s/%.40s/comm", dir, e->d_name);
        if (!bc_line(p, comm, sizeof comm)) continue;
        for (k = 0; k < sizeof tools / sizeof tools[0]; k++)
            if (!strcmp(comm, tools[k][0])) { hit = 1; if (n) snprintf(name, n, "%s", tools[k][1]); break; }
    }
    closedir(d);
    return hit;
}

/* 3.0 phase 3 review: LACT's socket alone decides (it sits in /run, where only root can make it). Before, the socket
   AND a process named lact* were needed, so a process that was not found opened the gate */
int bc_lact_running(const char *root)
{
    char p[400];
    struct stat sb;
    snprintf(p, sizeof p, "%s/run/lactd.sock", root);
    return !stat(p, &sb);
}

/* a systemd unit is set to start with the system: a link UNIT in a *.wants folder under /etc/systemd/system (3.0 phase 10
   triple check: also /run/systemd/system - "systemctl enable --runtime" - and /usr/lib/systemd/system, where a package
   can ship it enabled; only *.wants folders count, a unit file merely being there is not "set to start"). A folder that
   is there but cannot be read counts as "set to start" */
static int unit_enabled(const char *root, const char *unit)
{
    static const char *const bases[] = { "/etc/systemd/system", "/run/systemd/system", "/usr/lib/systemd/system" };
    char d[400], p[700];
    DIR *dir;
    struct dirent *e;
    struct stat st;
    size_t b;
    int found = 0;
    for (b = 0; !found && b < sizeof bases / sizeof bases[0]; b++) {
        snprintf(d, sizeof d, "%s%s", root, bases[b]);
        if (!(dir = opendir(d))) { if (errno != ENOENT) return 1; continue; }   /* cannot be read: counted as enabled */
        while (!found && (e = readdir(dir))) {
            size_t l = strlen(e->d_name);
            if (l < 6 || strcmp(e->d_name + l - 6, ".wants")) continue;
            snprintf(p, sizeof p, "%s/%s/%s", d, e->d_name, unit);
            if (!lstat(p, &st)) found = 1;
        }
        closedir(dir);
    }
    return found;
}

int bc_lact_enabled(const char *root) { return unit_enabled(root, "lactd.service"); }

/* 3.0: CoolerControl (its daemon coolercontrold, its older liquidctl helper coolercontrol-liqctld and its window all
   start with "coolercontrol"; the kernel keeps 15 letters of a name). It can drive a graphics card's fan */
int bc_coolercontrol_running(const char *root) { return process_named_how(root, "coolercontrol", 1); }   /* (any case: 3.0 phase 10 triple check) */
/* 3.0 phase 10 triple check, the fan only (no override exists for it): LACT's socket, or a process whose name starts with
   "lact" (its daemon is "lact"; any such name only ever makes SRS more careful). 1, 0, -1 as process_named */
int bc_lact_fan_running(const char *root)
{
    if (bc_lact_running(root)) return 1;
    return process_named_how(root, "lact", 1);
}
int bc_coolercontrol_enabled(const char *root) { return unit_enabled(root, "coolercontrold.service"); }

int bc_corectrl_running(const char *root) { return process_named(root, "corectrl_helper"); }

/* ------------------------------------------------------------------ one card through open folders (the writer) */
static char *at_slurp(int dirfd, const char *name, size_t max)
{
    int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW);
    char *b;
    size_t n = 0;
    ssize_t r = 0;
    if (fd < 0) return NULL;
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (n < max && (r = read(fd, b + n, max - n)) > 0) n += (size_t)r;
    close(fd);
    if (r < 0) { free(b); return NULL; }   /* RTM review L90: a read error is "not read", never an empty file (every caller fails closed) */
    b[n] = 0;
    return b;
}

static int at_long(int dirfd, const char *name, long long *v)
{
    char *b = at_slurp(dirfd, name, 63), *e;
    int ok = 0;
    if (!b) return 0;
    errno = 0;
    *v = strtoll(b, &e, 0);
    ok = !errno && e != b;
    free(b);
    return ok;
}

int bc_open_dirs(const char *root, const bc_card *c, bc_dirs *d)
{
    char p[400];
    int hw;
    d->dev = d->hw = -1;
    snprintf(p, sizeof p, "%s/sys/class/drm/%s/device", root, c->card);
    if ((d->dev = open(p, O_PATH | O_DIRECTORY | O_CLOEXEC)) < 0) return -1;   /* the link to /sys/devices/... is followed once */
    if (c->hwmon[0]) {
        if ((hw = openat(d->dev, "hwmon", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) >= 0) {
            d->hw = openat(hw, c->hwmon, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            close(hw);
        }
        if (d->hw < 0) { bc_close_dirs(d); return -1; }
    }
    return 0;
}

void bc_close_dirs(bc_dirs *d)
{
    if (d->dev >= 0) close(d->dev);
    if (d->hw >= 0) close(d->hw);
    d->dev = d->hw = -1;
}

/* 3.0 phase 3 re-check: an unreadable or unknown state used to count as awake; now only "active" does (fail closed) */
int bc_dirs_asleep(const bc_dirs *d)
{
    char *b = at_slurp(d->dev, "power/runtime_status", 63);
    int a;
    if (!b) return 1;
    b[strcspn(b, "\n")] = 0;
    a = strcmp(b, "active") != 0;
    free(b);
    return a;
}

static int at_w(int dirfd, const char *name, int how)
{
    long long v;
    if (dirfd < 0 || !at_long(dirfd, name, &v) || v < 0 || v > 4000000000000LL) return BC_NONE;
    return uw_round(v, how);
}

void (*bc_nv_fill)(bc_card *c);

void bc_nv_clear(bc_card *c)
{
    c->nv = 0;
    c->nv_why[0] = c->nv_name[0] = 0;
    c->nv_core_off = c->nv_r_core[0] = c->nv_r_core[1] = BC_NONE;
    c->nv_mem_off = c->nv_r_mem[0] = c->nv_r_mem[1] = BC_NONE;
    c->nv_clk_min = c->nv_clk_max = c->nv_lock_min = c->nv_lock_max = BC_NONE;
    c->nv_default_mw = -1;
    c->nv_reasons = ~0ULL;
}

int bc_read_dirs(const bc_dirs *d, bc_card *c)
{
    char *ue, *od;
    long long v;
    if (d->dev < 0) return -1;
    c->vendor_id = c->device_id = c->sub_vendor = c->sub_device = 0;
    c->pci[0] = 0;
    if (at_long(d->dev, "vendor", &v)) c->vendor_id = (unsigned)v; else return -1;
    if (at_long(d->dev, "device", &v)) c->device_id = (unsigned)v;
    if (at_long(d->dev, "subsystem_vendor", &v)) c->sub_vendor = (unsigned)v;
    if (at_long(d->dev, "subsystem_device", &v)) c->sub_device = (unsigned)v;
    if ((ue = at_slurp(d->dev, "uevent", 2048))) {
        char *l = ue;
        while (l && *l) {
            char *nl = strchr(l, '\n');
            if (nl) *nl = 0;
            if (!strncmp(l, "PCI_SLOT_NAME=", 14) && bc_pci_ok(l + 14)) snprintf(c->pci, sizeof c->pci, "%s", l + 14);
            l = nl ? nl + 1 : NULL;
        }
        free(ue);
    }
    c->asleep = bc_dirs_asleep(d);
    c->vo_mv = c->sclk_off_mhz = c->mclk_max_mhz = c->mclk_min_mhz = c->sclk_max_mhz = c->sclk_min_mhz = BC_NONE;
    c->r_vo[0] = c->r_vo[1] = c->r_sclk[0] = c->r_sclk[1] = c->r_mclk[0] = c->r_mclk[1] = c->r_sclk_abs[0] = c->r_sclk_abs[1] = BC_NONE;
    c->od = BC_OD_NONE;
    c->cap_w = c->cap_min_w = c->cap_max_w = c->cap_default_w = BC_NONE;
    c->cap_uw = -1;
    bc_nv_clear(c);
    if (c->asleep) return 0;
    if (c->vendor_id == 0x10de) {   /* NVIDIA (3.0): no OverDrive table, no hwmon power limit - NVML (srs-burnerd only) */
        if (bc_nv_fill && !strcmp(c->driver, "nvidia")) bc_nv_fill(c);
        return 0;
    }
    if ((od = at_slurp(d->dev, "pp_od_clk_voltage", 16384))) { bc_od_parse(c, od); free(od); }
    c->cap_w = at_w(d->hw, "power1_cap", 0);
    c->cap_min_w = at_w(d->hw, "power1_cap_min", 1);
    c->cap_max_w = at_w(d->hw, "power1_cap_max", -1);
    c->cap_default_w = at_w(d->hw, "power1_cap_default", -1);
    if (c->cap_w != BC_NONE && at_long(d->hw, "power1_cap", &v)) c->cap_uw = v;
    return 0;
}

/* ------------------------------------------------------------------ the OverDrive fan settings (read only) */
const char *const bc_fan_names[BC_FAN_FILES] = { "fan_curve", "acoustic_limit_rpm_threshold", "acoustic_target_rpm_threshold",
                                                 "fan_minimum_pwm", "fan_target_temperature", "fan_zero_rpm_enable",
                                                 "fan_zero_rpm_stop_temperature" };

void bc_read_fan(const bc_dirs *d, bc_fan *f)
{
    int od = -1, fc = -1, k, dir_state = 0;
    memset(f, 0, sizeof *f);
    if (d->dev < 0 || bc_dirs_asleep(d)) dir_state = -1;   /* never read a card that is not awake: unknown */
    else if ((od = openat(d->dev, "gpu_od", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) < 0) dir_state = errno == ENOENT ? 0 : -1;
    else if ((fc = openat(od, "fan_ctrl", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) < 0) dir_state = errno == ENOENT ? 0 : -1;
    else dir_state = 1;
    for (k = 0; k < BC_FAN_FILES; k++) {
        int fd;
        size_t n = 0;
        ssize_t r = 0;
        if (dir_state <= 0) { f->state[k] = dir_state; continue; }
        if ((fd = openat(fc, bc_fan_names[k], O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW)) < 0) {
            f->state[k] = errno == ENOENT ? 0 : -1;
            continue;
        }
        while (n < BC_FAN_TEXT && (r = read(fd, f->text[k] + n, BC_FAN_TEXT - n)) > 0) n += (size_t)r;
        close(fd);
        if (r < 0 || n >= BC_FAN_TEXT) { f->state[k] = -1; f->text[k][0] = 0; continue; }   /* a read error, or too long to compare */
        f->text[k][n] = 0;
        f->state[k] = 1;
    }
    if (fc >= 0) close(fc);
    if (od >= 0) close(od);
}
