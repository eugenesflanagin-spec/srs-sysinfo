/* burner_expert.c - SRS Burner's expert pages (SRS 3.0): Power stages (VRM), Exact clock floor / ceiling, Driver power
 * details. READ ONLY - see burner_expert.h for what this file never does (no /dev/i2c*, no I2C or SMBus, no module
 * load, no program start, no write, never wakes a card, nothing asked of srs-burnerd).
 *
 * Every file is looked at with lstat() first and opened only when it is a plain file (never a symbolic link, a device, a
 * FIFO), then with open(O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC | O_NOFOLLOW) and checked again (fstat: the same plain
 * file), and read once; a path is always ROOT plus a fixed name under /sys, /proc or the user's cache, never a device
 * file (3.0 phase 12 triple check: a link planted in ~/.cache/srs/root could point at /dev/i2c-N). The firmware files
 * are only stat()ed, never read (they may be links: linux-firmware ships some as links). Every text kept from the kernel
 * is made valid UTF-8 with no control characters (C0, DEL, C1): be_clean_text.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_expert.h"
#include "burner_card.h"
#include "burner_live.h"
#include "gpu_top.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------ the warning (design 7.t item 2) */
static const struct { const char *head, *text; } be_warn[] = {
    { "What the VRM is.", "The VRM (voltage regulator module) is the group of power stages that turns the power supply's 12 "
          "volts into the low voltage a chip runs on: on the graphics card for the GPU and its memory, on the motherboard for "
          "the processor. A small controller chip steers those stages and measures how much current flows through them." },
    { "What SRS does on this page.", "It only looks. It reads what the Linux kernel already shows about the card, its "
          "firmware and the sensors, and explains what that means. SRS never talks to the VRM controller: this page sends "
          "nothing over I2C or SMBus (the small wires the controller listens on), opens no I2C device, loads no kernel "
          "module, and changes nothing. There is no button here that changes anything." },
    { "Why other tools that do talk to it are dangerous.", "Some tools and scripts send commands to the VRM controller to "
          "change its settings - for example to make it report less current than really flows, so that the card's power "
          "and current limits no longer work. The card, its power cables and connectors, and the power supply can then "
          "carry more current than they were built for, for as long as the card keeps running. A wrong value, or a command "
          "sent to the wrong chip, can make the card unstable, stop it from starting, or damage it for good. Some such "
          "changes stay in the controller until the PC is switched fully off; on some boards they may stay longer." },
    { "Warranty.", "Changing a VRM controller's settings is a hardware modification. The maker of your graphics card or "
          "motherboard may refuse warranty for any damage it causes, and the damage may not be repairable." },
    { "Your responsibility.", "SRS is free software and comes with no warranty of any kind (GNU General Public License "
          "version 3, sections 15 and 16). If you use another tool on your VRM, you do so at your own risk, and you alone "
          "are responsible for what happens." },
    { NULL, NULL }
};

const char *be_warn_par(int i, const char **head)
{
    if (i < 0 || i >= (int)(sizeof be_warn / sizeof be_warn[0]) || !be_warn[i].text) return NULL;
    if (head) *head = be_warn[i].head;
    return be_warn[i].text;
}

/* words of s, wrapped at width columns, each line starting with ind spaces */
static void wrap(FILE *f, const char *s, int width, int ind)
{
    int col = 0;
    while (*s) {
        size_t w = strcspn(s, " ");
        if (col && col + 1 + (int)w > width) { fputc('\n', f); col = 0; }
        if (!col) { fprintf(f, "%*s", ind, ""); col = ind; }
        else { fputc(' ', f); col++; }
        fwrite(s, 1, w, f);
        col += (int)w;
        s += w;
        while (*s == ' ') s++;
    }
    if (col) fputc('\n', f);
}

void be_warn_print(FILE *f)
{
    const char *h, *t;
    int i;
    fprintf(f, "==== %s ====\n\n", BE_WARN_TITLE);
    wrap(f, BE_WARN_HEAD ".", 100, 0);
    for (i = 0; (t = be_warn_par(i, &h)); i++) {
        char b[1400];
        snprintf(b, sizeof b, "%s%s%s", h[0] ? h : "", h[0] ? " " : "", t);
        fputc('\n', f);
        wrap(f, b, 100, 2);
    }
    fputc('\n', f);
    wrap(f, BE_WARN_LAST, 100, 0);
    fprintf(f, "==== end of the warning ====\n");
}

/* ------------------------------------------------------------------ the expert setting's extra paragraph */
const char *be_expert_par(const char **head)
{
    if (head) *head = "The expert pages.";
    return "They show more of what the driver and the firmware report: the power stages that feed the card (VRM), an exact "
           "clock floor and ceiling that only a patched kernel offers, and the driver's power details (which limit holds "
           "the card back, the full firmware readings). In this version they only read and change nothing. Some of what "
           "they explain - a regulator method, a kernel patch - is something SRS does not offer, because others use it at "
           "great risk to the hardware; the VRM page shows its own large warning every time you open it.";
}

/* ------------------------------------------------------------------ where to read */
const char *be_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!t || strcmp(t, "1") || !r || r[0] != '/' || strlen(r) >= 200) return "";
    return r;
}

/* ------------------------------------------------------------------ small readers */
/* a small file, whole (malloc, NUL-terminated); NULL = missing or unreadable. Never a device: O_NONBLOCK, and only a
   regular file (sysfs and procfs files are regular files) */
/* a plain file only: lstat first (no link, no device, no FIFO), O_NOFOLLOW, and fstat says it is the same plain file */
static int open_plain(const char *path)
{
    struct stat ls, st;
    int fd;
    if (lstat(path, &ls) || !S_ISREG(ls.st_mode)) return -1;
    if ((fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW)) < 0) return -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_dev != ls.st_dev || st.st_ino != ls.st_ino) { close(fd); return -1; }
    return fd;
}

static char *slurp(const char *path, size_t max)
{
    int fd = open_plain(path);
    char *b;
    ssize_t r;
    size_t got = 0;
    if (fd < 0) return NULL;
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (got < max && (r = read(fd, b + got, max - got)) > 0) got += (size_t)r;
    close(fd);
    b[got] = 0;
    return b;
}

/* the length of the UTF-8 character at s (1-4), 0 = not a valid one (overlong, a surrogate, past U+10FFFF, cut short) */
static int u8len(const unsigned char *s)
{
    if (s[0] < 0x80) return 1;
    if (s[0] >= 0xc2 && s[0] <= 0xdf) return (s[1] & 0xc0) == 0x80 ? 2 : 0;
    if (s[0] >= 0xe0 && s[0] <= 0xef) {
        if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80) return 0;
        if (s[0] == 0xe0 && s[1] < 0xa0) return 0;   /* overlong */
        if (s[0] == 0xed && s[1] >= 0xa0) return 0;  /* a surrogate */
        return 3;
    }
    if (s[0] >= 0xf0 && s[0] <= 0xf4) {
        if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80 || (s[3] & 0xc0) != 0x80) return 0;
        if (s[0] == 0xf0 && s[1] < 0x90) return 0;
        if (s[0] == 0xf4 && s[1] >= 0x90) return 0;
        return 4;
    }
    return 0;
}

void be_clean_text(char *s)
{
    unsigned char *r = (unsigned char *)s, *w = (unsigned char *)s;
    if (!s) return;
    while (*r) {
        int l = u8len(r);
        if (l == 1 && (*r < 0x20 || *r == 0x7f)) { *w++ = '?'; r++; }                   /* C0 controls, DEL */
        else if (!l) { *w++ = '?'; r++; }                                                /* not UTF-8 */
        else if (l == 2 && r[0] == 0xc2 && r[1] < 0xa0) { *w++ = '?'; r += 2; }        /* C1 controls U+0080..U+009F */
        else { memmove(w, r, (size_t)l); w += l; r += l; }
    }
    *w = 0;
}

/* src into out (n bytes), cut at a character's start, never inside one */
static void copy_text(char *out, size_t n, const char *src)
{
    size_t l;
    if (!n) return;
    l = strlen(src);
    if (l >= n) {
        l = n - 1;
        while (l && ((unsigned char)src[l] & 0xc0) == 0x80) l--;   /* src[l] is not a continuation byte: cut before it */
    }
    memcpy(out, src, l);
    out[l] = 0;
}

static int line_of(const char *path, char *out, size_t n)
{
    char *b = slurp(path, 512), *p, *e;
    if (n) out[0] = 0;
    if (!b) return 0;
    for (p = b; *p == ' ' || *p == '\t'; p++) ;
    e = p + strcspn(p, "\r\n");
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    *e = 0;
    be_clean_text(p);   /* a name or label from a driver could hold anything */
    copy_text(out, n, p);
    free(b);
    return 1;
}

static int long_of(const char *path, long long *v)
{
    char b[64], *end;
    if (!line_of(path, b, sizeof b) || !b[0]) return 0;
    errno = 0;
    *v = strtoll(b, &end, 0);
    return !errno && end != b && !*end;
}

/* ------------------------------------------------------------------ the pure parts */
int be_fw_decode(const char *text, char *raw, size_t rn, char *ver, size_t vn)
{
    char b[40], *end;
    unsigned long long v;
    size_t l;
    if (rn) raw[0] = 0;
    if (vn) ver[0] = 0;
    if (!text) return -1;
    while (*text == ' ' || *text == '\t') text++;
    l = strcspn(text, " \t\r\n");
    if (!l || l >= sizeof b) return -1;
    memcpy(b, text, l);
    b[l] = 0;
    if (b[0] == '-') return -1;
    errno = 0;
    v = strtoull(b, &end, 0);
    if (errno || *end || end == b || v > 0xffffffffULL) return -1;
    snprintf(raw, rn, "0x%08llx", v);
    snprintf(ver, vn, "%llu.%llu.%llu", (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
    return 0;
}

void be_fw_name(const int ip[3], unsigned device, unsigned revision, char *out, size_t n)
{
    int kicker = (device == 0x744b && revision == 0x00) || (device == 0x7551 && revision == 0xc8);
    if (n) out[0] = 0;
    if (!ip || ip[0] < 0 || ip[1] < 0 || ip[2] < 0 || ip[0] > 99 || ip[1] > 99 || ip[2] > 99) return;
    snprintf(out, n, "amdgpu/smu_%d_%d_%d%s.bin", ip[0], ip[1], ip[2], kicker ? "_kicker" : "");
}

int be_label_vrm(const char *label)
{
    const char *p;
    if (!label) return 0;
    for (p = label; p[0] && p[1] && p[2]; p++)
        if (toupper((unsigned char)p[0]) == 'V' && toupper((unsigned char)p[1]) == 'R' && toupper((unsigned char)p[2]) == 'M') return 1;
    return 0;
}

int be_sensor_elsewhere(const char *devpath, const char *chip)
{
    static const char *const psu[] = { "corsairpsu", NULL };   /* mainline corsair-psu (USB HID): temp1 "vrm temp" */
    const char *p = devpath;
    int i;
    for (i = 0; chip && psu[i]; i++) if (!strcmp(chip, psu[i])) return 1;
    while (p && (p = strstr(p, "/usb"))) {
        const char *q = p + 4;
        if (isdigit((unsigned char)*q)) {
            while (isdigit((unsigned char)*q)) q++;
            if (*q == '/') return 1;
        }
        p += 4;
    }
    return 0;
}

/* days since 1970-01-01 of a civil date (proleptic Gregorian) */
static long long days_civil(int y, int m, int d)
{
    long long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

int be_fw_date(time_t mtime, time_t now, char *out, size_t n)
{
    struct tm tm;
    long long t = (long long)mtime;
    if (n) out[0] = 0;
    if (!gmtime_r(&mtime, &tm)) return BE_FW_NODATE;
    snprintf(out, n, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    /* a date no such file can have (before 2025, the clock's zero, later than a day from now): no before / after */
    if (t < days_civil(2025, 1, 1) * 86400LL || (now > 0 && t > (long long)now + 86400)) return BE_FW_NODATE;
    if (t >= days_civil(2025, 12, 1) * 86400LL) return BE_FW_AFTER;     /* on or after the day the change was put back */
    if (t >= days_civil(2025, 11, 19) * 86400LL) return BE_FW_WINDOW;   /* changed, undone and put back in between: not known */
    return BE_FW_BEFORE;
}

int be_i2c_path(const char *path, char *adapter, size_t n)
{
    const char *p = path;
    if (n) adapter[0] = 0;
    if (!path) return 0;
    while ((p = strstr(p, "/i2c-"))) {
        const char *q = p + 5;
        size_t l;
        if (isdigit((unsigned char)*q)) {
            while (isdigit((unsigned char)*q)) q++;
            if (*q == '/' || !*q) {
                l = (size_t)(q - p - 1);
                if (n) snprintf(adapter, n, "%.*s", (int)(l < 40 ? l : 40), p + 1);
                return 1;
            }
        }
        p += 5;
    }
    return 0;
}

int be_dri_folder(const char *name, char *drm, size_t dn, char *pci, size_t pn)
{
    char *end;
    long v;
    if (dn) drm[0] = 0;
    if (pn) pci[0] = 0;
    if (!name || !*name) return -1;
    if (strspn(name, "0123456789") == strlen(name) && strlen(name) <= 3) {
        errno = 0;
        v = strtol(name, &end, 10);
        if (errno || *end) return -1;
        if (v >= 0 && v < 64) { snprintf(drm, dn, "card%ld", v); return 0; }          /* a primary node's minor number */
        if (v >= 128 && v < 192) { snprintf(drm, dn, "renderD%ld", v); return 0; }    /* a render node's */
        return -1;
    }
    if (strlen(name) == 12 && bc_pci_ok(name)) { snprintf(pci, pn, "%s", name); return 0; }
    return -1;
}

/* is s (up to its first blank) a PCI address 0000:03:00.0 */
static int pci_word(const char *s, char *out, size_t n)
{
    char b[16];
    size_t l = strcspn(s, " \t\r\n");
    if (l != 12) return 0;
    memcpy(b, s, l);
    b[l] = 0;
    if (!bc_pci_ok(b)) return 0;
    snprintf(out, n, "%s", b);
    return 1;
}

int be_debugfs_parse(const char *text, const char *pci, int *min, int *minmax)
{
    const char *l = text;
    int seen = 0;
    if (min) *min = 0;
    if (minmax) *minmax = 0;
    if (!text || !pci || !*pci) return 0;
    while (*l) {
        const char *e = l + strcspn(l, "\n");
        char p[16];
        if (*l != '#' && pci_word(l, p, sizeof p) && !strcasecmp(p, pci)) {
            const char *w = l + 12;
            size_t wl;
            while (*w == ' ' || *w == '\t') w++;
            wl = (size_t)(e - w);
            while (wl && (w[wl - 1] == ' ' || w[wl - 1] == '\t' || w[wl - 1] == '\r')) wl--;
            if (wl == 20 && !strncmp(w, "amdgpu_soft_min_sclk", 20)) { seen = 1; if (min) *min = 1; }
            else if (wl == 24 && !strncmp(w, "amdgpu_soft_min_max_sclk", 24)) { seen = 1; if (minmax) *minmax = 1; }
            else if (wl == 1 && *w == '-') seen = 1;
        }
        l = *e ? e + 1 : e;
    }
    return seen;
}


/* ------------------------------------------------------------------ the fact table */
/* chip families by PCI device id (AMD): public device ids of the kernel's amdgpu driver and the PCI ids list */
/* (names as the PCI ids list, pci-ids.ucw.cz, gives them; checked against hwdata's pci.ids of 2026) */
static const struct { unsigned dev; const char *name; } be_fam[] = {
    { 0x7550, "Radeon RX 9070 / 9070 XT / 9070 GRE (Navi 48, RDNA 4)" }, { 0x7551, "Radeon AI PRO R9700 (Navi 48, RDNA 4)" },
    { 0x7590, "Radeon RX 9050 / 9060 XT (Navi 44, RDNA 4)" },
    { 0x744c, "Radeon RX 7900 XT / 7900 XTX / 7900 GRE (Navi 31, RDNA 3)" }, { 0x744b, "Radeon Pro W7900D (Navi 31, RDNA 3)" },
    { 0x7448, "Radeon Pro W7900 (Navi 31, RDNA 3)" }, { 0x747e, "Radeon RX 7700 XT / 7800 XT (Navi 32, RDNA 3)" },
    { 0x7480, "Radeon RX 7600 series (Navi 33, RDNA 3)" }, { 0, NULL }
};

static int fact_of(const be_card *c)
{
    if (strcmp(c->vendor_s, "amd")) return BE_FACT_NOT_AMD;
    if (c->asleep) return BE_FACT_ASLEEP;
    if (c->ip[0] == 14 && c->ip[1] == 0 && (c->ip[2] == 2 || c->ip[2] == 3))
        return strstr(c->fw_name, "_kicker") ? BE_FACT_RDNA4_KICKER : BE_FACT_RDNA4;
    return BE_FACT_NONE;
}

const char *be_fact_text(const be_card *c)
{
    switch (c->fact) {
    case BE_FACT_RDNA4:
        return "Cards of this generation (RDNA 4) reach their regulator chips only through the GPU's own firmware: the "
               "driver passes each I2C message to the firmware, which drives the wires. The firmware file smu_14_0_3.bin "
               "(RX 9070 series cards) was changed in November 2025 (linux-firmware commit b8ee4087, in the packages from "
               "20251125 on) so that the firmware no longer passes this traffic on. It was reported as a bug (the amdgpu "
               "bug tracker, issue 4735), undone, and put back on 2025-12-01 with the words \"it turns out this was "
               "intended behavior\". smu_14_0_2.bin was updated in the same batch (commit 4a2eda3f), but that it closes the "
               "path too was not separately confirmed. SRS knows no checked firmware version number at which the change "
               "came, so the running firmware's version cannot settle it either. fpsflow's public notes for RDNA 4 "
               "expect MPS MP2868A regulator controllers on these cards and say that a small number of board designs use "
               "other controllers, without naming them. Which controller YOUR card has is not known to SRS: finding out "
               "would mean asking the chip over I2C, which SRS never does.";
    case BE_FACT_RDNA4_KICKER:
        return "This card uses the \"kicker\" variant of its firmware file (smu_14_0_3_kicker.bin; the amdgpu driver picks it "
               "for a few device and revision pairs). That file did not get the November 2025 change that closed the path to "
               "the regulator chips in smu_14_0_3.bin (linux-firmware's history); SRS has no checked facts about its later "
               "versions. So SRS does not know whether the path is closed on this card. It sends nothing either way.";
    case BE_FACT_ASLEEP:
        return "The card is asleep (powered down to save energy), so SRS read nothing of it beyond its ids: reading more "
               "could wake it. Open this page again while the card is in use to see its firmware. SRS sends nothing to the "
               "card's regulator chips either way.";
    case BE_FACT_NOT_AMD:
        return "SRS has no facts about this card's regulator chips. It sends nothing to them either way.";
    default:
        return "SRS has no checked facts about this card's firmware and its regulator chips (its facts cover RDNA 4 cards "
               "with the firmware blocks 14.0.2 and 14.0.3). It sends nothing to the card's regulator chips either way.";
    }
}

/* ------------------------------------------------------------------ Power stages (VRM) */
static void dev_dir(const char *root, const char *card, char *out, size_t n) { snprintf(out, n, "%s/sys/class/drm/%s/device", root, card); }

/* the firmware file where the kernel's firmware loader looks for it: the folder of firmware_class.path, then
   /lib/firmware/updates/<release>, /lib/firmware/updates, /lib/firmware/<release>, /lib/firmware; the plain file first,
   then .zst, then .xz (the loader's order). stat only */
static void fw_find(const char *root, be_card *c)
{
    static const char *const suf[] = { "", ".zst", ".xz" };
    char custom[256] = "", rel[128] = "", p[700], dirs[5][400];
    struct stat st;
    int nd = 0, s, d;
    if (!c->fw_name[0]) return;
    snprintf(p, sizeof p, "%s/sys/module/firmware_class/parameters/path", root);
    if (line_of(p, custom, sizeof custom) && custom[0] == '/' && !strstr(custom, "..")) snprintf(dirs[nd++], sizeof dirs[0], "%s%s", root, custom);
    snprintf(p, sizeof p, "%s/proc/sys/kernel/osrelease", root);
    line_of(p, rel, sizeof rel);
    if (strchr(rel, '/') || strstr(rel, "..")) rel[0] = 0;
    if (rel[0]) snprintf(dirs[nd++], sizeof dirs[0], "%s/lib/firmware/updates/%s", root, rel);
    snprintf(dirs[nd++], sizeof dirs[0], "%s/lib/firmware/updates", root);
    if (rel[0]) snprintf(dirs[nd++], sizeof dirs[0], "%s/lib/firmware/%s", root, rel);
    snprintf(dirs[nd++], sizeof dirs[0], "%s/lib/firmware", root);
    for (s = 0; s < 3; s++)
        for (d = 0; d < nd; d++) {
            snprintf(p, sizeof p, "%s/%s%s", dirs[d], c->fw_name, suf[s]);
            if (!stat(p, &st) && S_ISREG(st.st_mode)) {
                snprintf(c->fw_file, sizeof c->fw_file, "%s", p + strlen(root));
                c->fw_after = be_fw_date(st.st_mtime, time(NULL), c->fw_date, sizeof c->fw_date);
                return;
            }
        }
}

/* the I2C adapters the driver made under this card (their sysfs folder lies inside the card's PCI folder), by NAME only:
   the adapter's own "name" text. The adapter (/dev/i2c-N) is never opened; the i2c-dev module is never loaded */
static void buses_of(const char *root, be_card *c)
{
    char dir[300], p[700], rp[PATH_MAX], nm[64], needle[24];
    DIR *d;
    struct dirent *e;
    snprintf(dir, sizeof dir, "%s/sys/bus/i2c/devices", root);
    snprintf(needle, sizeof needle, "/%s/", c->pci);
    if (!c->pci[0] || !(d = opendir(dir))) return;
    while ((e = readdir(d)) && c->nbus < BE_MAXBUS) {
        const char *s = e->d_name + 4;
        if (strncmp(e->d_name, "i2c-", 4) || !*s || strlen(e->d_name) > 10) continue;
        while (isdigit((unsigned char)*s)) s++;
        if (*s) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!realpath(p, rp) || !strstr(rp, needle)) continue;
        snprintf(p, sizeof p, "%s/%s/name", dir, e->d_name);
        if (!line_of(p, nm, sizeof nm) || strncmp(nm, "AMDGPU SMU", 10)) continue;
        snprintf(c->bus[c->nbus], sizeof c->bus[0], "%s", nm);
        snprintf(c->bus_dev[c->nbus], sizeof c->bus_dev[0], "%s", e->d_name);
        c->nbus++;
    }
    closedir(d);
    {   /* in the adapters' number order (readdir gives any order) */
        int a, b;
        for (a = 1; a < c->nbus; a++)
            for (b = a; b > 0 && atoi(c->bus_dev[b - 1] + 4) > atoi(c->bus_dev[b] + 4); b--) {
                char t[48];
                memcpy(t, c->bus[b], sizeof t); memcpy(c->bus[b], c->bus[b - 1], sizeof t); memcpy(c->bus[b - 1], t, sizeof t);
                memcpy(t, c->bus_dev[b], sizeof c->bus_dev[0]); memcpy(c->bus_dev[b], c->bus_dev[b - 1], sizeof c->bus_dev[0]);
                memcpy(c->bus_dev[b - 1], t, sizeof c->bus_dev[0]);
            }
    }
}

/* gpu_metrics of an AWAKE card (binary; read once) */
static int metrics_of(const char *root, const char *card, gt_metrics *m, unsigned char *buf, size_t bn, size_t *len)
{
    char p[400];
    int fd;
    ssize_t r;
    snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/gpu_metrics", root, card);
    memset(m, 0, sizeof *m);
    if ((fd = open_plain(p)) < 0) return -1;
    r = read(fd, buf, bn);
    close(fd);
    if (r <= 0) return -1;
    *len = (size_t)r;
    return gt_metrics_decode(buf, (size_t)r, m) || !m->present ? -1 : 0;
}

static int sens_cmp(const void *a, const void *b)
{
    const be_sensor *x = a, *y = b;
    int r = x->elsewhere != y->elsewhere ? x->elsewhere - y->elsewhere : strcmp(x->chip, y->chip);   /* the board's first */
    if (!r) r = strcmp(x->kind, y->kind);
    return r ? r : strcmp(x->label, y->label);
}

/* is the hwmon chip at path (its folder, resolved) on an I2C bus, on USB or part of a graphics card? Then NOTHING inside its folder
   is read - a reading would make its driver talk over that bus (an I2C or PMBus driver may even write the chip's page
   register): only the folder names and its driver's name (the "driver" link) are noted. 1 = left alone */
static int chip_alone(const char *root, const char *rroot, const be_vrm *v, const char *hw, be_skip *sk, char *where, size_t wn)
{
    char p[700], rp[PATH_MAX], cp[PATH_MAX], drv[PATH_MAX], ad[48] = "";
    const char *rel;
    size_t rl = strlen(rroot);
    int i, why = 0;
    ssize_t n;
    if (wn) where[0] = 0;
    memset(sk, 0, sizeof *sk);   /* (RTM review M8: first - every "left alone" return below leaves it empty or filled, never unset) */
    snprintf(p, sizeof p, "%s/sys/class/hwmon/%s", root, hw);
    if (!realpath(p, rp)) return 1;   /* cannot tell where it is (gone since the folder was listed, a dangling link): leave it alone, not listed */
    rel = rl && !strncmp(rp, rroot, rl) ? rp + rl : rp;
    if (be_i2c_path(rel, ad, sizeof ad)) why = 1;
    else if (be_sensor_elsewhere(rel, NULL)) why = 3;   /* (the owner's call, 2026-11-28: a chip on USB is not read either - a reading is a USB request) */
    for (i = 0; !why && i < v->ncards; i++) {
        size_t l;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device", root, v->c[i].card);
        if (!realpath(p, cp)) continue;
        l = strlen(cp);
        if (!strncmp(rp, cp, l) && rp[l] == '/') {
            if (!strncmp(rp + l, "/hwmon/", 7) && !strchr(rp + l + 7, '/')) return 1;   /* the card's own sensors: the card's part above */
            why = 2;
        }
    }
    if (!why) { snprintf(where, wn, "%s", rel); return 0; }   /* (where it sits, for L45: the board's or another device's) */
    snprintf(sk->hwmon, sizeof sk->hwmon, "%s", hw);
    snprintf(sk->adapter, sizeof sk->adapter, "%s", ad);
    sk->why = why;
    {   /* the device folder's name: the hwmon folder's parent's parent (.../0-0040/hwmon/hwmon9) */
        char t[PATH_MAX], *a;
        snprintf(t, sizeof t, "%s", rp);
        if ((a = strrchr(t, '/'))) { *a = 0; if ((a = strrchr(t, '/')) && !strcmp(a, "/hwmon")) { *a = 0; if ((a = strrchr(t, '/'))) copy_text(sk->device, sizeof sk->device, a + 1); } }
    }
    snprintf(p, sizeof p, "%s/sys/class/hwmon/%s/device/driver", root, hw);
    if ((n = readlink(p, drv, sizeof drv - 1)) > 0) {
        drv[n] = 0;
        copy_text(sk->driver, sizeof sk->driver, strrchr(drv, '/') ? strrchr(drv, '/') + 1 : drv);
    }
    be_clean_text(sk->driver);
    be_clean_text(sk->device);
    return 1;
}

static void vrm_sensors(const char *root, be_vrm *v)
{
    static const struct { const char *kind, *unit; double div; } K[] = {
        { "temp", "C", 1000 }, { "fan", "RPM", 1 }, { "in", "V", 1000 }, { "curr", "A", 1000 }, { "power", "W", 1000000 } };
    char dir[300], p[700], chip[40], lb[64], rroot[PATH_MAX] = "", where[PATH_MAX];
    DIR *d, *h;
    struct dirent *e, *f;
    snprintf(dir, sizeof dir, "%s/sys/class/hwmon", root);
    if (root[0] && !realpath(root, rroot)) rroot[0] = 0;
    if (!(d = opendir(dir))) return;
    while ((e = readdir(d)) && v->nsens < BE_MAXSENS) {
        if (strncmp(e->d_name, "hwmon", 5) || strlen(e->d_name) > 12) continue;
        {   /* 3.0 phase 12 triple check: an I2C-attached chip (or one on a graphics card) first, before any of its files */
            be_skip sk = { 0 };
            if (chip_alone(root, rroot, v, e->d_name, &sk, where, sizeof where)) {
                if (sk.hwmon[0] && v->nskip < BE_MAXSENS) v->skip[v->nskip++] = sk;
                continue;
            }
        }
        snprintf(p, sizeof p, "%s/%s/name", dir, e->d_name);
        if (!line_of(p, chip, sizeof chip)) continue;
        /* the graphics cards' own sensors are the cards' part above */
        if (!strcmp(chip, "amdgpu") || !strcmp(chip, "radeon") || !strcmp(chip, "nouveau") || !strcmp(chip, "i915") || !strcmp(chip, "xe")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!(h = opendir(p))) continue;
        while ((f = readdir(h)) && v->nsens < BE_MAXSENS) {
            const char *us = strstr(f->d_name, "_label");
            size_t k, kl;
            long long val;
            if (!us || us[6] || strlen(f->d_name) > 40) continue;
            for (k = 0; k < sizeof K / sizeof K[0]; k++) {
                kl = strlen(K[k].kind);
                if (!strncmp(f->d_name, K[k].kind, kl) && isdigit((unsigned char)f->d_name[kl])) break;
            }
            if (k == sizeof K / sizeof K[0]) continue;
            snprintf(p, sizeof p, "%s/%s/%s", dir, e->d_name, f->d_name);
            if (!line_of(p, lb, sizeof lb) || !be_label_vrm(lb)) continue;
            /* its reading: the same name with _input */
            snprintf(p, sizeof p, "%s/%s/%.*s_input", dir, e->d_name, (int)(us - f->d_name), f->d_name);
            if (!long_of(p, &val)) continue;
            {
                be_sensor *s = &v->s[v->nsens++];
                copy_text(s->chip, sizeof s->chip, chip);
                copy_text(s->label, sizeof s->label, lb);
                snprintf(s->kind, sizeof s->kind, "%s", K[k].kind);
                s->value = (double)val / K[k].div;
                s->unit = K[k].unit;
                s->elsewhere = be_sensor_elsewhere(where, chip);
            }
        }
        closedir(h);
    }
    closedir(d);
    qsort(v->s, (size_t)v->nsens, sizeof v->s[0], sens_cmp);   /* a stable order: the board's, then other devices'; chip, kind, label */
    {   /* and the chips left alone, by folder number */
        int a, b;
        for (a = 1; a < v->nskip; a++)
            for (b = a; b > 0 && atoi(v->skip[b - 1].hwmon + 5) > atoi(v->skip[b].hwmon + 5); b--) { be_skip t = v->skip[b]; v->skip[b] = v->skip[b - 1]; v->skip[b - 1] = t; }
    }
}

void be_vrm_read(const char *root, be_vrm *v)
{
    bc_card cards[BE_MAXCARDS];
    char p[600], b[64];
    int n, i, k;
    memset(v, 0, sizeof *v);
    n = bc_cards_ids(root, cards, BE_MAXCARDS);
    for (i = 0; i < n; i++) {
        be_card *c = &v->c[v->ncards++];
        char dev[400];
        snprintf(c->card, sizeof c->card, "%s", cards[i].card);
        snprintf(c->pci, sizeof c->pci, "%s", cards[i].pci);
        snprintf(c->driver, sizeof c->driver, "%s", cards[i].driver);
        c->vendor = cards[i].vendor_id; c->device = cards[i].device_id; c->revision = cards[i].revision;
        c->sub_vendor = cards[i].sub_vendor; c->sub_device = cards[i].sub_device;
        c->vendor_s = cards[i].vendor;
        c->asleep = cards[i].asleep;
        c->ip[0] = c->ip[1] = c->ip[2] = -1;
        c->fw_after = -1;
        c->vr_c[0] = c->vr_c[1] = c->vr_c[2] = -1;
        dev_dir(root, c->card, dev, sizeof dev);
        if (!strcmp(c->vendor_s, "amd")) for (k = 0; be_fam[k].name; k++) if (be_fam[k].dev == c->device) c->family = be_fam[k].name;
        /* a card the kernel has put to sleep: NOTHING of its device folder is read beyond its ids (the firmware version,
           the IP list and the I2C adapters' names are most likely kept in memory by the driver, but that was not checked:
           the safer way, nothing) */
        if (!strcmp(c->vendor_s, "amd") && !c->asleep) {
            /* the power-management block's IP version (a list the driver keeps in memory: reading it does not wake the card) */
            {
                static const char *const nm[3] = { "major", "minor", "revision" };
                long long x;
                int ok = 1;
                for (k = 0; k < 3; k++) {
                    snprintf(p, sizeof p, "%s/ip_discovery/die/0/MP1/0/%s", dev, nm[k]);
                    if (long_of(p, &x) && x >= 0 && x <= 99) c->ip[k] = (int)x; else ok = 0;
                }
                if (!ok) c->ip[0] = c->ip[1] = c->ip[2] = -1;
            }
            /* the running firmware's version (the driver's copy in memory) */
            snprintf(p, sizeof p, "%s/fw_version/smc_fw_version", dev);
            if (line_of(p, b, sizeof b)) be_fw_decode(b, c->fw_raw, sizeof c->fw_raw, c->fw_ver, sizeof c->fw_ver);
            be_fw_name(c->ip, c->device, c->revision, c->fw_name, sizeof c->fw_name);
            fw_find(root, c);
            buses_of(root, c);
            if (bc_card_asleep(root, c->card)) {   /* asleep since the list was made: its readings are not read, the rest is dropped */
                c->asleep = 1;
                c->ip[0] = c->ip[1] = c->ip[2] = -1;
                c->fw_raw[0] = c->fw_ver[0] = c->fw_name[0] = c->fw_file[0] = c->fw_date[0] = 0;
                c->fw_after = -1;
                c->nbus = 0;
            }
            if (!c->asleep) {
                gt_metrics m;
                unsigned char buf[4096];
                size_t len = 0;
                if (!metrics_of(root, c->card, &m, buf, sizeof buf, &len)) {
                    static const int ix[3] = { GT_M_TEMPERATURE_VRGFX, GT_M_TEMPERATURE_VRSOC, GT_M_TEMPERATURE_VRMEM };
                    for (k = 0; k < 3; k++)
                        if (m.v[ix[k]] != GT_NA) {
                            double t = gt_metric_shown(&m, ix[k], NULL);
                            if (t > 0 && t < 200) c->vr_c[k] = (int)(t + 0.5);
                        }
                }
            }
        }
        c->fact = fact_of(c);
        if (c->fact == BE_FACT_RDNA4) v->rdna4 = 1;
    }
    snprintf(p, sizeof p, "%s/sys/class/dmi/id/board_vendor", root);
    line_of(p, v->board_vendor, sizeof v->board_vendor);
    snprintf(p, sizeof p, "%s/sys/class/dmi/id/board_name", root);
    line_of(p, v->board_name, sizeof v->board_name);
    vrm_sensors(root, v);
}

/* ------------------------------------------------------------------ Exact clock floor / ceiling */
void be_clk_read(const char *root, const char *home, be_clk *k)
{
    bc_card cards[BE_MAXCARDS];
    char p[1200], dbg[400], *txt = NULL;
    struct stat st;
    DIR *d;
    int n, i;
    memset(k, 0, sizeof *k);
    snprintf(p, sizeof p, "%s/proc/sys/kernel/osrelease", root);
    line_of(p, k->kernel, sizeof k->kernel);
    n = bc_cards_ids(root, cards, BE_MAXCARDS);
    for (i = 0; i < n; i++) {
        be_clk_card *c = &k->c[k->ncards++];
        snprintf(c->card, sizeof c->card, "%s", cards[i].card);
        snprintf(c->pci, sizeof c->pci, "%s", cards[i].pci);
        c->amd = !strcmp(cards[i].vendor, "amd");
        c->has_min = c->has_minmax = -1;
    }
    /* 1. the debug folder itself (root only on most systems: stat, and its folder list when it opens) */
    snprintf(dbg, sizeof dbg, "%s/sys/kernel/debug/dri", root);
    snprintf(p, sizeof p, "%s/sys/kernel/debug", root);
    if (stat(p, &st)) k->debugfs = -1;
    else if (!(d = opendir(dbg))) k->debugfs = 0;
    else {
        struct dirent *e;
        k->debugfs = 1;
        while ((e = readdir(d))) {
            /* the folder's own name says which card it is: a minor number (0 = card0, 128 = renderD128) through
               /sys/class/drm, or a PCI address. Nothing inside it is opened (3.0 phase 12 triple check: not even its
               "name" file); the two files are only stat()ed */
            char pci[16] = "", drm[16] = "", rp[PATH_MAX];
            if (e->d_name[0] == '.' || strlen(e->d_name) > 40 || be_dri_folder(e->d_name, drm, sizeof drm, pci, sizeof pci)) continue;
            if (drm[0]) {
                const char *b;
                snprintf(p, sizeof p, "%s/sys/class/drm/%s/device", root, drm);
                if (!realpath(p, rp) || !(b = strrchr(rp, '/')) || !pci_word(b + 1, pci, sizeof pci)) continue;
            }
            if (!pci[0]) continue;
            for (i = 0; i < k->ncards; i++) {
                be_clk_card *c = &k->c[i];
                if (strcasecmp(c->pci, pci) || !c->amd) continue;
                c->look = BE_LOOK_DIRECT;
                snprintf(p, sizeof p, "%s/%s/amdgpu_soft_min_sclk", dbg, e->d_name);
                c->has_min = c->has_min == 1 || !stat(p, &st) ? 1 : 0;
                snprintf(p, sizeof p, "%s/%s/amdgpu_soft_min_max_sclk", dbg, e->d_name);
                c->has_minmax = c->has_minmax == 1 || !stat(p, &st) ? 1 : 0;
            }
        }
        closedir(d);
    }
    /* 2. the list the last Run as root left (srs-root writes names only) */
    if (!home) home = getenv("HOME");
    if (home && home[0] == '/') {
        snprintf(p, sizeof p, "%s/.cache/srs/root/dri-debugfs.txt", home);
        txt = slurp(p, 65536);
    }
    if (txt) {
        char *stt;
        k->rootdata = 1;
        snprintf(p, sizeof p, "%s/.cache/srs/root/collected.txt", home);
        line_of(p, k->rootdata_date, sizeof k->rootdata_date);
        /* older than this start of the PC (/proc/stat btime)? A kernel installed since then may differ */
        snprintf(p, sizeof p, "%s/.cache/srs/root/dri-debugfs.txt", home);
        if (!lstat(p, &st) && S_ISREG(st.st_mode)) {
            snprintf(dbg, sizeof dbg, "%s/proc/stat", root);
            if ((stt = slurp(dbg, 65536))) {
                const char *bt = strstr(stt, "\nbtime ");
                long long b = bt ? atoll(bt + 7) : 0;
                if (b > 0 && (long long)st.st_mtime < b) k->rootdata_old = 1;
                free(stt);
            }
        }
        for (i = 0; i < k->ncards; i++) {
            be_clk_card *c = &k->c[i];
            int a = 0, b = 0;
            if (c->look == BE_LOOK_DIRECT || !c->amd) continue;
            if (be_debugfs_parse(txt, c->pci, &a, &b)) { c->look = BE_LOOK_ROOTDATA; c->has_min = a; c->has_minmax = b; }
        }
        free(txt);
    }
}

/* ------------------------------------------------------------------ Driver power details */
static double num_div(const char *path, double div)
{
    long long v;
    return long_of(path, &v) && v >= 0 ? (double)v / div : -1;
}

/* the line of a driver list that is marked with '*' (the active one), trimmed; "" = none */
static void starred(const char *path, char *out, size_t n, int word)
{
    char *b = slurp(path, 16384), *l;
    if (n) out[0] = 0;
    if (!b) return;
    for (l = b; *l; ) {
        char *e = l + strcspn(l, "\n"), save = *e;
        *e = 0;
        if (strchr(l, '*')) {
            char *s = l, *q;
            while (*s == ' ' || *s == '\t') s++;
            if (word) {   /* "1 3D_FULL_SCREEN*:" -> "3D_FULL_SCREEN" */
                char *st = strchr(s, '*');
                while (st > s && st[-1] != ' ' && st[-1] != '\t') st--;
                s = st;
                s[strcspn(s, "*: \t")] = 0;
            }
            for (q = s; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q == 0x7f) *q = ' ';
            be_clean_text(s);
            copy_text(out, n, s);
            break;
        }
        *e = save;
        l = *e ? e + 1 : e;
    }
    free(b);
}

void be_pwr_read(const char *root, be_pwr *pw)
{
    bc_card cards[BE_MAXCARDS];
    int n, i, k;
    memset(pw, 0, sizeof *pw);
    n = bc_cards_ids(root, cards, BE_MAXCARDS);
    for (i = 0; i < n; i++) {
        be_pwr_card *c = &pw->c[pw->ncards++];
        char dev[400], hw[600] = "", p[800];
        DIR *d;
        struct dirent *e;
        snprintf(c->card, sizeof c->card, "%s", cards[i].card);
        snprintf(c->pci, sizeof c->pci, "%s", cards[i].pci);
        c->amd = !strcmp(cards[i].vendor, "amd");
        c->asleep = cards[i].asleep;
        c->throttle = c->indep_throttle = -1;
        for (k = 0; k < 2; k++) c->p_cap[k] = c->p_def[k] = c->p_min[k] = c->p_max[k] = c->p_now[k] = -1;
        if (!c->amd || c->asleep) continue;   /* never woken; NVIDIA / Intel: not in this version */
        if (bc_card_asleep(root, c->card)) { c->asleep = 1; continue; }   /* asleep since the list was made: not read */
        c->read = 1;
        dev_dir(root, c->card, dev, sizeof dev);
        snprintf(p, sizeof p, "%s/hwmon", dev);
        if ((d = opendir(p))) {
            while ((e = readdir(d)))
                if (!strncmp(e->d_name, "hwmon", 5) && strlen(e->d_name) < 16) { snprintf(hw, sizeof hw, "%s/hwmon/%s", dev, e->d_name); break; }
            closedir(d);
        }
        if (hw[0]) {
            for (k = 0; k < 2; k++) {
                snprintf(p, sizeof p, "%s/power%d_label", hw, k + 1);  line_of(p, c->p_label[k], sizeof c->p_label[k]);
                snprintf(p, sizeof p, "%s/power%d_cap", hw, k + 1);    c->p_cap[k] = num_div(p, 1e6);
                snprintf(p, sizeof p, "%s/power%d_cap_default", hw, k + 1); c->p_def[k] = num_div(p, 1e6);
                snprintf(p, sizeof p, "%s/power%d_cap_min", hw, k + 1); c->p_min[k] = num_div(p, 1e6);
                snprintf(p, sizeof p, "%s/power%d_cap_max", hw, k + 1); c->p_max[k] = num_div(p, 1e6);
                snprintf(p, sizeof p, "%s/power%d_average", hw, k + 1); c->p_now[k] = num_div(p, 1e6);
                if (c->p_now[k] < 0) { snprintf(p, sizeof p, "%s/power%d_input", hw, k + 1); c->p_now[k] = num_div(p, 1e6); }
            }
            for (k = 1; k <= 4 && c->ntemp < 4; k++) {
                int t = c->ntemp;
                snprintf(p, sizeof p, "%s/temp%d_input", hw, k);
                c->t_now[t] = num_div(p, 1000);
                if (c->t_now[t] < 0) continue;
                snprintf(p, sizeof p, "%s/temp%d_label", hw, k);
                if (!line_of(p, c->t_label[t], sizeof c->t_label[t]) || !c->t_label[t][0]) snprintf(c->t_label[t], sizeof c->t_label[t], "temp%d", k);
                snprintf(p, sizeof p, "%s/temp%d_crit", hw, k);      c->t_crit[t] = num_div(p, 1000);
                snprintf(p, sizeof p, "%s/temp%d_emergency", hw, k); c->t_emerg[t] = num_div(p, 1000);
                c->ntemp++;
            }
        }
        if (bc_card_asleep(root, c->card)) {   /* asleep in the meantime: the rest is not read (what was read is dropped) */
            be_pwr_card keep = *c;
            memset(c, 0, sizeof *c);
            memcpy(c->card, keep.card, sizeof c->card);
            memcpy(c->pci, keep.pci, sizeof c->pci);
            c->amd = 1;
            c->asleep = 1;
            c->throttle = c->indep_throttle = -1;
            for (k = 0; k < 2; k++) c->p_cap[k] = c->p_def[k] = c->p_min[k] = c->p_max[k] = c->p_now[k] = -1;
            continue;
        }
        snprintf(p, sizeof p, "%s/power_dpm_force_performance_level", dev);
        line_of(p, c->perf_level, sizeof c->perf_level);
        snprintf(p, sizeof p, "%s/pp_power_profile_mode", dev);
        starred(p, c->profile, sizeof c->profile, 1);
        snprintf(p, sizeof p, "%s/pp_dpm_sclk", dev);
        starred(p, c->sclk, sizeof c->sclk, 0);
        snprintf(p, sizeof p, "%s/pp_dpm_mclk", dev);
        starred(p, c->mclk, sizeof c->mclk, 0);
        {
            gt_metrics m;
            unsigned char buf[4096];
            size_t len = 0;
            snprintf(c->limited, sizeof c->limited, "not reported");
            if (!metrics_of(root, c->card, &m, buf, sizeof buf, &len)) {
                bl_limited(buf, len, c->limited, sizeof c->limited, c->reasons, sizeof c->reasons);
                if (m.v[GT_M_THROTTLE_STATUS] != GT_NA) c->throttle = m.v[GT_M_THROTTLE_STATUS];
                if (m.v[GT_M_INDEP_THROTTLE_STATUS] != GT_NA) c->indep_throttle = m.v[GT_M_INDEP_THROTTLE_STATUS];
                if ((c->metrics = malloc(16384))) { c->metrics[0] = 0; gt_metrics_text(&m, c->metrics, 16384); }
            }
        }
    }
}

void be_pwr_free(be_pwr *p)
{
    int i;
    for (i = 0; i < p->ncards; i++) { free(p->c[i].metrics); p->c[i].metrics = NULL; }
}

/* ------------------------------------------------------------------ JSON */
static void js(FILE *f, const char *s)
{
    size_t n = (s ? strlen(s) : 0) * 6 + 1;
    char *b = malloc(n);
    if (!b) { fputs("null", f); return; }
    gt_json_escape(b, n, s ? s : "");
    fprintf(f, "\"%s\"", b);
    free(b);
}
static void jnum(FILE *f, double v) { if (v < 0) fputs("null", f); else fprintf(f, "%.3f", v); }

/* {"warning":"<the whole warning>" - the object's first member */
static void json_warn(FILE *f)
{
    char b[8192];
    const char *h, *t;
    size_t o = 0;
    int i;
    fputs("{\"warning\":", f);
    o += (size_t)snprintf(b + o, sizeof b - o, "%s. %s.", BE_WARN_TITLE, BE_WARN_HEAD);
    for (i = 0; (t = be_warn_par(i, &h)) && o < sizeof b; i++) o += (size_t)snprintf(b + o, sizeof b - o, " %s %s", h, t);
    if (o < sizeof b) snprintf(b + o, sizeof b - o, " %s", BE_WARN_LAST);
    js(f, b);
}

void be_vrm_json_off(FILE *f)
{
    json_warn(f);
    fputs(",\"page\":\"vrm\",\"expert_pages\":false,\"error\":\"expert-pages-off\",\"message\":\"The expert GPU pages are off, so nothing "
          "is shown. Turn them on with: sysreport-search burner expert on\"}\n", f);
}

void be_vrm_json(FILE *f, const be_vrm *v, int expert_on)
{
    int i, k;
    json_warn(f);
    fprintf(f, ",\"page\":\"vrm\",\"expert_pages\":%s,\"read_only\":true,\"i2c_traffic\":\"none\",\"cards\":[", expert_on ? "true" : "false");
    for (i = 0; i < v->ncards; i++) {
        const be_card *c = &v->c[i];
        fprintf(f, "%s{\"card\":", i ? "," : ""); js(f, c->card);
        fputs(",\"pci\":", f); js(f, c->pci);
        fprintf(f, ",\"vendor\":\"%s\",\"ids\":\"%04x:%04x\",\"revision\":\"%02x\",\"asleep\":%s,\"family\":", c->vendor_s, c->vendor, c->device,
                c->revision, c->asleep ? "true" : "false");
        if (c->family) js(f, c->family); else fputs("null", f);
        if (c->ip[0] >= 0) fprintf(f, ",\"firmware_block\":\"%d.%d.%d\"", c->ip[0], c->ip[1], c->ip[2]); else fputs(",\"firmware_block\":null", f);
        fputs(",\"firmware_running\":", f); if (c->fw_ver[0]) js(f, c->fw_ver); else fputs("null", f);
        fputs(",\"firmware_raw\":", f); if (c->fw_raw[0]) js(f, c->fw_raw); else fputs("null", f);
        fputs(",\"firmware_file\":", f); if (c->fw_name[0]) js(f, c->fw_name); else fputs("null", f);
        fputs(",\"firmware_found\":", f); if (c->fw_file[0]) js(f, c->fw_file); else fputs("null", f);
        fputs(",\"firmware_date\":", f); if (c->fw_date[0]) js(f, c->fw_date); else fputs("null", f);
        /* true: dated on or after 2025-12-01; false: before 2025-11-19; null: not found, between the two (not known), or a date no
           such file can have (before 2025, the clock's zero, in the future: firmware_date_usable false) */
        fprintf(f, ",\"firmware_after_nov_2025\":%s,\"firmware_date_usable\":%s", c->fw_after == BE_FW_AFTER ? "true" : c->fw_after == BE_FW_BEFORE ? "false" : "null",
                c->fw_after == BE_FW_NODATE ? "false" : c->fw_date[0] ? "true" : "null");
        fprintf(f, ",\"facts\":\"%s\",\"fact_text\":", c->fact == BE_FACT_RDNA4 ? "rdna4" : c->fact == BE_FACT_RDNA4_KICKER ? "rdna4-kicker" : c->fact == BE_FACT_ASLEEP ? "asleep" :
                c->fact == BE_FACT_NOT_AMD ? "not-amd" : "none");
        js(f, be_fact_text(c));
        fputs(",\"firmware_i2c_buses\":[", f);
        for (k = 0; k < c->nbus; k++) { if (k) fputc(',', f); fputs("{\"name\":", f); js(f, c->bus[k]); fputs(",\"adapter\":", f); js(f, c->bus_dev[k]); fputs(",\"opened\":false}", f); }
        fputs("],\"regulator_temperatures_c\":{", f);
        {
            static const char *const nm[3] = { "gfx", "soc", "memory" };
            for (k = 0; k < 3; k++) { fprintf(f, "%s\"%s\":", k ? "," : "", nm[k]); if (c->vr_c[k] >= 0) fprintf(f, "%d", c->vr_c[k]); else fputs("null", f); }
        }
        fputs("},\"regulator_controller\":\"not known to SRS (it never asks the chip)\"}", f);
    }
    fputs("],\"board\":{\"vendor\":", f); js(f, v->board_vendor);
    fputs(",\"name\":", f); js(f, v->board_name);
    fputs(",\"regulator_controller\":\"not known to SRS\",\"sensors\":[", f);
    for (i = 0; i < v->nsens; i++) {
        fprintf(f, "%s{\"chip\":", i ? "," : ""); js(f, v->s[i].chip);
        fputs(",\"label\":", f); js(f, v->s[i].label);
        fprintf(f, ",\"kind\":\"%s\",\"value\":%.3f,\"unit\":\"%s\",\"on_board\":%s}", v->s[i].kind, v->s[i].value, v->s[i].unit,
                v->s[i].elsewhere ? "false" : "true");   /* (RTM review L45: false = another device's, a USB device or a power supply) */
    }
    fputs("],\"not_read\":[", f);   /* chips on an I2C bus or on a graphics card: nothing of them is read */
    for (i = 0; i < v->nskip; i++) {
        fprintf(f, "%s{\"hwmon\":", i ? "," : ""); js(f, v->skip[i].hwmon);
        fputs(",\"driver\":", f); if (v->skip[i].driver[0]) js(f, v->skip[i].driver); else fputs("null", f);
        fputs(",\"device\":", f); if (v->skip[i].device[0]) js(f, v->skip[i].device); else fputs("null", f);
        fputs(",\"bus\":", f); if (v->skip[i].adapter[0]) js(f, v->skip[i].adapter); else fputs("null", f);
        fprintf(f, ",\"why\":\"%s\"}", v->skip[i].why == 1 ? "on an I2C bus" : v->skip[i].why == 3 ? "on USB" : "part of a graphics card");
    }
    fputs("]}}\n", f);
}

void be_clk_json(FILE *f, const be_clk *k)
{
    int i;
    fputs("{\"page\":\"clock-limits\",\"read_only\":true,\"kernel\":", f); js(f, k->kernel);
    fprintf(f, ",\"debug_folder\":\"%s\",\"root_data\":%s,\"root_data_before_this_boot\":%s,\"root_data_date\":",
            k->debugfs == 1 ? "readable" : k->debugfs == 0 ? "root only" : "not there", k->rootdata ? "true" : "false", k->rootdata_old ? "true" : "false");
    if (k->rootdata_date[0]) js(f, k->rootdata_date); else fputs("null", f);
    fputs(",\"cards\":[", f);
    for (i = 0; i < k->ncards; i++) {
        const be_clk_card *c = &k->c[i];
        fprintf(f, "%s{\"card\":", i ? "," : ""); js(f, c->card);
        fputs(",\"pci\":", f); js(f, c->pci);
        fprintf(f, ",\"amd\":%s,\"looked\":\"%s\",\"amdgpu_soft_min_sclk\":%s,\"amdgpu_soft_min_max_sclk\":%s,\"patched\":%s}", c->amd ? "true" : "false",
                c->look == BE_LOOK_DIRECT ? "now" : c->look == BE_LOOK_ROOTDATA ? "root data" : "no",
                c->has_min == 1 ? "true" : c->has_min == 0 ? "false" : "null", c->has_minmax == 1 ? "true" : c->has_minmax == 0 ? "false" : "null",
                c->has_min == 1 || c->has_minmax == 1 ? "true" : c->has_min == 0 && c->has_minmax == 0 ? "false" : "null");
    }
    fputs("]}\n", f);
}

void be_pwr_json(FILE *f, const be_pwr *p)
{
    int i, k;
    fputs("{\"page\":\"power-details\",\"read_only\":true,\"cards\":[", f);
    for (i = 0; i < p->ncards; i++) {
        const be_pwr_card *c = &p->c[i];
        fprintf(f, "%s{\"card\":", i ? "," : ""); js(f, c->card);
        fputs(",\"pci\":", f); js(f, c->pci);
        fprintf(f, ",\"amd\":%s,\"asleep\":%s,\"read\":%s", c->amd ? "true" : "false", c->asleep ? "true" : "false", c->read ? "true" : "false");
        if (c->read) {
            fputs(",\"limited_by\":", f); js(f, c->limited);
            fputs(",\"reasons\":", f); js(f, c->reasons);
            if (c->throttle >= 0) fprintf(f, ",\"throttle_status\":\"0x%llx\"", (unsigned long long)c->throttle); else fputs(",\"throttle_status\":null", f);
            if (c->indep_throttle >= 0) fprintf(f, ",\"indep_throttle_status\":\"0x%llx\"", (unsigned long long)c->indep_throttle); else fputs(",\"indep_throttle_status\":null", f);
            fputs(",\"power\":[", f);
            for (k = 0; k < 2; k++) {
                fprintf(f, "%s{\"label\":", k ? "," : ""); js(f, c->p_label[k]);
                fputs(",\"limit_w\":", f); jnum(f, c->p_cap[k]); fputs(",\"factory_w\":", f); jnum(f, c->p_def[k]);
                fputs(",\"lowest_w\":", f); jnum(f, c->p_min[k]); fputs(",\"highest_w\":", f); jnum(f, c->p_max[k]);
                fputs(",\"now_w\":", f); jnum(f, c->p_now[k]); fputc('}', f);
            }
            fputs("],\"temperatures\":[", f);
            for (k = 0; k < c->ntemp; k++) {
                fprintf(f, "%s{\"label\":", k ? "," : ""); js(f, c->t_label[k]);
                fputs(",\"now_c\":", f); jnum(f, c->t_now[k]); fputs(",\"critical_c\":", f); jnum(f, c->t_crit[k]);
                fputs(",\"emergency_c\":", f); jnum(f, c->t_emerg[k]); fputc('}', f);
            }
            fputs("],\"performance_level\":", f); js(f, c->perf_level);
            fputs(",\"power_profile\":", f); js(f, c->profile);
            fputs(",\"core_clock_level\":", f); js(f, c->sclk);
            fputs(",\"memory_clock_level\":", f); js(f, c->mclk);
            fputs(",\"gpu_metrics\":", f); if (c->metrics) js(f, c->metrics); else fputs("null", f);
        }
        fputc('}', f);
    }
    fputs("]}\n", f);
}
