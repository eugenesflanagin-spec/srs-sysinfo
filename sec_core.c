/* sec_core.c - section registry, output helpers, text backend, -save, data helpers.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* strcasestr */
#endif
#include "sec.h"
#include "runenv.h"
#include "srs.h"

#include <ctype.h>
#include <stdarg.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <pwd.h>

/* ======================================================================
 * output helpers
 * ====================================================================== */
void so_tabs(srs_out *o, const int *px, int n) { o->tabs(o, px, n); }

/* ======================================================================
 * redaction ("-save --redact", GUI Options > Redact identifiers in saved reports)
 *
 * Two layers, applied to every piece of text a producer emits:
 *  1. patterns: MAC addresses keep their vendor prefix (aa:bb:cc:XX:XX:XX), UUIDs become
 *     XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX;
 *  2. values: the identifiers this PC actually has (DMI serials / UUID, disk / NVMe / USB / monitor
 *     serials, WWNs, file-system and partition IDs, GPU unique_id, Thunderbolt unique_id, boot and
 *     machine ID, host name) are collected once and masked wherever they appear.
 * Masking keeps the length (letters and digits become X) so columns stay aligned.
 * ====================================================================== */
int srs_redact;

static char **g_rx;          /* identifier values, longest first */
static int g_nrx, g_caprx;
static void rx_push(const char *b);

static void rx_add(const char *v)
{
    char b[256];
    size_t l, i, digits = 0, same = 1;
    int k;
    static const char *const junk[] = { "default string", "to be filled", "not specified", "not available", "none", "unknown",
                                        "system serial number", "0123456789", "chassis serial", "base board serial", "n/a", NULL };
    if (!v) return;
    while (*v == ' ' || *v == '\t') v++;
    snprintf(b, sizeof b, "%s", v);
    l = strlen(b);
    while (l && (b[l - 1] == ' ' || b[l - 1] == '\n' || b[l - 1] == '\r' || b[l - 1] == '\t')) b[--l] = 0;
    if (l < 5) return;
    for (i = 0; i < l; i++) { digits += isdigit((unsigned char)b[i]) != 0; if (b[i] != b[0]) same = 0; }
    if (same || (digits == l && l < 8)) return;
    {   /* long zero-padded small numbers ("0000000000000001", "000000001537") are placeholder serials that cheap USB chips report,
           not identifiers; masking them would blank the same digits in register values, counters and dumps */
        size_t z = 0;
        while (z < l && b[z] == '0') z++;
        if (digits == l && l >= 12 && z * 2 >= l && l - z <= 4) return;   /* 12+: never a monitor's 8-digit EDID serial */
    }
    {   /* USB root hubs report their PCI address as "serial": that is a location, not an identifier */
        unsigned a, b2, c2, d;
        char e;
        if (sscanf(b, "%4x:%2x:%2x.%1x%c", &a, &b2, &c2, &d, &e) == 4 || strstr(b, "_hcd")) return;
    }
    for (k = 0; junk[k]; k++) if (strcasestr(b, junk[k])) return;
    rx_push(b);
    /* 4.3.2: the forms SRS or another program prints the same value in */
    if (l == 16 && strspn(b, "0123456789ABCDEFabcdef") == 16) {   /* an NTFS volume ID: Windows' short serial, its low half (vol_serial) */
        char h[10];
        snprintf(h, sizeof h, "%.4s-%.4s", b + 8, b + 12);
        rx_push(h);
    }
    if ((!strncmp(b, "eui.", 4) || !strncmp(b, "naa.", 4)) && l >= 16) rx_push(b + 4);   /* a WWN without its prefix */
}

static void rx_push(const char *b)
{
    int k;
    for (k = 0; k < g_nrx; k++) if (!strcmp(g_rx[k], b)) return;
    if (g_nrx == g_caprx) {
        char **n = realloc(g_rx, sizeof *g_rx * (size_t)(g_caprx ? g_caprx * 2 : 64));
        if (!n) return;
        g_rx = n;
        g_caprx = g_caprx ? g_caprx * 2 : 64;
    }
    g_rx[g_nrx++] = strdup(b);
}

static void rx_file(const char *path) { char b[256]; if (rd_str(path, b, sizeof b)) rx_add(b); }

static void rx_glob(const char *dir, const char *file)
{
    char **nm, p[1024];
    int n = dir_list(dir, &nm), i;
    for (i = 0; i < n; i++) { snprintf(p, sizeof p, "%s/%s/%s", dir, nm[i], file); rx_file(p); }
    dir_free(nm, n);
}

/* EDID numeric serial (bytes 12..15). 4.2.1: filler values identify nothing and are not listed: 0 (no serial), 1, and the
   same byte four times (0x01010101, 0xFFFFFFFF ...), which many monitors carry; listed, every "00000001" / "01010101" that
   stands alone in a report was blanked. Any other value is listed, small ones too (an 8-digit "0000NNNN" is a real serial).
   The decimal form is listed as well, but rx_add drops it below 8 digits (a serial under 10,000,000): SRS never prints the
   decimal form (the monitor page shows "0x%08X", sec_gpu.c), and listing short numbers would blank ordinary values */
static void rx_edid_sn(unsigned sn)
{
    char b[32];
    unsigned b0 = sn & 0xFF;
    if (sn <= 1 || sn == (b0 | b0 << 8 | b0 << 16 | b0 << 24)) return;
    snprintf(b, sizeof b, "%08X", sn); rx_add(b);
    snprintf(b, sizeof b, "%u", sn); rx_add(b);
}

/* EDID: numeric serial (bytes 12..15) and the 0xFF "monitor serial" descriptor, from the <connector>/edid files in drm
   (/sys/class/drm; a test's made-up folder, rx_build) */
static void rx_edid(const char *drm)
{
    char **nm, p[1024];
    int n = dir_list(drm, &nm), i, k;
    for (i = 0; i < n; i++) {
        unsigned char e[256];
        size_t got;
        FILE *f;
        snprintf(p, sizeof p, "%s/%s/edid", drm, nm[i]);
        if (!(f = fopen(p, "rb"))) continue;
        got = fread(e, 1, sizeof e, f);
        fclose(f);
        if (got < 128) continue;
        rx_edid_sn(e[12] | e[13] << 8 | e[14] << 16 | (unsigned)e[15] << 24);
        for (k = 54; k + 18 <= 126; k += 18)
            if (!e[k] && !e[k + 1] && e[k + 3] == 0xFF) {
                char b[16];
                int j;
                memcpy(b, e + k + 5, 13);
                b[13] = 0;
                for (j = 0; b[j]; j++) if (b[j] == '\n') b[j] = 0;
                rx_add(b);
            }
    }
    dir_free(nm, n);
}

/* udev database: every *SERIAL*, *UUID* and WWN property (block devices, USB, +dmi:id DIMMs) */
static void rx_udev(void)
{
    char **nm, p[1024];
    int n = dir_list("/run/udev/data", &nm), i;
    for (i = 0; i < n; i++) {
        char *t, *l, *save = NULL;
        snprintf(p, sizeof p, "/run/udev/data/%s", nm[i]);
        if (rd_all(p, &t) < 0) continue;
        for (l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
            char *eq;
            if (strncmp(l, "E:", 2) || !(eq = strchr(l, '='))) continue;
            *eq = 0;
            /* ID_SERIAL / ID_USB_SERIAL are "Vendor_Model_serial": only their *_SHORT part is the identifier */
            if (strstr(l, "SERIAL_SHORT") || strstr(l, "SERIAL_NUMBER") || strstr(l, "UUID") || strstr(l, "WWN"))
                rx_add(eq + 1);
        }
        free(t);
    }
    dir_free(nm, n);
}

/* root cache: dmidecode "Serial Number:" / "UUID:" / "Asset Tag:" lines */
static void rx_dmidecode(void)
{
    char p[1200];   /* not so_root_file: its one buffer may hold the path of the item being written right now */
    char *t, *l, *save = NULL;
    if (!so_root_path("dmidecode.txt", p, sizeof p) || rd_all(p, &t) < 0) return;
    for (l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char *c = strchr(l, ':');
        while (*l == ' ' || *l == '\t') l++;
        if (c && (!strncmp(l, "Serial Number:", 14) || !strncmp(l, "UUID:", 5) || !strncmp(l, "Asset Tag:", 10))) rx_add(c + 1);
    }
    free(t);
}

static int rx_cmp(const void *a, const void *b) { return (int)strlen(*(char *const *)b) - (int)strlen(*(char *const *)a); }
/* longest first; g_rxfit[n] = the first value of at most n characters (a longer one cannot be in a text of n: values are
   below 256 characters, rx_push's callers). Same threads as g_rx: whoever renders */
static int g_rxfit[256];
static void rx_sort(void)
{
    int k = 0, n;
    if (g_nrx) qsort(g_rx, (size_t)g_nrx, sizeof *g_rx, rx_cmp);
    for (n = 255; n >= 0; n--) {
        while (k < g_nrx && strlen(g_rx[k]) > (size_t)n) k++;
        g_rxfit[n] = k;
    }
}

/* 4.3.2: the host name in every form a report can hold: as it is, its first part ("pc" of "pc.example.org"), and both in
   capitals as NetBIOS writes them (at most 15 characters). A form in capitals is listed from 4 characters on: a PC named
   "pc" must not blank the word "PC" everywhere ([dns-names] hides its NetBIOS line itself) */
static void rx_host(const char *host)
{
    char s[256], up[256];
    int pass;
    if (strlen(host) < 2 || !strcmp(host, "localhost")) return;
    /* short host names skip rx_add's length filter; like every value they are only masked as a
       whole word, so a host named "PC1" is masked in "\\\\PC1" but not in "PC10" */
    rx_push(host);
    snprintf(s, sizeof s, "%s", host);
    s[strcspn(s, ".")] = 0;
    if (strlen(s) < 2 || !strcmp(s, "localhost")) return;
    rx_push(s);
    for (pass = 0; pass < 2; pass++) {
        size_t i;
        for (i = 0; s[i]; i++) up[i] = (char)toupper((unsigned char)s[i]);
        up[i] = 0;
        if (pass) up[15] = 0;
        if (i >= 4 && (!pass || i > 15)) rx_push(up);
        for (i = 0; s[i]; i++) up[i] = (char)tolower((unsigned char)s[i]);
        up[i] = 0;
        if (i >= 4) rx_push(up);
    }
}

static double rx_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static int g_rx_ok;          /* the list has been read ... */
static double g_rx_t;        /* ... at this time */
#define RX_MAX_AGE 5.0       /* seconds: older, and it is read again before it is used */

void srs_redact_refresh(void) { g_rx_ok = 0; }

/* 4.3.2: read again when asked to (each save and copy) or when old; until then the window read the list once, so a serial
   that came later (Run as root, a drive plugged in) was not hidden. Values are only ever added */
static void rx_build(void)
{
    static const char *const dmi[] = { "product_serial", "board_serial", "chassis_serial", "product_uuid", "board_asset_tag", "chassis_asset_tag", NULL };
    char p[256], host[256];
    int i;
    if (g_rx_ok && rx_now() - g_rx_t < RX_MAX_AGE) return;
    g_rx_ok = 1;
    g_rx_t = rx_now();
    {   /* tests (SRS_TESTING=1 only): SRS_TEST_REDACT_IDS="a,b" adds identifiers, as if the PC had reported them.
           4.2.1: SRS_TEST_REDACT_ROOT=/abs/dir is a made-up PC: the list holds only those identifiers and the monitors'
           serials from dir/sys/class/drm/<connector>/edid - nothing of this PC is read (no DMI, disk, USB, udev, EDID,
           machine or boot ID, host name), so a test's result never depends on the PC it runs on */
        const char *t = getenv("SRS_TESTING"), *ids = getenv("SRS_TEST_REDACT_IDS"), *root = getenv("SRS_TEST_REDACT_ROOT");
        int test = t && !strcmp(t, "1");
        if (test && ids && *ids) {
            char buf[1024], *sv = NULL, *tok;
            snprintf(buf, sizeof buf, "%s", ids);
            for (tok = strtok_r(buf, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) rx_add(tok);
        }
        if (test && root && root[0] == '/') {
            const char *th = getenv("SRS_TEST_REDACT_HOST");
            snprintf(p, sizeof p, "%s/sys/class/drm", root);
            rx_edid(p);
            if (th) rx_host(th);
            if (getenv("SRS_TEST_REDACT_DMI")) rx_dmidecode();   /* and the made-up root cache under $HOME */
            rx_sort();
            return;
        }
    }
    for (i = 0; dmi[i]; i++) { snprintf(p, sizeof p, "/sys/class/dmi/id/%s", dmi[i]); rx_file(p); }
    rx_dmidecode();
    rx_glob("/sys/block", "device/serial");
    rx_glob("/sys/block", "device/wwid");
    rx_glob("/sys/class/nvme", "serial");
    rx_glob("/sys/bus/usb/devices", "serial");
    rx_glob("/sys/class/drm", "device/unique_id");
    rx_glob("/sys/bus/thunderbolt/devices", "unique_id");
    rx_glob("/sys/class/power_supply", "serial_number");
    rx_glob("/sys/class/input", "uniq");
    {
        static const char *const dirs[] = { "/dev/disk/by-uuid", "/dev/disk/by-partuuid", NULL };
        int d;
        for (d = 0; dirs[d]; d++) {
            char **nm;
            int n = dir_list(dirs[d], &nm), k;
            for (k = 0; k < n; k++) rx_add(nm[k]);
            dir_free(nm, n);
        }
    }
    rx_udev();
    rx_edid("/sys/class/drm");
    rx_file("/proc/sys/kernel/random/boot_id");
    rx_file("/etc/machine-id");
    if (!gethostname(host, sizeof host)) { host[sizeof host - 1] = 0; rx_host(host); }
    rx_sort();
    g_rx_t = rx_now();
}

static int hx(char c) { return isxdigit((unsigned char)c) != 0; }
static int an(char c) { return isalnum((unsigned char)c) != 0; }
/* letters and digits, and every byte of a letter outside ASCII, become X */
static void mask(char *p, size_t n) { size_t i; for (i = 0; i < n; i++) if (an(p[i]) || (unsigned char)p[i] >= 0x80) p[i] = 'X'; }

/* 4.3 final review (X8): systemd writes a '-' inside a unit name as the four characters \x2d ("luks\x2d<UUID>", a MAC in a
   device unit); the journal's JSON doubles that backslash and tj_text gives it back as one, so this is what the text holds.
   esc_at: such an escape begins at c[k]. esc_before: one ends right in front of c[i] (a word starts after it) */
static int esc_at(const char *c, size_t k, size_t l) { return k + 4 <= l && c[k] == '\\' && c[k + 1] == 'x' && c[k + 2] == '2' && (c[k + 3] == 'd' || c[k + 3] == 'D'); }
static int esc_before(const char *c, size_t i) { return i >= 4 && esc_at(c, i - 4, i); }

/* MAC: six hex pairs with the same ':' or '-' separator (the '-' also as \x2d, X8), not part of a longer run.
   Returns its length (17, or 37 with escaped separators), 0 = no MAC here; *sl = the separator's length */
static size_t is_mac(const char *c, size_t i, size_t l, size_t *sl)
{
    size_t n, k = i;
    int g, esc;
    char sep;
    if (i + 17 > l || !hx(c[i]) || !hx(c[i + 1])) return 0;
    esc = esc_at(c, i + 2, l);
    sep = c[i + 2];
    if (!esc && sep != ':' && sep != '-' && sep != '_') return 0;
    n = esc ? 4 : 1;
    if (i + 12 + 5 * n > l) return 0;
    for (g = 0; g < 6; g++) {
        if (!hx(c[k]) || !hx(c[k + 1])) return 0;
        k += 2;
        if (g < 5) { if (esc ? !esc_at(c, k, l) : c[k] != sep) return 0; k += n; }
    }
    if (!esc && sep == '_') {   /* 4.3.2: Bluetooth names (bluez_output.AA_BB_CC_DD_EE_FF.1, dev_AA_BB_...): no seventh pair on either side */
        if (i && hx(c[i - 1])) return 0;
        if (i >= 3 && c[i - 1] == '_' && hx(c[i - 2]) && hx(c[i - 3]) && (i == 3 || !an(c[i - 4]))) return 0;
        if (k < l && an(c[k])) return 0;
        if (k + 3 <= l && c[k] == '_' && hx(c[k + 1]) && hx(c[k + 2]) && (k + 3 == l || !an(c[k + 3]))) return 0;
        *sl = 1;
        return k - i;
    }
    /* in front: no hex digit and not the separator; an escaped '-' in front of a ':' or '-' MAC is a word start */
    if (esc ? i && (hx(c[i - 1]) || esc_before(c, i)) : i && (hx(c[i - 1]) || c[i - 1] == sep) && !esc_before(c, i)) return 0;
    if (k < l && (hx(c[k]) || (esc ? esc_at(c, k, l) : c[k] == sep))) return 0;
    *sl = n;
    return k - i;
}

/* 4.3.2: longer runs of pairs that hold a MAC address: a DHCP client ID or DUID (7, 10, 15, 19), a PCIe Device Serial
   Number or a Fibre Channel name (8), MAC= of a firewall log line (14), an InfiniBand address (20). Returns the number of
   pairs, 0 = none here; 16 (an MD5 sum) and more than 20 (a SHA-256 fingerprint) are left alone */
static int pair_run(const char *c, size_t i, size_t l)
{
    size_t k = i;
    int n = 0;
    char sep;
    if (i + 20 > l || !hx(c[i]) || !hx(c[i + 1]) || ((sep = c[i + 2]) != ':' && sep != '-')) return 0;
    if (i && (an(c[i - 1]) || c[i - 1] == sep)) return 0;
    for (;;) {
        if (k + 2 > l || !hx(c[k]) || !hx(c[k + 1])) return 0;
        n++;
        k += 2;
        if (k >= l || c[k] != sep) break;
        k++;
    }
    if (k < l && an(c[k])) return 0;
    return n >= 7 && n <= 20 && n != 16 ? n : 0;
}

/* 4.3.2: identifiers known by the text in front of them, because what follows has no shape of its own. has: the bytes that
   are in c; every label below holds one of the four, so a text without them (most table cells) is done at once */
static int mask_labelled(char *c, const unsigned char *has)
{
    static const char *const line[] = { "WWN Device Id:", "IEEE EUI-64:", "Logical Unit id:", "SAS address =", NULL };   /* smartctl, in groups */
    int k, hit = 0;
    char *p;
    if (!has[':'] && !has['='] && !has['\t'] && !has['-'] && !has['.']) return 0;
    if (has[':'] || has['=']) for (k = 0; line[k]; k++)
        for (p = c; (p = strcasestr(p, line[k])); ) {
            size_t n;
            p += strlen(line[k]);
            n = strcspn(p, "\n");
            mask(p, n);
            p += n;
            hit = 1;
        }
    /* rows as the window's Copy has them ("label<tab>value"): the names on DNS Names, hidden there in a saved report
       (s_dns_names); the drive's serial in smartctl's text, which may differ from the one a USB bridge gives */
    for (p = c; p && *p; p = (p = strchr(p, '\n')) ? p + 1 : NULL) {
        static const char *const row[] = { "NetBIOS Name\t", "Legacy Account Name\t", "Full Name (GECOS)\t", "/etc/hostname\t", "StaticHostname\t",
                                           "PrettyHostname\t", "Location (hostnamectl)\t", "Serial Number:", "Serial number:", NULL };
        for (k = 0; row[k]; k++)
            if (!strncmp(p, row[k], strlen(row[k]))) {
                char *v = p + strlen(row[k]);
                mask(v, strcspn(v, k == 1 ? "\\\n" : "\n"));   /* NAME\login: the login name stays */
                hit = 1;
                break;
            }
    }
    /* device-mapper: CRYPT-<type>-<the LUKS UUID without dashes>-<name>, LVM-<the group's and the volume's ID> */
    for (p = c; (p = strstr(p, "CRYPT-")); ) {
        size_t n;
        p += 6;
        while (isalnum((unsigned char)*p)) p++;
        if (*p != '-') continue;
        n = strspn(++p, "0123456789abcdefABCDEF");
        if (n == 32 && !an(p[n])) { mask(p, n); p += n; hit = 1; }
    }
    for (p = c; (p = strstr(p, "LVM-")); ) {
        size_t n = 0;
        p += 4;
        while (an(p[n])) n++;
        if (n >= 32) { mask(p, n); hit = 1; }
        p += n;
    }
    /* an NVMe subsystem name ends in the drive's serial. The kernel makes one for a drive without its own:
       nqn.2014.08.org.nvmexpress:<vendor 4><subvendor 4><serial 20><model 40>; else what follows the last ':' */
    for (p = c; (p = strstr(p, "nqn.")); ) {
        static const char kern[] = "nqn.2014.08.org.nvmexpress:";
        size_t n = strcspn(p, " \t\n\""), a, m;
        if (!strncmp(p, kern, sizeof kern - 1)) { a = sizeof kern - 1; m = strcspn(p + a, "\n"); if (m > 28) m = 28; }
        else {
            for (a = n; a && p[a - 1] != ':'; a--) ;
            m = n - a;
        }
        if (a && m) { mask(p + a, m); hit = 1; }
        p += a + m > 4 ? a + m : 4;
    }
    return hit;
}

/* 4.3.2: "user:password@" of an address. s is just after "://": the length up to the last '@' before the path, 0 = none.
   A password can hold '@', '#', '?' and quotes. It should not hold '/' or a space, but people write them: when no '@' comes
   before one, "name:word" (any = 0: not "host:port") still means that a login began, and it goes to the next '@' */
static size_t userinfo_len(const char *s, int any)
{
    size_t e = strcspn(s, "/ \t\r\n"), n = e;
    const char *col, *at;
    while (n && s[n - 1] != '@') n--;
    if (n) return n - 1;
    if (!(col = memchr(s, ':', e)) || col == s) return 0;
    if (!any && strspn(col + 1, "0123456789") == (size_t)(s + e - col - 1)) return 0;
    at = s + strcspn(s, "@\r\n");
    return *at == '@' ? (size_t)(at - s) : 0;
}
static int mask_urls(char *c)
{
    char *p = c;
    int hit = 0;
    while ((p = strstr(p, "://"))) {
        size_t n = userinfo_len(p += 3, 0);
        if (n) { memset(p, 'X', n); hit = 1; }
        p += n;
    }
    return hit;
}
char *srs_hide_userinfo(const char *s)
{
    size_t l = strlen(s), i = 0, o = 0, end = 0, at = 0, col = 0;   /* this word's end, its last '@' (end = none), the next ':' */
    char *r = malloc(l * 5 + 1);   /* at most "****" for each character */
    int first = 1;
    if (!r) return NULL;
    while (i < l) {
        size_t n = 0;
        if (first || i > end) {
            first = 0;
            end = i + strcspn(s + i, "/ \t\r\n");
            for (at = end; at > i && s[at - 1] != '@'; at--) ;
            at = at > i ? at - 1 : end;
        }
        if (i >= 3 && !strncmp(s + i - 3, "://", 3)) n = userinfo_len(s + i, 1);
        else if (at < end && at > i && (!i || strchr(" \t\n\"',;=", s[i - 1]))) {   /* without "://" only "user:password@" */
            if (col < i) col = i;
            while (col < l && s[col] != ':') col++;
            if (col > i && col < at) n = at - i;
        }
        if (n) { memcpy(r + o, "****", 4); o += 4; i += n; }
        r[o++] = s[i++];
    }
    r[o] = 0;
    return r;
}

/* UUID: 8-4-4-4-12 hex digits, each '-' as it is or as \x2d (X8), a whole word. Returns its length (36 to 48), 0 = none
   here; norm (37 bytes) gets the plain 8-4-4-4-12 form, for known_guid */
static size_t is_uuid(const char *c, size_t i, size_t l, char *norm)
{
    static const int grp[] = { 8, 4, 4, 4, 12 };
    size_t k = i, o = 0;
    int g, j;
    if (i + 36 > l || (i && an(c[i - 1]) && !esc_before(c, i))) return 0;
    for (g = 0; g < 5; g++) {
        for (j = 0; j < grp[g]; j++, k++) { if (k >= l || !hx(c[k])) return 0; norm[o++] = c[k]; }
        if (g < 4) {
            if (k < l && c[k] == '-') k++;
            else if (esc_at(c, k, l)) k += 4;
            else return 0;
            norm[o++] = '-';
        }
    }
    norm[o] = 0;
    return k >= l || !an(c[k]) ? k - i : 0;
}
/* a UUID's hex digits become X; its separators (plain or escaped) stay as they are */
static void mask_uuid(char *p, size_t n)
{
    size_t k;
    for (k = 0; k < n; k++) {
        if (esc_at(p, k, n)) k += 3;
        else if (an(p[k])) p[k] = 'X';
    }
}

/* 4.3 final review (X2): a network device named after its MAC address (systemd's enx<MAC>, wlx<MAC>, wwx<MAC>: 12 hex
   digits right after, a whole word) - in a device column from /proc/interrupts, an interrupt note, a unit name. The MAC
   rule wants separators between the pairs, so it passes "enx001122334455" as it is; here the maker's half stays and the
   other six digits are masked, as a MAC is. One rule for every text that is redacted (irq_mask_mac_names, irq_map.c, is
   the same rule for code that must not link this file) */
static int is_macname(const char *c, size_t i, size_t l)
{
    size_t k;
    if (i + 15 > l || (strncmp(c + i, "enx", 3) && strncmp(c + i, "wlx", 3) && strncmp(c + i, "wwx", 3))) return 0;
    if (i && an(c[i - 1]) && !esc_before(c, i)) return 0;
    for (k = 3; k < 15; k++) if (!hx(c[i + k])) return 0;
    return i + 15 >= l || !an(c[i + 15]);
}

/* GUIDs that are published constants (GPT partition types, EFI variable vendors, firmware WMI
   interfaces): the same on every PC, so they are not masked */
static char (*g_kg)[37];
static int g_nkg;
static void kg_add(const char *g)
{
    void *n;
    if (strlen(g) < 36 || !(n = realloc(g_kg, sizeof *g_kg * (size_t)(g_nkg + 1)))) return;
    g_kg = n;
    snprintf(g_kg[g_nkg++], 37, "%.36s", g);
}
static void kg_build(void)
{
    static int built;
    static const char *const fixed[] = {
        "C12A7328-F81F-11D2-BA4B-00A0C93EC93B", "0FC63DAF-8483-4772-8E79-3D69D8477DE4", "0657FD6D-A4AB-43C4-84E5-0933C84B4F4F",
        "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", "E3C9E316-0B5C-4DB8-817D-F92DF00215AE", "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC",
        "4F68BCE3-E8CD-4DB1-96E7-FBCAF984B709", "933AC7E1-2EB4-4F13-B844-0E14E2AEF915", "E6D6D379-F507-44C2-A23C-238F2A3DF928",
        "A19D880F-05FC-4D3B-A006-743F0F84911E", "21686148-6449-6E6F-744E-656564454649", "BC13C2FF-59E6-4262-A352-B275FD6F7172",
        "3B8F8425-20E0-4F3B-907F-1A25A76F98E8", "CA7D7CCB-63ED-4C53-861C-1742536059CC", "8BE4DF61-93CA-11D2-AA0D-00E098032B8C",
        "D719B2CB-3D3A-4596-A3BC-DAD00E67656F", "605DAB50-E046-4300-ABB6-3DD810DD8B23", "00000000-0000-0000-0000-000000000000", NULL };
    char **nm;
    int n, i;
    if (built) return;
    built = 1;
    for (i = 0; fixed[i]; i++) kg_add(fixed[i]);
    n = dir_list("/sys/bus/wmi/devices", &nm);
    for (i = 0; i < n; i++) kg_add(nm[i]);
    dir_free(nm, n);
    n = dir_list("/sys/firmware/efi/efivars", &nm);
    for (i = 0; i < n; i++) { size_t l = strlen(nm[i]); if (l > 36) kg_add(nm[i] + l - 36); }
    dir_free(nm, n);
}
static int known_guid(const char *c)
{
    int i;
    kg_build();
    for (i = 0; i < g_nkg; i++) if (!strncasecmp(c, g_kg[i], 36)) return 1;
    return 0;
}

/* 4.3.1: SRS's own words are not identifiers. A value is masked wherever it stands as a whole word, so an identifier
   of the PC (a name, a serial, an asset tag) that is also a word of one of SRS's own names was blanked inside SRS's
   labels, tab titles and notes. A match that is a proper part of one of these fixed terms, with the whole term standing
   as words of its own (nothing alphanumeric right before or after it), stays; everywhere else (a host column, "\\NAME",
   journal text) the value is masked as before, and a value that is a whole term by itself is always masked.
   The last rule is the CPU's brand string cut into register-sized pieces (the CPUID page), where the end of the model
   name can stand alone: "<value> <digits>-Core Proc" */
/* t stands right after a log line's time stamp: "08:40:44 " (journalctl's short form, syslog) or a zone as short-iso
   writes it, "+0100 " / "-05:00 ". What follows such a stamp is the host column */
static int after_stamp(const char *c, const char *t)
{
#define DG(i) isdigit((unsigned char)t[i])
    size_t n = (size_t)(t - c);
    if (n < 6 || t[-1] != ' ') return 0;
    if (n >= 9 && DG(-2) && DG(-3) && t[-4] == ':' && DG(-5) && DG(-6) && t[-7] == ':' && DG(-8)) return 1;
    if (DG(-2) && DG(-3) && DG(-4) && DG(-5) && (t[-6] == '+' || t[-6] == '-')) return 1;
    if (n >= 7 && DG(-2) && DG(-3) && t[-4] == ':' && DG(-5) && DG(-6) && (t[-7] == '+' || t[-7] == '-')) return 1;
    return 0;
#undef DG
}
static int own_term(const char *c, const char *p, size_t vl)
{
    static const char *const own[] = {
        "Boot Check", "Core Cycler", "Curve Optimizer", "Cache & Memory", "Where Interrupts Land", "Benchmark History",
        "Power Usage", "Power & Cost", "GPU Compute", "GPU Service", "SRS Burner", "System Report Search", "Run on",
        "X3D V-Cache", "X3D cache", "X3D switch", "X3D chip", "X3D chips", "X3D CPU", "X3D CPUs", "X3D parts", "X3D-Toggle",
        "non-X3D", "not X3D", NULL };
    int k;
    for (k = 0; own[k]; k++) {
        size_t tl = strlen(own[k]), off;
        if (vl >= tl) continue;                                                   /* a whole term is no part of one */
        for (off = 0; off + vl <= tl; off++) {
            const char *t;
            if (strncmp(own[k] + off, p, vl)) continue;                          /* the value at this place of the term ... */
            if ((off && an(own[k][off - 1])) || an(own[k][off + vl])) continue;   /* ... as a whole word of it */
            if ((size_t)(p - c) < off) continue;
            t = p - off;
            if (strncmp(t, own[k], tl)) continue;                                /* ... and the whole term is in the text ... */
            if ((t > c && an(t[-1])) || an(t[tl])) continue;                      /* ... as words of its own */
            if (!off && after_stamp(c, t)) continue;                             /* a log line's host column: masked */
            return 1;
        }
    }
    if (p[vl] == ' ' && isdigit((unsigned char)p[vl + 1])) {
        const char *q = p + vl + 1;
        while (isdigit((unsigned char)*q)) q++;
        if (!strncmp(q, "-Core Proc", 10)) return 1;
    }
    return 0;
}

/* tests (SRS_TESTING=1 only): SRS_TEST_REDACT_OOM=1 makes redact_dup run "out of memory" */
static int redact_oom_test(void)
{
    const char *t = getenv("SRS_TESTING"), *h;
    return t && !strcmp(t, "1") && (h = getenv("SRS_TEST_REDACT_OOM")) && !strcmp(h, "1");
}

/* masked copy of s (malloc) when redaction is on and something matched, else NULL; errno 0 = nothing matched (or redaction off),
   ENOMEM = out of memory (the text was not checked) */
#define SRS_REDACT_OOM_NOTICE "[hidden: out of memory while hiding identifiers]"
static char *redact_dup(const char *s)
{
    char *c;
    size_t l, i;
    int k, hit = 0;
    unsigned char has[256] = { 0 };   /* the bytes in c: a rule whose first byte is not there is not tried */
    errno = 0;
    if (!srs_redact || !s || !*s) return NULL;
    rx_build();
    l = strlen(s);
    if (redact_oom_test() || !(c = strdup(s))) { errno = ENOMEM; return NULL; }
    for (i = 0; i < l; i++) has[(unsigned char)c[i]] = 1;
    has['X'] = 1;                    /* what masking puts in */
    if (has[':'] && has['/'] && mask_urls(c)) hit = 1;       /* before the values: a masked part must not break an address or a label's text */
    if (mask_labelled(c, has)) hit = 1;
    for (i = 0; i + 15 <= l; i++) {   /* the shortest of the four shapes is 15 long (is_macname) and all start with a hex digit or 'w' */
        char norm[37];
        size_t n, sl;
        int pr;
        if (!hx(c[i]) && c[i] != 'w') continue;
        if ((n = is_mac(c, i, l, &sl))) {   /* the last three pairs; the separators stay */
            int g;
            for (g = 3; g < 6; g++) mask(c + i + (size_t)g * (2 + sl), 2);
            i += n - 1; hit = 1;
        }
        else if ((n = is_uuid(c, i, l, norm))) { if (!known_guid(norm)) { mask_uuid(c + i, n); hit = 1; } i += n - 1; }
        else if ((pr = pair_run(c, i, l))) { mask(c + i + 9, (size_t)pr * 3 - 10); i += (size_t)pr * 3 - 2; hit = 1; }
        else if (is_macname(c, i, l)) { mask(c + i + 9, 6); i += 14; hit = 1; }
    }
    for (k = l < 256 ? g_rxfit[l] : 0; k < g_nrx; k++) {
        size_t vl;
        char *p = c;
        if (!has[(unsigned char)g_rx[k][0]]) continue;
        vl = strlen(g_rx[k]);
        while ((p = strstr(p, g_rx[k]))) {
            /* a "0x" / "0X" right in front is a hex prefix, not part of the value ("(numeric 0x1A2B3C4D)", the
               monitor's EDID serial): it counts as a boundary too */
            int hexpre = p - c >= 2 && (p[-1] == 'x' || p[-1] == 'X') && p[-2] == '0' && (p - c == 2 || !an(p[-3]));
            if ((p == c || !an(p[-1]) || hexpre) && !an(p[vl]) && !own_term(c, p, vl)) { mask(p, vl); hit = 1; }
            p += vl;
        }
    }
    {   /* 2.4: hexdump lines ("000E  00 1A ...  ..text..", as on System CMOS, which can hold the BIOS password check
           value): every byte becomes XX and the text column dots, as in a saved report */
        char *ln = c;
        while (ln && *ln) {
            char *e = strchr(ln, '\n'), *q = ln;
            int nd = 0, nb = 0;
            while (isxdigit((unsigned char)*q) && nd < 6) { q++; nd++; }
            if (nd >= 4 && q[0] == ' ' && q[1] == ' ' && isxdigit((unsigned char)q[2]) && isxdigit((unsigned char)q[3]) && q[4] == ' ') {
                q += 2;
                while (nb < 16 && isxdigit((unsigned char)q[0]) && isxdigit((unsigned char)q[1]) && (q[2] == ' ' || q[2] == '\n' || !q[2])) {
                    q[0] = q[1] = 'X'; q += q[2] == ' ' ? 3 : 2; nb++; hit = 1;
                }
                while (*q == ' ') q++;
                while (*q && *q != '\n') *q++ = '.';
            }
            ln = e ? e + 1 : NULL;
        }
    }
    if (!hit) { free(c); errno = 0; return NULL; }
    errno = 0;
    return c;
}

char *srs_redact_text(const char *s) { return redact_dup(s); }

const char *srs_redact_host(void)
{
    static char h[256];
    char *r;
    if (gethostname(h, sizeof h)) snprintf(h, sizeof h, "localhost");
    h[sizeof h - 1] = 0;
    if ((r = redact_dup(h))) { snprintf(h, sizeof h, "%s", r); free(r); }
    else if (errno == ENOMEM) memset(h, 'X', strlen(h));   /* polish (a): not checked = fail closed: the name as X, same length */
    return h;
}

static void emit(srs_out *o, int c, int b, int m, const char *s)
{
    char *r;
    if (!s || !*s) return;
    r = redact_dup(s);
    if (!r && errno == ENOMEM) { o->text(o, c, b, m, SRS_REDACT_OOM_NOTICE); return; }   /* polish (a): never the unchecked text */
    o->text(o, c, b, m, r ? r : s);
    free(r);
}

void so_t(srs_out *o, int c, const char *s) { emit(o, c, 0, 0, s); }
void so_b(srs_out *o, int c, const char *s) { emit(o, c, 1, 0, s); }
void so_m(srs_out *o, int c, const char *s) { emit(o, c, 0, 1, s); }
void so_tab(srs_out *o) { o->tab(o); }
void so_par(srs_out *o) { o->par(o); }

void so_f(srs_out *o, int c, const char *fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    so_t(o, c, buf);
}

void so_kv(srs_out *o, const char *k, int c, const char *v)
{
    so_t(o, C_LABEL, k);
    so_tab(o);
    so_t(o, c, v && *v ? v : "-");
    so_par(o);
}

void so_kvf(srs_out *o, const char *k, int c, const char *fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    so_kv(o, k, c, buf);
}

void so_row(srs_out *o, int n, const char *const *cells, const int *colors)
{
    int i;
    for (i = 0; i < n; i++) {
        if (i) so_tab(o);
        so_t(o, colors ? colors[i] : C_VALUE, cells[i] ? cells[i] : "");
    }
    so_par(o);
}

void so_head(srs_out *o, const char *title) { so_b(o, C_VALUE, title); so_par(o); so_par(o); }
void so_note(srs_out *o, const char *s) { so_t(o, C_GRAY, s); so_par(o); }
void so_err(srs_out *o, const char *s) { so_t(o, C_RED, s); so_par(o); }

void so_lines(srs_out *o, int c, const char *text)
{
    const char *p = text;
    char line[2048];
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l >= sizeof line) {   /* masked before it is cut: the first part of an identifier at the cut would not be known as one */
            char *full = strndup(p, l), *m = full ? redact_dup(full) : NULL;
            if (!full || (!m && errno)) snprintf(line, sizeof line, "(a long line is left out: not enough memory)");
            else snprintf(line, sizeof line, "%s", m ? m : full);
            free(m);
            free(full);
            l = strlen(line);
        } else {
            memcpy(line, p, l);
            line[l] = 0;
        }
        if (l && line[l - 1] == '\r') line[l - 1] = 0;
        if (*line) emit(o, c, 0, 1, line);
        so_par(o);
        p = e ? e + 1 : NULL;
    }
}

void so_check(srs_out *o, int on)
{
    if (o->gui) o->text(o, on ? C_GREEN : C_GRAY, 0, 0, on ? "\u2611 " : "\u2610 ");
    else o->text(o, C_DEF, 0, 0, on ? "[=]" : "[_]");
}

/* The os-release file that describes this PC. Inside a Flatpak sandbox /etc/os-release is the runtime's
   ("GNOME 51 (Flatpak runtime)") and Flatpak puts the PC's own at /run/host/os-release; inside a strict snap
   /etc is the base snap's ("Ubuntu Core 24") and the PC's is under /var/lib/snapd/hostfs (readable with the
   system-observe interface). Outside a sandbox those files do not exist and nothing changes. */
const char *sys_os_release(void)
{
    static const char *f;
    if (f) return f;
    if (!access("/.flatpak-info", F_OK) && !access("/run/host/os-release", R_OK)) return f = "/run/host/os-release";
    if (srs_runenv_get()->sandbox == SRS_SB_SNAP) {
        if (!access("/var/lib/snapd/hostfs/etc/os-release", R_OK)) return f = "/var/lib/snapd/hostfs/etc/os-release";
        if (!access("/var/lib/snapd/hostfs/usr/lib/os-release", R_OK)) return f = "/var/lib/snapd/hostfs/usr/lib/os-release";
    }
    return f = access("/etc/os-release", R_OK) ? "/usr/lib/os-release" : "/etc/os-release";
}

const char *sys_os_name(void)
{
    static char b[256];
    char name[128] = "Linux", rel[128] = "", *txt, *p;
    if (*b) return b;
    if (rd_all(sys_os_release(), &txt) >= 0) {
        for (p = strtok(txt, "\n"); p; p = strtok(NULL, "\n"))
            if (!strncmp(p, "PRETTY_NAME=", 12)) { snprintf(name, sizeof name, "%s", p + 12 + (p[12] == '"')); name[strcspn(name, "\"")] = 0; }
        free(txt);
    }
    rd_str("/proc/sys/kernel/osrelease", rel, sizeof rel);
    snprintf(b, sizeof b, "%s %s", name, rel);
    return b;
}

const char *sys_board(void)
{
    static char b[512];
    char v[128] = "", n[128] = "", bv[64] = "", bd[64] = "";
    if (*b) return b;
    rd_str("/sys/class/dmi/id/board_vendor", v, sizeof v);
    rd_str("/sys/class/dmi/id/board_name", n, sizeof n);
    rd_str("/sys/class/dmi/id/bios_version", bv, sizeof bv);
    rd_str("/sys/class/dmi/id/bios_date", bd, sizeof bd);
    snprintf(b, sizeof b, "%s %s BIOS %s %s", v, n, bv, bd);
    return b;
}

const char *sys_cpu_name(void)
{
    static char b[160];
    char *txt, *p;
    if (*b) return b;
    if (rd_all("/proc/cpuinfo", &txt) >= 0) {
        for (p = strtok(txt, "\n"); p; p = strtok(NULL, "\n"))
            if (!strncmp(p, "model name", 10) && strchr(p, ':')) { snprintf(b, sizeof b, "%s", strchr(p, ':') + 2); break; }
        free(txt);
    }
    return b;
}

void so_siv_header(srs_out *o, const char *what)
{
    char host[128] = "localhost", buf[600];
    gethostname(host, sizeof host);
    snprintf(buf, sizeof buf, "srs-gui - %s on \\\\%s - %s", what, host, sys_os_name());
    so_t(o, C_VALUE, buf);
    so_par(o);
    so_par(o);
}

void so_board_footer(srs_out *o) { so_par(o); so_t(o, C_GRAY, sys_board()); so_par(o); }

/* ======================================================================
 * text backend: tab stops in px -> character columns (7 px per char)
 * ====================================================================== */
static void tx_text(srs_out *o, int c, int b, int m, const char *s)
{
    (void)c; (void)b; (void)m;
    fputs(s, (FILE *)o->ctx);
    for (; *s; s++)
        if ((*s & 0xC0) != 0x80) o->col++;   /* count UTF-8 code points */
}

static void tx_tab(srs_out *o)
{
    /* the n-th tab on a line goes to the n-th stop (column order is kept even when a cell overflows) */
    int target = o->tabn < o->ntabs ? o->tabpx[o->tabn] / 7 : o->col + 2;
    o->tabn++;
    if (target <= o->col) target = o->col + 2;
    while (o->col < target) { fputc(' ', (FILE *)o->ctx); o->col++; }
}

static void tx_par(srs_out *o) { fputs("\n", (FILE *)o->ctx); o->col = 0; o->tabn = 0; }

static void tx_tabs(srs_out *o, const int *px, int n)
{
    int i;
    o->ntabs = n > 32 ? 32 : n;
    for (i = 0; i < o->ntabs; i++) o->tabpx[i] = px[i];
}

void so_text_init(srs_out *o, void *f)
{
    memset(o, 0, sizeof *o);
    o->text = tx_text; o->tab = tx_tab; o->par = tx_par; o->tabs = tx_tabs;
    o->ctx = f;
}

/* ======================================================================
 * data helpers
 * ====================================================================== */
static void trim(char *s)
{
    size_t n = strlen(s), i = 0;
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, n - i + 1);
}

int rd_str(const char *path, char *buf, size_t sz)
{
    char tp[1200];
    FILE *f = fopen(plat_test_path(path, tp, sizeof tp), "rb");
    buf[0] = 0;
    if (!f) return 0;
    if (!fgets(buf, (int)sz, f)) { fclose(f); buf[0] = 0; return 0; }
    fclose(f);
    trim(buf);
    return 1;
}

int rd_all(const char *path, char **out)
{
    char tp[1200];
    FILE *f = fopen(plat_test_path(path, tp, sizeof tp), "rb");
    size_t n = 0, cap = 4096;
    char *b;
    *out = NULL;
    if (!f) return -1;
    b = malloc(cap);
    if (!b) { fclose(f); return -1; }
    for (;;) {
        size_t r;
        if (n + 1024 > cap) {
            char *nb = realloc(b, cap * 2);
            if (!nb) break;
            b = nb; cap *= 2;
        }
        r = fread(b + n, 1, cap - n - 1, f);
        if (!r) break;
        n += r;
    }
    fclose(f);
    b[n] = 0;
    *out = b;
    return (int)n;
}

int rd_long(const char *path, long *v)
{
    char b[64], *end;
    if (!rd_str(path, b, sizeof b) || !*b) return 0;
    *v = strtol(b, &end, 0);
    return end != b;
}

int rd_fmt(char *buf, size_t sz, const char *fmt, ...)
{
    char path[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(path, sizeof path, fmt, ap);
    va_end(ap);
    return rd_str(path, buf, sz);
}

/* Within one report (srs_save) several pages ask the same program the same thing. Only answers that do not change while a
   report is written are kept: devices' names, network drivers, versions, the kernel's build options, Secure Boot, smb.conf. Kept from
   srs_save's start to its end, in its own thread only, so a page in the window always asks again. Not kept: a program that
   is missing, failed or ran into its time limit, and more than 256 KB */
typedef struct { char *key, *out; } rcent;
static __thread struct { int on, n; rcent e[64]; } t_rc;
static int rc_key(const char *const argv[], char *key, size_t sz)
{
    static const char *const what[] = { "\x1flspci\x1f-mm\x1f-nn\x1f-s\x1f", "\x1flspci\x1f-nn\x1f-s\x1f", "\x1f" "ethtool\x1f-i\x1f", "\x1fvulkaninfo\x1f--summary\x1f",
                                        "\x1ftestparm\x1f", "\x1f/proc/config.gz\x1f", "{ systemctl --version ;", "{ mokutil --sb-state ;", NULL };
    size_t n = 0;
    int i;
    key[n++] = '\x1f';
    for (i = 0; argv[i]; i++) {
        size_t l = strlen(argv[i]);
        if (n + l + 2 > sz) return 0;
        memcpy(key + n, argv[i], l);
        n += l;
        key[n++] = '\x1f';
    }
    key[n] = 0;
    for (i = 0; what[i]; i++) if (strstr(key, what[i])) return 1;
    return 0;
}
static void rc_begin(void) { t_rc.on = 1; }
static void rc_end(void)
{
    int i;
    for (i = 0; i < t_rc.n; i++) { free(t_rc.e[i].key); free(t_rc.e[i].out); }
    t_rc.n = t_rc.on = 0;
}

static int run_out_raw(char **out, const char *const argv[]);
int run_out(char **out, const char *const argv[])
{
    char key[1024];
    int i, rc, keep = t_rc.on && rc_key(argv, key, sizeof key);
    for (i = 0; keep && i < t_rc.n; i++)
        if (!strcmp(t_rc.e[i].key, key)) {
            if ((*out = strdup(t_rc.e[i].out))) return 0;
            break;
        }
    rc = run_out_raw(out, argv);
    if (keep && i == t_rc.n && rc == 0 && *out && strlen(*out) < 256 * 1024 && t_rc.n < 64) {
        rcent *e = &t_rc.e[t_rc.n];
        e->key = strdup(key);
        e->out = strdup(*out);
        if (e->key && e->out) t_rc.n++;
        else { free(e->key); free(e->out); }
    }
    return rc;
}

static int run_out_raw(char **out, const char *const argv[])
{
    size_t cap = 1 << 20;
    char *b = malloc(cap);
    int rc;
    *out = NULL;
    if (!b) return -1;
    rc = plat_run_capture(argv, b, cap);
    *out = b;
    return rc;
}

int dir_list(const char *dir, char ***names) { return plat_listdir(dir, names); }
void dir_free(char **names, int n) { if (n > 0) plat_freelist(names, n); }
int path_exists(const char *path) { struct stat st; char tp[1200]; return stat(plat_test_path(path, tp, sizeof tp), &st) == 0; }

/* Root-only data comes from srs-root's cache. Normal runs read ~/.cache/srs/root. When srs-gui /
   sysreport-search itself runs as root (sudo), HOME is usually /root, so also look in the invoking
   user's cache (SUDO_USER / PKEXEC_UID), and if no cache exists anywhere, collect one now (once). */
static int root_dirs(char dirs[3][1100])
{
    int n = 0;
    const char *h = getenv("HOME");
    if (h) snprintf(dirs[n++], 1100, "%s/.cache/srs/root", h);
    if (geteuid() == 0) {
        const char *su = getenv("SUDO_USER"), *pu = getenv("PKEXEC_UID");
        struct passwd *pw = su ? getpwnam(su) : pu ? getpwuid((uid_t)atoi(pu)) : NULL;
        if (pw && pw->pw_dir) snprintf(dirs[n++], 1100, "%s/.cache/srs/root", pw->pw_dir);
    }
    return n;
}

static void root_autocollect(void)
{
    static int done;
    char exe[1024], helper[1100], dirs[3][1100];
    ssize_t l;
    int n, i;
    if (done || geteuid() != 0) return;
    done = 1;
    n = root_dirs(dirs);
    for (i = 0; i < n; i++) {
        char c[1200];
        snprintf(c, sizeof c, "%s/collected.txt", dirs[i]);
        if (path_exists(c)) return;   /* a cache exists: use it (refresh with Menu > Run as root) */
    }
    l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (l <= 0) return;
    exe[l] = 0;
    if (strrchr(exe, '/')) *strrchr(exe, '/') = 0;
    snprintf(helper, sizeof helper, "%s/srs-root", exe);
    if (!path_exists(helper)) snprintf(helper, sizeof helper, "/usr/bin/srs-root");
    if (!path_exists(helper)) return;
    fprintf(stderr, "srs: running as root with no cached root data - collecting it once with %s ...\n", helper);
    {
        const char *argv[] = { helper, NULL };   /* by its own first line: srs-root is a bash script, and /bin/sh is not bash everywhere */
        char *out = NULL;
        run_out(&out, argv);
        free(out);
    }
}

int so_root_path(const char *name, char *p, size_t sz)
{
    char dirs[3][1100];
    int n, i;
    root_autocollect();
    n = root_dirs(dirs);
    for (i = 0; i < n; i++) {
        snprintf(p, sz, "%s/%s", dirs[i], name);
        if (path_exists(p)) return 1;
    }
    return 0;
}
const char *so_root_file(const char *name)
{
    static char p[1200];
    return so_root_path(name, p, sizeof p) ? p : NULL;
}

void fmt_bytes(double v, char *buf, size_t sz)
{
    static const char *u[] = { "B", "KB", "MB", "GB", "TB", "PB" };
    int i = 0;
    while (v >= 1024 && i < 5) { v /= 1024; i++; }
    if (i == 0 || v == (double)(long long)v) snprintf(buf, sz, "%.0f%s", v, u[i]);   /* 32KB, 96MB */
    else snprintf(buf, sz, "%.2f%s", v, u[i]);
}

void fmt_hz(double hz, char *buf, size_t sz)
{
    if (hz >= 1e9) snprintf(buf, sz, "%.2fGHz", hz / 1e9);
    else if (hz >= 1e6) snprintf(buf, sz, "%.0fMHz", hz / 1e6);
    else if (hz >= 1e3) snprintf(buf, sz, "%.0fKHz", hz / 1e3);
    else snprintf(buf, sz, "%.0fHz", hz);
}

/* ======================================================================
 * registry
 * ====================================================================== */
static const srs_item *const *groups(void)
{
    static const srs_item *const g[] = { sec_tools, sec_cpu, sec_machine, sec_sensors, sec_storage, sec_network,
                                            sec_os, sec_gpu, sec_bus, sec_siv, NULL };
    return g;
}

const srs_item *srs_section_find(const char *idarg)
{
    const srs_item *const *g;
    const srs_item *s;
    char id[64];
    snprintf(id, sizeof id, "%.*s", (int)strcspn(idarg, ":"), idarg);
    for (g = groups(); *g; g++)
        for (s = *g; s->id; s++)
            if (!strcmp(s->id, id)) return s;
    for (s = sec_stubs; s->id; s++)
        if (!strcmp(s->id, id)) return s;
    return NULL;
}

static const srs_item **g_order;
static int g_norder;

static void build_order(void)
{
    const srs_item *const *g;
    const srs_item *s;
    int cap = 1024;
    if (g_order) return;
    g_order = malloc(sizeof *g_order * (size_t)cap);
    if (!g_order) return;
    for (s = sec_stubs; s->id; s++)              /* SIV order: the full item list */
        if (g_norder < cap) g_order[g_norder++] = srs_section_find(s->id);
    for (g = groups(); *g; g++)                   /* extras not in SIV's list */
        for (s = *g; s->id; s++) {
            int i, seen = 0;
            for (i = 0; i < g_norder; i++) if (!strcmp(g_order[i]->id, s->id)) { seen = 1; break; }
            if (!seen && g_norder < cap) g_order[g_norder++] = s;
        }
}

int srs_section_count(void) { build_order(); return g_norder; }
const srs_item *srs_section_at(int i) { build_order(); return i >= 0 && i < g_norder ? g_order[i] : NULL; }

void srs_section_render(const srs_item *s, srs_out *o)
{
    static const int tabs[] = { 160 };
    if (s->fn) { s->fn(o); return; }
    so_tabs(o, tabs, 1);
    so_b(o, C_VALUE, s->title); so_par(o); so_par(o);
    switch (s->bucket) {
    case B_ABSENT:
        so_kv(o, "Status", C_ORANGE, "Not present on this system");
        so_kv(o, "Checked", C_PURPLE, s->linux_src);
        break;
    case B_WINONLY:
        so_kv(o, "Status", C_ORANGE, "Windows-only item in SIV");
        so_kv(o, "Linux equivalent", C_PURPLE, s->linux_src && strcmp(s->linux_src, "none") ? s->linux_src : "none");
        break;
    default:
        so_kv(o, "Status", C_RED, "Not implemented yet");
        so_kv(o, "Source", C_PURPLE, s->linux_src);
        break;
    }
}

/* SIV's default -save set, in SIV's order (from SIV64X -save) */
static const char *const default_save[] = {
#include "sec_default_save.inc"
    NULL
};

static int save_one(FILE *f, const char *id)
{
    const srs_item *s = srs_section_find(id);
    srs_out o;
    if (!s) { fprintf(f, "[%s]  [unknown]\n\nNo such item\n\n\n", id); return 1; }
    fprintf(f, "[%s]  [%s]\n\n", s->id, s->category);
    so_text_init(&o, f);
    o.arg = strchr(id, ':') ? strchr(id, ':') + 1 : NULL;
    srs_section_render(s, &o);
    if (o.col) fputc('\n', f);
    fputs("\n\n", f);
    return 0;
}

/* 4.3.2: 0 = everything so far is written, else why not (errno). Asked after each item: later the reason is lost */
static int save_failed(FILE *f)
{
    errno = 0;
    if (!fflush(f) && !ferror(f)) return 0;
    if (!errno) {   /* it failed inside the item, and nothing is waiting to be written now: ask once more */
        clearerr(f);
        fputc('\n', f);
        fflush(f);
    }
    return errno ? errno : EIO;
}

static int save_all(const char *items, const char *file)
{
    FILE *f;
    int bad = 0, i, e = 0;
    char host[256] = "localhost", tbuf[64];
    time_t now = time(NULL);
    srs_redact_refresh();
    if (!file || !*file || !strcasecmp(file, "STDOUT")) f = stdout;
    else if (!(f = fopen(file, "w"))) { int e = errno; perror(file); errno = e; return 2; }
    snprintf(host, sizeof host, "%s", srs_redact_host());
    strftime(tbuf, sizeof tbuf, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(f, "srs-gui - System Report Search V%s %s %s  [%s]%s\n", SRS_VERSION, host, tbuf, items ? items : "default",
            srs_redact ? "  (identifiers redacted)" : "");
    if (srs_redact)   /* 3.0 (owner): redacted by default, so the report says what was removed and how to keep it */
        fputs("Identifiers removed for sharing: host name, serial numbers, MAC addresses (vendor half kept), UUIDs, boot and "
              "machine IDs. To keep them: add --no-redact to the -save command, or untick Menu > Options > Redact identifiers "
              "in the window.\n", f);
    fputc('\n', f);
    for (i = 0; i < 2; i++) {   /* a report from a virtual machine or a sandbox says so before anything else */
        const char *nt = srs_runenv_notice(i);
        if (nt) fprintf(f, "%s%s\n", nt, " (item [hypervisor])");
    }
    if (srs_runenv_notice(0) || srs_runenv_notice(1)) fputc('\n', f);
    if (items && *items) {
        const char *p = items;
        if (!strcasecmp(items, "[all]")) {
            for (i = 0; i < srs_section_count() && !e; i++) { bad += save_one(f, srs_section_at(i)->id); e = save_failed(f); }
        } else {
            while (!e && (p = strchr(p, '['))) {
                const char *end = strchr(p, ']');
                char id[64];
                if (!end) break;
                snprintf(id, sizeof id, "%.*s", (int)(end - p - 1), p + 1);
                bad += save_one(f, id);
                e = save_failed(f);
                p = end + 1;
            }
        }
    } else {
        for (i = 0; default_save[i] && !e; i++) { bad += save_one(f, default_save[i]); e = save_failed(f); }
    }
    {   /* 4.3.2: a full disk, a quota or a stick pulled out: the report is not complete, so it is not "saved" */
        if (!e) e = save_failed(f);
        errno = 0;
        if (f != stdout && fclose(f) && !e) e = errno ? errno : EIO;
        if (e) {
            fprintf(stderr, "%s: the report could not be written completely: %s\n", f == stdout ? "output" : file, strerror(e));
            errno = e;
            return 2;
        }
    }
    return bad ? 1 : 0;
}
int srs_save(const char *items, const char *file)
{
    int r, e;
    rc_begin();
    r = save_all(items, file);
    e = errno;   /* the caller shows why it failed */
    rc_end();
    errno = e;
    return r;
}

/* ======================================================================
 * device ID on a panel line (GUI double-click -> Device ID Lookup)
 *   VID_046D PID_C52B / VID_046D&PID_C52B          USB
 *   0003:046D:4057.0010 (HID bus:vendor:product)   bus 0003 USB, 0005 Bluetooth (USB IDs)
 *   [1022:14D8]  1022:14d8:1043:8877  10de:2684:a1  PCI, or USB when the item / context is USB
 * PCI slot addresses (0000:03:00.0) are not IDs and are skipped.
 * ====================================================================== */
static int hexn(const char *p, int n) { int i; for (i = 0; i < n; i++) if (!hx(p[i])) return 0; return 1; }

int srs_line_device_id(const char *item, const char *line, int usb_ctx, char *out, size_t sz)
{
    const char *p;
    int usb = usb_ctx || (item && strstr(item, "usb"));
    if ((p = strcasestr(line, "VID_")) && hexn(p + 4, 4)) {
        const char *q = strcasestr(p, "PID_");
        if (q && q - p <= 10 && hexn(q + 4, 4)) { snprintf(out, sz, "id-lookup:usb:%.4s:%.4s", p + 4, q + 4); return 1; }
    }
    for (p = line; *p; p++) {
        int bound = p == line || !an(p[-1]) || p[-1] == '[';
        if (!bound || !hexn(p, 4) || p[4] != ':' || !hexn(p + 5, 4)) continue;
        /* HID device name: bus:vendor:product.instance */
        if (p[9] == ':' && hexn(p + 10, 4) && p[14] == '.') {
            unsigned bus = (unsigned)strtoul(p, NULL, 16);
            if (bus == 3 || bus == 5) { snprintf(out, sz, "id-lookup:usb:%.4s:%.4s", p + 5, p + 10); return 1; }
            if (bus == 0x18 || bus == 0x19) { p += 18; continue; }   /* I2C HID: IDs are ACPI-defined, skip the name */
        }
        /* PCI slot 0000:03:00.0 (domain:bus:dev.fn) - a location, not an ID */
        if (p[7] == ':' && p[10] == '.') continue;
        if (!strncmp(p, "0000", 4)) continue;
        {
            size_t l = 9;
            while (p[l] == ':' && hexn(p + l + 1, 2) && l < 40) { l++; while (hx(p[l])) l++; }
            snprintf(out, sz, "id-lookup:%s%.*s", usb ? "usb:" : "", (int)l, p);
            return 1;
        }
    }
    return 0;
}

