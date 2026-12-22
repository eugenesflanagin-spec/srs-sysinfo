/* bootcheck_collect.c - Boot Check's reading of this start-up's snapshot: the root part from srs-root's cache, the user's
 * part, and the wait for both to settle (SRS 4.3). See bootcheck.h. Read only: nothing here writes to a device, an MSR, the
 * SMU, a file of the system or the user's state (bootcheck_state.c stores what this reads).
 *
 * Root part (BC_PART_ROOT, from the root cache folder the caller names, ~/.cache/srs/root): board, BIOS version / date and
 * AGESA (dmidecode.txt, SMBIOS types 2, 0 and 40), the DIMMs (type 17: count, size, part number; never a serial), the memory
 * speed and primary timings (umc.txt), the EXPO / XMP profile in use (the live speed and timings matched against each
 * module's SPD profiles, read like the Memory Timings page: SRS_SPD_DIR or the spd5118 driver), memory interleaving
 * (boot-check/df.txt through bc_il_decode). The part counts only when boot-check/boot.txt names THIS start-up's boot ID: otherwise every root item
 * is "not read yet for this start-up", parts keeps no BC_PART_ROOT and t_root stays 0 (bootcheck_state.c never stores
 * such a part).
 * User part (BC_PART_USER): CPU model and microcode revision (/proc/cpuinfo, the first CPU), the running kernel (uname(2))
 * and its command line (/proc/cmdline), FCLK / UCLK / MCLK, their ratio and the PBO limits (the PM table,
 * only through cpu_pm.c's limiter), eCLK (cpu_clock.c), Curve Optimizer per core (srs-burnerd's cpu_co_read through
 * gtune_cpu_co; one "cpu.co" item with the reason when it cannot be read), boost / EPP / CPU driver (cpu_pstate.c), the
 * scheduler (sched_ext), and per AMD card the OverDrive offsets, power limit and VBIOS (gtune_read(st, 0): a sleeping card
 * is never woken; its items say "card asleep") plus the amdgpu firmware versions. Mesa's version (4.3.1) is read with no GPU context
 * and no package query: from the driver library's file name and the commit text in it (user_mesa).
 *
 * Decisions where the plan's item list met the code (controller-accepted, 4.3 Task 5):
 *   - the root part is 14 items: 8 fixed ones and the 6 "Primary" timings of mt_defs (tCL tRCDRD tRCDWR tRP tRAS tRC);
 *   - mem.ratio is a USER item: SRS's only UCLK:MCLK rule is the PM table's (umc.txt has no UCLK), like FCLK/UCLK/MCLK;
 *   - os.kernel, os.cmdline and cpu.microcode are USER items read live at login (uname(2), /proc/cmdline, /proc/cpuinfo's
 *     "microcode"): they need no root, and a wrapped kernel log can never hide them (controller ruling, fix round 2);
 *   - mem.expo is "not read" unless the speed, tCL and tRCD were all read: a missing register never looks like "off";
 *   - mem.expo is a ROOT item (it compares umc.txt's live speed and timings) whose profiles come from the modules' SPD
 *     images, read as the user like the Memory Timings page (spd5118's world-readable eeprom files, opened read-only);
 *   - os.mesa was always "not readable here" in 4.3.0; 4.3.1 reads it from Mesa's driver library (user_mesa);
 *   - "cpu.co" (ok 0) stands for the whole Curve Optimizer group when it cannot be read; bc_compare treats such an unread
 *     group as covering its members (cpu.co.N), so a missing service is never "CO removed";
 *   - GPU items are numbered by PCI address among AMD cards (DRM card numbers can swap between start-ups).
 *   - os.x3d_mode (4.3 Task 28) is a USER, software-class item (shown on the page, notified only with "Also tell me about
 *     kernel and boot-option changes"): the amd_x3d_vcache driver's cache preference switch (x3d_cache.c's x3d_mode_value).
 *     It is added only when that file exists and was read: on a PC without it there is no item at all, so no "added" /
 *     "removed" noise; an empty file is "not readable here". Read only under this file's own /sys rule (a test without a
 *     made-up root, or with one x3d_cache.c would not take, reads nothing).
 *
 * Tests (each only with SRS_TESTING=1): SRS_TEST_BOOTCHECK_PROC = a folder standing in for /proc (cpuinfo, cmdline, and
 * sys/kernel/osrelease for the kernel release that uname(2) gives on the real PC);
 * SRS_TEST_SYSFS_ROOT = a made-up root in front of /sys (as gpu_tune.c); SRS_TEST_BOOTCHECK_SETTLE_S = bc_settle's cap;
 * SRS_TEST_BOOTCHECK_SETTLE_STEP_S = the time between bc_settle's tuning reads (0.05 .. 5, default 5).
 * SRS_SPD_DIR (as sec_machine.c), SRS_RSMU_DIR (cpu_pm.c) and SRS_BASE_CLOCK_MHZ (cpu_clock.c) are the readers' own. In any
 * test mode a reader whose stand-in is not set reads nothing real: the item says "test mode".
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune.h"
#include "bootcheck.h"
#include "burner_profile.h"   /* bpf_autostart_exists: the start-up profile's own autostart entry (bc_settle) */
#include "cpu_clock.h"
#include "cpu_pm.h"
#include "cpu_pstate.h"
#include "cpu_smu.h"
#include "cpu_topo.h"
#include "mem_timings.h"
#include "x3d_cache.h"   /* 4.3 Task 28: the X3D cache preference switch (os.x3d_mode) */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define NOT_THIS_BOOT "not read yet for this start-up"
#define TEST_NOT_READ "test mode: the real PC is not read"

/* ---- test seams -------------------------------------------------------------------------------------------------- */
static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* any sign of a test (as cpm_report_dir / gtune_cpu_co): then nothing real is read without its stand-in */
static int test_marker(void)
{
    const char *t = getenv("SRS_TESTING");
    return (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
           getenv("SRS_BURNERD_SOCKET");
}

/* a test folder from env name: absolute, not "/" itself, shorter than 200 (gpu_tune.c's t_root takes the same root only
   below 200: a longer one would make it read the real cards); NULL = not usable */
static const char *test_dir(const char *name)
{
    const char *r = getenv(name);
    char rp[PATH_MAX];
    if (!testing() || !r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;
    return r;
}

/* what to put in front of /sys: "" = the real system, a made-up root in a test, NULL = read nothing (a test without one) */
static const char *sys_root(void)
{
    const char *r = test_dir("SRS_TEST_SYSFS_ROOT");
    if (r) return r;
    return test_marker() ? NULL : "";
}

/* the folder standing in for /proc; NULL = read nothing */
static const char *proc_dir(void)
{
    const char *r = test_dir("SRS_TEST_BOOTCHECK_PROC");
    if (r) return r;
    return test_marker() ? NULL : "/proc";
}

/* ---- small readers ------------------------------------------------------------------------------------------------- */
/* the whole file (at most cap bytes), NUL-terminated; malloc'd, NULL when it cannot be read */
static char *slurp(const char *path, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n = 0, sz = 8192;
    char *b;
    if (!f) return NULL;
    if (!(b = malloc(sz + 1))) { fclose(f); return NULL; }
    for (;;) {
        size_t got;
        if (n == sz) {
            char *t;
            if (sz >= cap) break;
            sz = sz * 2 > cap ? cap : sz * 2;
            if (!(t = realloc(b, sz + 1))) { free(b); fclose(f); return NULL; }
            b = t;
        }
        got = fread(b + n, 1, sz - n, f);
        if (!got) break;
        n += got;
    }
    fclose(f);
    b[n] = 0;
    for (size_t i = 0; i < n; i++) if (!b[i]) b[i] = ' ';   /* a NUL inside must not end the text early */
    return b;
}

static void trim(char *s)
{
    size_t l = strlen(s), i = 0;
    while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

/* the first line of a file, trimmed; 0 = read and not empty */
static int line_of(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (!f) return -1;
    if (!fgets(out, (int)n, f)) out[0] = 0;
    fclose(f);
    out[strcspn(out, "\n")] = 0;
    trim(out);
    return out[0] ? 0 : -1;
}

/* the line of text t that starts at p, copied (bounded) */
static void copy_line(const char *p, char *out, size_t n)
{
    size_t l = strcspn(p, "\n");
    if (!n) return;
    if (l >= n) l = n - 1;
    memcpy(out, p, l);
    out[l] = 0;
    trim(out);
}

static void put(bc_snap *s, const char *key, int part, int ok, const char *val) { bc_snap_set(s, key, part, ok, val); }
static void putf(bc_snap *s, const char *key, int part, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void putf(bc_snap *s, const char *key, int part, const char *fmt, ...)
{
    char v[BC_VAL];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    bc_snap_set(s, key, part, 1, v);
}

/* a text longer than an item holds: its start and a checksum of the whole, so a change past the cut is still seen.
   4.3 final review (X7): the cut falls on a space - the start is kept up to its last whole word - so an identifier at the
   cut (resume=UUID=..., a serial) is never stored as a fragment, which the redaction could not know; a text with no
   space before the cut keeps none of its start */
static void fit(const char *in, char *out, size_t n)
{
    size_t l = strlen(in), k = n > 32 ? n - 32 : 0;
    unsigned h = 2166136261u;
    if (l < n) { snprintf(out, n, "%s", in); return; }
    for (size_t i = 0; i < l; i++) h = (h ^ (unsigned char)in[i]) * 16777619u;
    if (k > l) k = l;
    if (k < l && in[k] != ' ') while (k && in[k - 1] != ' ') k--;   /* inside a word: back to its start */
    while (k && in[k - 1] == ' ') k--;
    snprintf(out, n, "%.*s... (cut, check %08x)", (int)k, in, h);
}

/* ---- /proc/cpuinfo ----------------------------------------------------------------------------------------------- */
typedef struct { int ok, has_mc; char vendor[32], model[96], why[96]; int family, cpu_model; unsigned long mc; } cpuinfo_t;

static void cpuinfo_read(cpuinfo_t *c)
{
    const char *pd = proc_dir();
    char p[600], *t, *l;
    memset(c, 0, sizeof *c);
    c->family = c->cpu_model = -1;
    if (!pd) { snprintf(c->why, sizeof c->why, "%s", TEST_NOT_READ); return; }
    snprintf(p, sizeof p, "%s/cpuinfo", pd);
    if (!(t = slurp(p, 1 << 20))) { snprintf(c->why, sizeof c->why, "/proc/cpuinfo could not be read"); return; }
    for (l = t; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        const char *colon;
        char k[32], v[128];
        size_t kl;
        if (*l == '\n') break;                               /* the first processor's block only */
        if (!(colon = strchr(l, ':')) || colon > l + strcspn(l, "\n")) continue;
        kl = (size_t)(colon - l);
        if (kl >= sizeof k) continue;
        memcpy(k, l, kl); k[kl] = 0; trim(k);
        copy_line(colon + 1, v, sizeof v);
        if (!strcmp(k, "vendor_id")) snprintf(c->vendor, sizeof c->vendor, "%s", v);
        else if (!strcmp(k, "model name")) snprintf(c->model, sizeof c->model, "%s", v);
        else if (!strcmp(k, "cpu family")) c->family = atoi(v);
        else if (!strcmp(k, "model")) c->cpu_model = atoi(v);
        else if (!strcmp(k, "microcode")) {
            char *end;
            unsigned long x = strtoul(v, &end, 16);
            if (end != v) { c->mc = x; c->has_mc = 1; }
        }
    }
    free(t);
    c->ok = c->vendor[0] != 0;
    if (!c->ok) snprintf(c->why, sizeof c->why, "/proc/cpuinfo names no CPU maker");
}

/* ---- the root part ------------------------------------------------------------------------------------------------- */
/* dmidecode.txt: "\tKey: value" of the inst-th structure of DMI type `type`; 1 = found */
static int dmi_get(const char *t, int type, int inst, const char *key, char *out, size_t n)
{
    int cur = -1, seen = -1;
    size_t kl = strlen(key);
    out[0] = 0;
    for (const char *p = t; p && *p; ) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (!strncmp(p, "Handle 0x", 9)) {
            const char *ty = strstr(p, "DMI type ");
            cur = ty && ty < p + l ? atoi(ty + 9) : -1;
            if (cur == type) seen++;
        } else if (cur == type && seen == inst && p[0] == '\t' && p[1] != '\t' && l > kl + 2 && !strncmp(p + 1, key, kl) &&
                   p[1 + kl] == ':') {
            copy_line(p + 2 + kl, out, n);
            return 1;
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

static int dmi_count(const char *t, int type)
{
    char pat[32];
    int n = 0;
    snprintf(pat, sizeof pat, "DMI type %d,", type);
    for (const char *p = t; (p = strstr(p, pat)); p += strlen(pat)) n++;
    return n;
}

static void root_dmi(const char *dir, bc_snap *s)
{
    char p[1200], a[BC_VAL], b[BC_VAL], v[BC_VAL];
    char *t;
    const char *none = "not in the root data (dmidecode)";
    snprintf(p, sizeof p, "%s/dmidecode.txt", dir);
    t = slurp(p, 4 << 20);
    if (!t || !dmi_count(t, 0)) {
        static const char *const k[] = { "board", "bios.version", "bios.date", "bios.agesa", "mem.dimms" };
        for (size_t i = 0; i < sizeof k / sizeof *k; i++) put(s, k[i], BC_PART_ROOT, 0, none);
        free(t);
        return;
    }
    dmi_get(t, 2, 0, "Manufacturer", a, sizeof a);
    dmi_get(t, 2, 0, "Product Name", b, sizeof b);
    if (a[0] || b[0]) putf(s, "board", BC_PART_ROOT, "%s%s%s", a, a[0] && b[0] ? " " : "", b);
    else put(s, "board", BC_PART_ROOT, 0, "not in the BIOS tables");
    if (dmi_get(t, 0, 0, "Version", v, sizeof v) && v[0]) put(s, "bios.version", BC_PART_ROOT, 1, v);
    else put(s, "bios.version", BC_PART_ROOT, 0, "not in the BIOS tables");
    if (dmi_get(t, 0, 0, "Release Date", v, sizeof v) && v[0]) put(s, "bios.date", BC_PART_ROOT, 1, v);
    else put(s, "bios.date", BC_PART_ROOT, 0, "not in the BIOS tables");
    /* AGESA: type 40's string as sec_machine.c reads it ("AGESA!V9 ComboAm5PI 1.3.0.1d" -> "ComboAm5PI 1.3.0.1d") */
    {
        int found = 0, n40 = dmi_count(t, 40);
        for (int i = 0; i < n40 && i < 64 && !found; i++) {
            const char *q;
            if (!dmi_get(t, 40, i, "String", v, sizeof v) || !(q = strstr(v, "AGESA"))) continue;
            q += 5;
            if (*q == '!') while (*q && *q != ' ') q++;
            while (*q == ' ' || *q == ':') q++;
            if (*q) { put(s, "bios.agesa", BC_PART_ROOT, 1, q); found = 1; }
        }
        if (!found) put(s, "bios.agesa", BC_PART_ROOT, 0, "not in the BIOS tables");
    }
    /* DIMMs: type 17 with a module; "2 x 16 GB PART" when all alike, else each "16 GB PART" */
    {
        char sz[8][32], pn[8][64];
        int n = 0, n17 = dmi_count(t, 17), same = 1;
        for (int i = 0; i < n17 && i < 64; i++) {
            char z[64], q[64];
            if (!dmi_get(t, 17, i, "Size", z, sizeof z) || !z[0] || strstr(z, "No Module") || !strcmp(z, "Unknown")) continue;
            dmi_get(t, 17, i, "Part Number", q, sizeof q);
            if (!strcmp(q, "Unknown") || !strcmp(q, "Not Specified")) q[0] = 0;
            if (n < 8) {
                snprintf(sz[n], sizeof sz[n], "%s", z);
                snprintf(pn[n], sizeof pn[n], "%s", q);
                if (n && (strcmp(sz[n], sz[0]) || strcmp(pn[n], pn[0]))) same = 0;
            }
            n++;
        }
        if (!n) put(s, "mem.dimms", BC_PART_ROOT, 0, "no modules listed in the BIOS tables");
        else if (same && n <= 8) putf(s, "mem.dimms", BC_PART_ROOT, "%d x %s%s%s", n, sz[0], pn[0][0] ? " " : "", pn[0]);
        else {
            char out[BC_VAL * 2] = "";
            size_t o = 0;
            o += (size_t)snprintf(out + o, sizeof out - o, "%d modules:", n);
            for (int i = 0; i < n && i < 8 && o < sizeof out; i++)
                o += (size_t)snprintf(out + o, sizeof out - o, "%s %s%s%s", i ? "," : "", sz[i], pn[i][0] ? " " : "", pn[i]);
            fit(out, v, sizeof v);
            put(s, "mem.dimms", BC_PART_ROOT, 1, v);
        }
    }
    free(t);
}

/* the spd5118 modules' SPD profiles; 1 = at least one module decoded */
static int spd_any(mt_spd *out, char *why, size_t wn)
{
    const char *d = getenv("SRS_SPD_DIR");
    DIR *dir;
    struct dirent *e;
    int got = 0;
    if (!d || !*d) {
        if (test_marker()) { snprintf(why, wn, "%s", TEST_NOT_READ); return 0; }
        d = "/sys/bus/i2c/drivers/spd5118";
    }
    if (!(dir = opendir(d))) { snprintf(why, wn, "the modules' SPD could not be read (no spd5118 driver)"); return 0; }
    while (!got && (e = readdir(dir))) {
        char p[1200];
        FILE *f;
        unsigned char buf[2048];
        size_t n;
        if (!isdigit((unsigned char)e->d_name[0]) || !strchr(e->d_name, '-')) continue;   /* i2c clients: "1-0051" */
        snprintf(p, sizeof p, "%s/%s/eeprom", d, e->d_name);
        if (!(f = fopen(p, "rb"))) continue;
        n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        mt_spd_decode(buf, n, out);
        got = out->ok;
    }
    closedir(dir);
    if (!got) snprintf(why, wn, "the modules' SPD could not be read");
    return got;
}

static void root_umc(const char *dir, bc_snap *s)
{
    static mt_umc ch[MT_NCH];   /* about 18 KB: not on the stack */
    char p[1200], why[160] = "";
    char *t;
    int n = 0, first = -1, nd;
    const mt_def *defs = mt_defs(&nd);
    snprintf(p, sizeof p, "%s/umc.txt", dir);
    t = slurp(p, 1 << 20);
    if (!t) snprintf(why, sizeof why, "not in the root data (memory controller)");
    else if (strstr(t, "# not read")) snprintf(why, sizeof why, "no ryzen_smu driver");
    else if ((n = mt_umc_parse(t, ch)) <= 0) snprintf(why, sizeof why, "the memory controller is not read on this CPU");
    free(t);
    for (int i = 0; i < MT_NCH && n > 0; i++) if (ch[i].present) { first = i; break; }
    int mts = first >= 0 ? mt_umc_mts(&ch[first]) : 0;
    if (first >= 0 && mts > 0) putf(s, "mem.mts", BC_PART_ROOT, "%d MT/s", mts);
    else put(s, "mem.mts", BC_PART_ROOT, 0, why[0] ? why : "not read");
    /* the primary timings (mt_defs group "Primary"): one number, or "A 30, B 32" when the channels differ */
    for (int k = 0; k < nd; k++) {
        char key[BC_KEY], v[BC_VAL] = "";
        int vals[MT_NCH], same = 1, any = 0, have = 1;
        if (strcmp(defs[k].group, "Primary")) continue;
        snprintf(key, sizeof key, "mem.timing.%s", defs[k].name);
        if (first < 0) { put(s, key, BC_PART_ROOT, 0, why[0] ? why : "not read"); continue; }
        for (int i = 0; i < MT_NCH; i++) {
            vals[i] = -1;
            if (!ch[i].present) continue;
            vals[i] = mt_field(&ch[i], defs[k].off, defs[k].hi, defs[k].lo);
            if (vals[i] < 0) have = 0;
            if (any && vals[i] != vals[first]) same = 0;
            any = 1;
        }
        if (!have) { put(s, key, BC_PART_ROOT, 0, "not read"); continue; }
        if (same) snprintf(v, sizeof v, "%d", vals[first]);
        else for (int i = 0; i < MT_NCH; i++)
            if (vals[i] >= 0) snprintf(v + strlen(v), sizeof v - strlen(v), "%s%c %d", v[0] ? ", " : "", 'A' + i, vals[i]);
        put(s, key, BC_PART_ROOT, 1, v);
    }
    /* EXPO / XMP: the live speed, tCL and tRCD against each profile of the modules' SPD */
    if (first < 0 || mts <= 0) { put(s, "mem.expo", BC_PART_ROOT, 0, why[0] ? why : "not read"); return; }
    {
        static mt_spd sp;
        char sw[160] = "";
        int cl = mt_field(&ch[first], 0x50204, 5, 0), rcd = mt_field(&ch[first], 0x50204, 21, 16);
        /* only timings that were read: an absent register (-1) would match no profile and look like "off" */
        if (cl <= 0 || rcd <= 0) { put(s, "mem.expo", BC_PART_ROOT, 0, "not read"); return; }
        if (!spd_any(&sp, sw, sizeof sw)) { put(s, "mem.expo", BC_PART_ROOT, 0, sw); return; }
#define MATCHES(pr) ((pr).valid && (pr).mts == mts && (pr).cl == cl && (pr).rcd == rcd)
        for (int k = 0; k < 2; k++) if (MATCHES(sp.expo[k])) { putf(s, "mem.expo", BC_PART_ROOT, "EXPO profile %d", k + 1); return; }
        for (int k = 0; k < 3; k++) if (MATCHES(sp.xmp[k])) { putf(s, "mem.expo", BC_PART_ROOT, "XMP profile %d", k + 1); return; }
        if (sp.jedec.valid && sp.jedec.mts == mts) { put(s, "mem.expo", BC_PART_ROOT, 1, "off (JEDEC)"); return; }
#undef MATCHES
        put(s, "mem.expo", BC_PART_ROOT, 1, "off (own settings)");
    }
}

static void root_il(const char *dir, bc_snap *s)
{
    char p[1200], why[160] = "";
    char *t;
    int checked = 0, r;
    cpuinfo_t c;
    cpuinfo_read(&c);
    snprintf(p, sizeof p, "%s/boot-check/df.txt", dir);
    t = slurp(p, 64 << 10);
    r = bc_il_decode(t, c.family, c.cpu_model, &checked, why, sizeof why);
    free(t);
    if (checked && r == BC_IL_ON) put(s, "mem.interleave", BC_PART_ROOT, 1, "on");
    else if (checked && r == BC_IL_OFF) put(s, "mem.interleave", BC_PART_ROOT, 1, "off");
    else put(s, "mem.interleave", BC_PART_ROOT, 0, why[0] ? why : "not read");
}

/* boot.txt of the root cache: 1 = it names this start-up (and *collected = its time) */
static int root_this_boot(const char *dir, long long *collected)
{
    char p[1200], id[33], *t, *q;
    int ok = 0;
    *collected = 0;
    if (!dir || bc_boot_id(id)) return 0;
    snprintf(p, sizeof p, "%s/boot-check/boot.txt", dir);
    if (!(t = slurp(p, 4096))) return 0;
    for (q = t; q && *q; q = strchr(q, '\n') ? strchr(q, '\n') + 1 : NULL) {
        if (!strncmp(q, "boot_id=", 8)) {
            size_t l = strcspn(q + 8, "\r\n");
            ok = l == 32 && !strncmp(q + 8, id, 32);
        } else if (!strncmp(q, "collected=", 10)) *collected = strtoll(q + 10, NULL, 10);
    }
    free(t);
    return ok;
}

void bc_collect_root(const char *root_cache, bc_snap *s)
{
    long long collected;
    if (!s) return;
    if (!s->boot_id[0]) { char id[33]; if (!bc_boot_id(id)) snprintf(s->boot_id, sizeof s->boot_id, "%s", id); }
    if (!root_this_boot(root_cache, &collected)) {
        /* every root item, so the page lists what is still to come; the part does not count (bootcheck_state.c) */
        static const char *const k[] = { "board", "bios.version", "bios.date", "bios.agesa", "mem.dimms", "mem.mts", "mem.expo" };
        int nd;
        const mt_def *defs = mt_defs(&nd);
        for (size_t i = 0; i < sizeof k / sizeof *k; i++) put(s, k[i], BC_PART_ROOT, 0, NOT_THIS_BOOT);
        for (int i = 0; i < nd; i++)
            if (!strcmp(defs[i].group, "Primary")) {
                char key[BC_KEY];
                snprintf(key, sizeof key, "mem.timing.%s", defs[i].name);
                put(s, key, BC_PART_ROOT, 0, NOT_THIS_BOOT);
            }
        put(s, "mem.interleave", BC_PART_ROOT, 0, NOT_THIS_BOOT);
        return;
    }
    root_dmi(root_cache, s);
    root_umc(root_cache, s);
    root_il(root_cache, s);
    s->parts |= BC_PART_ROOT;
    s->t_root = collected > 0 ? collected : (long long)time(NULL);
}

/* ---- the user part ------------------------------------------------------------------------------------------------- */
static const char *co_why(const cs_read *r)
{
    switch (r->state) {
    case COS_NO_SERVICE: return "no srs-burnerd";
    case COS_NO_DRIVER:  return "no ryzen_smu driver";
    case COS_UNRELIABLE: return "unreliable read";
    case COS_NOT_YET:    return "not read on this CPU yet";
    case COS_FAILED:     return r->why[0] ? r->why : "could not be read";
    case COS_NOT_ASKED:  return r->why[0] ? r->why : "not asked";
    default:             return "not read";
    }
}

/* the PM table folder, or NULL with why ("no ryzen_smu driver" when the folder is not there) */
static const char *pm_dir(char *why, size_t wn)
{
    struct stat st;
    const char *d = cpm_report_dir(why, wn);
    if (!d) return NULL;
    if (stat(d, &st) || !S_ISDIR(st.st_mode)) { snprintf(why, wn, "no ryzen_smu driver"); return NULL; }
    return d;
}

static const char *cpm_state_why(int st)
{
    return st == CPM_NOT_READ ? "not read on this CPU yet" : st == CPM_OUT_OF_RANGE ? "unreliable read" : "not in this CPU's PM table";
}

static void user_fabric(bc_snap *s)
{
    static const struct { int id; const char *key; } f[3] = { { CPMF_FCLK, "mem.fclk" }, { CPMF_UCLK, "mem.uclk" }, { CPMF_MCLK, "mem.mclk" } };
    char why[300] = "";
    cpm_vals *v = calloc(1, sizeof *v);
    const char *d = pm_dir(why, sizeof why);
    double x[3] = { 0, 0, 0 };
    int ok[3] = { 0, 0, 0 };
    if (!v) snprintf(why, sizeof why, "out of memory");
    else if (d && cpm_load_fabric(d, v, why, sizeof why) == 0)
        for (int i = 0; i < 3; i++) {
            int st = cpm_get(v, f[i].id, &x[i]);
            ok[i] = st == CPM_OK;
            if (ok[i]) putf(s, f[i].key, BC_PART_USER, "%.0f MHz", x[i]);
            else put(s, f[i].key, BC_PART_USER, 0, cpm_state_why(st));
        }
    else for (int i = 0; i < 3; i++) put(s, f[i].key, BC_PART_USER, 0, why[0] ? why : "not read");
    if (!ok[1] || !ok[2]) {
        const bc_item *u = bc_snap_get(s, !ok[1] ? "mem.uclk" : "mem.mclk");
        put(s, "mem.ratio", BC_PART_USER, 0, u && !u->ok ? u->val : "not read");
    }
    else put(s, "mem.ratio", BC_PART_USER, 1, x[1] > x[2] * 0.75 ? "1:1" : "1:2");   /* as the Memory Timings page */
    free(v);
}

static void user_pbo(bc_snap *s, const char *sr)
{
    static const struct { int id; const char *key, *unit; } f[3] = {
        { CPMF_PPT_LIMIT, "cpu.pbo.ppt", "W" }, { CPMF_TDC_LIMIT, "cpu.pbo.tdc", "A" }, { CPMF_EDC_LIMIT, "cpu.pbo.edc", "A" } };
    char why[300] = "";
    cpm_vals *v = calloc(1, sizeof *v);
    ct_core *cores = calloc(CT_MAX_CORES, sizeof *cores);
    const char *d = pm_dir(why, sizeof why);
    int ncore = 0, loaded = 0;
    if (!v || !cores) snprintf(why, sizeof why, "out of memory");
    else if (d) {
        if (!sr) snprintf(why, sizeof why, "%s", TEST_NOT_READ);
        else if ((ncore = ct_cores_at(sr, cores, CT_MAX_CORES)) <= 0) snprintf(why, sizeof why, "the CPU list could not be read");
        else loaded = cpm_load(d, ncore, v, why, sizeof why) == 0;
    }
    for (int i = 0; i < 3; i++) {
        double x;
        int st = loaded ? cpm_get(v, f[i].id, &x) : CPM_NOT_MAPPED;
        if (loaded && st == CPM_OK) putf(s, f[i].key, BC_PART_USER, "%.0f %s", x, f[i].unit);
        else put(s, f[i].key, BC_PART_USER, 0, loaded ? cpm_state_why(st) : why[0] ? why : "not read");
    }
    free(v);
    free(cores);
}

static void user_co(bc_snap *s)
{
    cs_read *r = calloc(1, sizeof *r);
    if (!r) { put(s, "cpu.co", BC_PART_USER, 0, "out of memory"); return; }
    gtune_cpu_co(r);
    if (r->state == COS_OK && r->n > 0) {
        for (int i = 0; i < r->n && i < CT_MAX_CORES; i++) {
            char key[BC_KEY];
            snprintf(key, sizeof key, "cpu.co.%d", r->core[i]);
            putf(s, key, BC_PART_USER, "%d", r->co[i]);
        }
    } else put(s, "cpu.co", BC_PART_USER, 0, co_why(r));
    free(r);
}

static void user_pstate(bc_snap *s, const char *sr)
{
    cpw_ps_state *ps;
    if (!sr) {
        put(s, "cpu.boost", BC_PART_USER, 0, TEST_NOT_READ);
        put(s, "cpu.epp", BC_PART_USER, 0, TEST_NOT_READ);
        put(s, "cpu.pstate_driver", BC_PART_USER, 0, TEST_NOT_READ);
        return;
    }
    if (!(ps = calloc(1, sizeof *ps)) || cpw_ps_read(sr, ps) < 0) {
        const char *w = ps && ps->why[0] ? ps->why : "the CPU list could not be read";
        put(s, "cpu.boost", BC_PART_USER, 0, w);
        put(s, "cpu.epp", BC_PART_USER, 0, w);
        put(s, "cpu.pstate_driver", BC_PART_USER, 0, w);
        free(ps);
        return;
    }
    if (ps->boost >= 0) put(s, "cpu.boost", BC_PART_USER, 1, ps->boost ? "on" : "off");
    else put(s, "cpu.boost", BC_PART_USER, 0, "this CPU driver has no boost switch");
    if (ps->epp[0]) put(s, "cpu.epp", BC_PART_USER, 1, ps->epp_mixed ? "mixed (the cores differ)" : ps->epp);
    else put(s, "cpu.epp", BC_PART_USER, 0, ps->epp_why[0] ? ps->epp_why : "this CPU driver has no EPP setting");
    if (ps->driver[0] && ps->mode[0]) putf(s, "cpu.pstate_driver", BC_PART_USER, "%s (%s)", ps->driver, ps->mode);
    else if (ps->driver[0]) put(s, "cpu.pstate_driver", BC_PART_USER, 1, ps->driver);
    else put(s, "cpu.pstate_driver", BC_PART_USER, 0, "no CPU frequency driver");
    free(ps);
}

/* 4.3.1: the Mesa version, with no GPU context and no package query: Mesa 24.2 and newer install one driver library
   named after the version (libgallium-<version>.so), and a build from git also holds "<version> (git-<commit>)" as text.
   Read-only: the folder names are listed and the one library is read and searched. Looked for in the system's library
   folders; "not readable here" stays for an older Mesa (no such file), for a PC with no Mesa, for two different versions
   side by side, and inside a sandbox whose own Mesa lies elsewhere. A 32-bit copy of the same version is the same answer */
#define MESA_LIB_MAX (512u << 20)
static int mesa_ver_ok(const char *v, size_t l)
{
    if (!l || l >= 48 || !isdigit((unsigned char)v[0])) return 0;
    for (size_t i = 0; i < l; i++) if (!isalnum((unsigned char)v[i]) && !strchr(".-_+~", v[i])) return 0;
    return 1;
}
static void mesa_scan_dir(const char *dir, char *ver, size_t nv, char *file, size_t nf, int *clash)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) return;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l <= 15 || strncmp(e->d_name, "libgallium-", 11) || strcmp(e->d_name + l - 3, ".so")) continue;
        if (!mesa_ver_ok(e->d_name + 11, l - 14)) continue;
        if (!ver[0]) {
            snprintf(ver, nv, "%.*s", (int)(l - 14), e->d_name + 11);
            snprintf(file, nf, "%s/%s", dir, e->d_name);
        } else if (strlen(ver) != l - 14 || strncmp(ver, e->d_name + 11, l - 14)) *clash = 1;
    }
    closedir(d);
}
/* the commit of a build from git: "<version> (git-<7 or more hex digits>)" somewhere in the library. Read in blocks
   (never mapped: a file cut short under a mapping would end the program), each block starting with the tail of the one
   before so a text across the border is found. 1 = searched to the end (git "" when there is none), 0 = not readable */
static int mesa_git(const char *file, const char *ver, char *git, size_t ng)
{
    enum { BLK = 1 << 20, KEEP = 128 };
    char pat[64], *buf;
    int pl = snprintf(pat, sizeof pat, "%s (git-", ver), fd, ok = 0;
    size_t have = 0;
    unsigned long long total = 0;
    struct stat st;
    git[0] = 0;
    if ((fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) < 0) return 0;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (unsigned long long)st.st_size > MESA_LIB_MAX ||
        !(buf = malloc(BLK + KEEP))) { close(fd); return 0; }
    for (;;) {
        ssize_t r = read(fd, buf + have, BLK);
        const char *h, *end;
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r > 0) { total += (unsigned long long)r; if (total > MESA_LIB_MAX) break; have += (size_t)r; }
        end = buf + have;
        h = memmem(buf, have, pat, (size_t)pl);
        if (!r && !h) { ok = 1; break; }
        if (h && (!r || end - h >= pl + (int)ng + 1)) {    /* the whole id is inside this block, or the file ends here */
            size_t k = 0;
            for (h += pl; h < end && isxdigit((unsigned char)*h) && k + 1 < ng; h++) git[k++] = *h;
            git[k] = 0;
            if (k < 7 || h >= end || *h != ')') git[0] = 0;            /* not a commit id as Mesa writes it: the version alone */
            ok = 1;
            break;
        }
        if (have > KEEP) { memmove(buf, end - KEEP, KEEP); have = KEEP; }
    }
    free(buf);
    close(fd);
    if (!ok) git[0] = 0;
    return ok;
}
static void user_mesa(bc_snap *s, const char *sr)
{
    static const char *const dirs[] = { "/usr/lib", "/usr/lib64", "/usr/lib/x86_64-linux-gnu", "/usr/lib/aarch64-linux-gnu",
                                        "/usr/lib32", "/usr/lib/i386-linux-gnu", NULL };
    char ver[48] = "", file[700] = "", p[640], git[24] = "";
    int clash = 0;
    if (!sr) { put(s, "os.mesa", BC_PART_USER, 0, TEST_NOT_READ); return; }
    for (int i = 0; dirs[i]; i++) { snprintf(p, sizeof p, "%s%s", sr, dirs[i]); mesa_scan_dir(p, ver, sizeof ver, file, sizeof file, &clash); }
    if (!ver[0] || clash) { put(s, "os.mesa", BC_PART_USER, 0, clash ? "not readable here (more than one Mesa version is installed)" : "not readable here"); return; }
    /* a library that cannot be read is "not readable", never the version alone: a git build must not look changed */
    if (!mesa_git(file, ver, git, sizeof git)) { put(s, "os.mesa", BC_PART_USER, 0, "not readable here (the Mesa library could not be read)"); return; }
    if (git[0]) putf(s, "os.mesa", BC_PART_USER, "%s (git-%s)", ver, git);
    else put(s, "os.mesa", BC_PART_USER, 1, ver);
}

static void user_sched(bc_snap *s, const char *sr)
{
    char p[600], v[96];
    if (!sr) { put(s, "os.scheduler", BC_PART_USER, 0, TEST_NOT_READ); return; }
    snprintf(p, sizeof p, "%s/sys/kernel/sched_ext/root/ops", sr);
    if (!line_of(p, v, sizeof v)) putf(s, "os.scheduler", BC_PART_USER, "%s (sched_ext)", v);
    else put(s, "os.scheduler", BC_PART_USER, 1, "built-in");
}

/* the amdgpu firmware versions of one card (sysfs fw_version/, no GPU context): "SMC 0x..., SOS 0x..., MES 0x..." */
static int amdgpu_fw(const char *sr, const char *card, char *out, size_t n)
{
    static const struct { const char *file, *name; } fw[] = {
        { "smc_fw_version", "SMC" }, { "sos_fw_version", "SOS" }, { "mes_fw_version", "MES" }, { "rlc_fw_version", "RLC" },
        { "mec_fw_version", "MEC" }, { "sdma_fw_version", "SDMA" }, { "vcn_fw_version", "VCN" } };
    size_t o = 0;
    out[0] = 0;
    for (size_t i = 0; i < sizeof fw / sizeof *fw && o < n; i++) {
        char p[700], v[48];
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/fw_version/%s", sr, card, fw[i].file);
        if (line_of(p, v, sizeof v)) continue;
        o += (size_t)snprintf(out + o, n - o, "%s%s %s", o ? ", " : "", fw[i].name, v);
    }
    return out[0] != 0;
}

/* the AMD cards of st in PCI address order (the DRM card numbers can swap between start-ups); the count */
static const gtune_status *g_sort_st;
static int by_pci(const void *a, const void *b)
{
    return strcmp(g_sort_st->gpu[*(const int *)a].pci, g_sort_st->gpu[*(const int *)b].pci);
}
static int amd_cards(const gtune_status *st, int idx[GTN_MAXGPU])
{
    int n = 0;
    for (int i = 0; i < st->ngpu && i < GTN_MAXGPU; i++)
        if (st->gpu[i].vendor && !strcmp(st->gpu[i].vendor, "amd")) idx[n++] = i;
    g_sort_st = st;   /* (qsort has no context argument; the collectors run on one thread) */
    qsort(idx, (size_t)n, sizeof *idx, by_pci);
    return n;
}

static void user_gpu(bc_snap *s, const char *sr)
{
    gtune_status *st;
    int n = 0, fw = 0, asleep = 0;
    char fwv[BC_VAL] = "";
    if (!sr) { put(s, "os.amdgpu_fw", BC_PART_USER, 0, TEST_NOT_READ); return; }
    if (!(st = calloc(1, sizeof *st))) { put(s, "os.amdgpu_fw", BC_PART_USER, 0, "out of memory"); return; }
    gtune_read(st, 0);   /* never wakes a sleeping card */
    int idx[GTN_MAXGPU], na = amd_cards(st, idx);
    for (int j = 0; j < na; j++) {
        const gtune_gpu *g = &st->gpu[idx[j]];
        char k[BC_KEY], p[700], v[BC_VAL];
        int gi = n++;
#define KEY(sfx) (snprintf(k, sizeof k, "gpu%d.%s", gi, sfx), k)
        if (g->asleep) {
            static const char *const sfx[] = { "od.voltage_mv", "od.sclk_off", "od.mclk_max", "power_cap_w", "vbios" };
            for (size_t j = 0; j < sizeof sfx / sizeof *sfx; j++) put(s, KEY(sfx[j]), BC_PART_USER, 0, "card asleep");
            asleep++;
            continue;
        }
        {
            const char *odw = g->od == 0 ? "OverDrive is off" : g->od == 2 ? "not on this card" : "not readable here";
            if (g->od == 1 && g->vo_mv != GTN_NONE) putf(s, KEY("od.voltage_mv"), BC_PART_USER, "%d mV", g->vo_mv);
            else put(s, KEY("od.voltage_mv"), BC_PART_USER, 0, g->od == 1 ? "not on this card" : odw);
            if (g->od == 1 && g->sclk_off_mhz != GTN_NONE) putf(s, KEY("od.sclk_off"), BC_PART_USER, "%d MHz", g->sclk_off_mhz);
            else put(s, KEY("od.sclk_off"), BC_PART_USER, 0, g->od == 1 ? "not on this card" : odw);
            if (g->od == 1 && g->mclk_max_mhz != GTN_NONE) putf(s, KEY("od.mclk_max"), BC_PART_USER, "%d MHz", g->mclk_max_mhz);
            else put(s, KEY("od.mclk_max"), BC_PART_USER, 0, g->od == 1 ? "not on this card" : odw);
        }
        if (g->cap_w != GTN_NONE && g->cap_w > 0) putf(s, KEY("power_cap_w"), BC_PART_USER, "%d W", g->cap_w);
        else put(s, KEY("power_cap_w"), BC_PART_USER, 0, "not readable here");
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/vbios_version", sr, g->card);
        if (!strchr(g->card, '/') && !line_of(p, v, sizeof v)) put(s, KEY("vbios"), BC_PART_USER, 1, v);
        else put(s, KEY("vbios"), BC_PART_USER, 0, "not readable here");
#undef KEY
        if (!fw && !strchr(g->card, '/') && amdgpu_fw(sr, g->card, fwv, sizeof fwv)) fw = 1;
    }
    if (fw) put(s, "os.amdgpu_fw", BC_PART_USER, 1, fwv);
    else put(s, "os.amdgpu_fw", BC_PART_USER, 0, !n ? "no AMD graphics card" : asleep == n ? "card asleep" : "not readable here");
    free(st);
}

/* the running kernel, its command line and the CPU's microcode, read live at login (they need no root):
   uname(2), /proc/cmdline, /proc/cpuinfo's "microcode" (the first CPU). A test reads the /proc stand-in's
   cmdline and sys/kernel/osrelease, never the real PC's */
static void user_live(bc_snap *s, const cpuinfo_t *c)
{
    const char *pd = proc_dir(), *fx = test_dir("SRS_TEST_BOOTCHECK_PROC");
    char p[600], v[BC_VAL], *t;
    if (c->has_mc) putf(s, "cpu.microcode", BC_PART_USER, "0x%08lx", c->mc);
    else put(s, "cpu.microcode", BC_PART_USER, 0, !pd ? TEST_NOT_READ : c->vendor[0] ? "not in /proc/cpuinfo" : c->why);
    if (!pd) put(s, "os.kernel", BC_PART_USER, 0, TEST_NOT_READ);
    else if (fx) {
        snprintf(p, sizeof p, "%s/sys/kernel/osrelease", fx);
        if (!line_of(p, v, sizeof v) && v[0]) put(s, "os.kernel", BC_PART_USER, 1, v);
        else put(s, "os.kernel", BC_PART_USER, 0, "not read");
    } else {
        struct utsname u;
        if (!uname(&u) && u.release[0]) { snprintf(v, sizeof v, "%s", u.release); put(s, "os.kernel", BC_PART_USER, 1, v); }
        else put(s, "os.kernel", BC_PART_USER, 0, "not read");
    }
    if (!pd) { put(s, "os.cmdline", BC_PART_USER, 0, TEST_NOT_READ); return; }
    snprintf(p, sizeof p, "%s/cmdline", pd);
    if ((t = slurp(p, 64 << 10))) {
        trim(t);
        if (t[0]) { fit(t, v, sizeof v); put(s, "os.cmdline", BC_PART_USER, 1, v); }
        else put(s, "os.cmdline", BC_PART_USER, 0, "not read");
        free(t);
    } else put(s, "os.cmdline", BC_PART_USER, 0, "not read");
}

void bc_collect_user(bc_snap *s)
{
    cpuinfo_t c;
    const char *sr = sys_root();
    if (!s) return;
    if (!s->boot_id[0]) { char id[33]; if (!bc_boot_id(id)) snprintf(s->boot_id, sizeof s->boot_id, "%s", id); }
    cpuinfo_read(&c);
    if (c.ok && c.model[0]) put(s, "cpu.model", BC_PART_USER, 1, c.model);
    else put(s, "cpu.model", BC_PART_USER, 0, c.why[0] ? c.why : "/proc/cpuinfo names no model");
    user_live(s, &c);
    if (c.ok && !strcmp(c.vendor, "AuthenticAMD")) {
        user_fabric(s);
        user_pbo(s, sr);
        user_co(s);
    } else {   /* never the PM table, the SMU or the service's CO read */
        static const char *const k[] = { "mem.fclk", "mem.uclk", "mem.mclk", "mem.ratio", "cpu.pbo.ppt", "cpu.pbo.tdc", "cpu.pbo.edc", "cpu.co" };
        const char *w = c.ok ? "not an AMD CPU" : c.why;
        for (size_t i = 0; i < sizeof k / sizeof *k; i++) put(s, k[i], BC_PART_USER, 0, w);
    }
    /* eCLK: measured (TSC against CPPC's nominal clock); a test without SRS_BASE_CLOCK_MHZ never measures the real one */
    {
        double b = test_marker() && !getenv("SRS_BASE_CLOCK_MHZ") ? -1 : cpu_clock_base_mhz(NULL, NULL);
        if (b > 0) putf(s, "cpu.eclk", BC_PART_USER, "%.2f MHz", b);
        else put(s, "cpu.eclk", BC_PART_USER, 0, b < 0 ? TEST_NOT_READ : "not measurable on this PC");
    }
    user_pstate(s, sr);
    put(s, "cpu.fmax", BC_PART_USER, 0, "not readable here");   /* cpw_limits never reads it */
    user_sched(s, sr);
    {   /* 4.3 Task 28: amd_x3d_vcache's cache preference switch, only where the file is. x3d_cache.c takes a made-up root only with
           SRS_TESTING=1 (and otherwise reads the real /sys): a test root it would not take is never handed over */
        const char *ts = getenv("SRS_TESTING");
        char v[BC_VAL];
        if (sr && (!*sr || (ts && !strcmp(ts, "1"))) && x3d_mode_value(v, sizeof v) == 1) {
            trim(v);
            if (v[0]) put(s, "os.x3d_mode", BC_PART_USER, 1, v);
            else put(s, "os.x3d_mode", BC_PART_USER, 0, "not readable here (the file is empty)");
        }
    }
    user_gpu(s, sr);
    user_mesa(s, sr);
    s->parts |= BC_PART_USER;
    s->t_user = (long long)time(NULL);
}

/* ---- the settle wait ----------------------------------------------------------------------------------------------- */
static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

static void nap(double s)
{
    struct timespec t;
    if (s <= 0) return;
    t.tv_sec = (time_t)s;
    t.tv_nsec = (long)((s - (double)t.tv_sec) * 1e9);
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

/* what the session's start-up applies change: each AMD card's OverDrive values and power limit, and the CO read */
typedef struct {
    int ngpu;
    struct { int asleep, od, vo, sclk, mclk, cap, lact_have, lact_matches; } g[GTN_MAXGPU];
    int co_state, co_n, co[CT_MAX_CORES];
    /* 4.3 final review A1: SRS's GPU service (srs-burnerd). boot_wait: it keeps a start-up profile of this user that is on and
       neither applied nor skipped in this start-up; svc_silent: its socket is there but it has not answered yet */
    int boot_wait, svc_silent;
} tune_now;

static void tune_read(tune_now *t)
{
    const char *sr = sys_root();
    cs_read *r = calloc(1, sizeof *r);
    memset(t, 0, sizeof *t);
    if (sr) {
        gtune_status *st = calloc(1, sizeof *st);
        if (st) {
            gtune_read(st, 0);
            t->svc_silent = st->svc.silent;
            t->boot_wait = st->svc.state == GSD_RUNNING && st->svc.boot_have && st->svc.boot_on && st->svc.boot_yours &&
                           !st->svc.boot_done && !st->svc.boot_skipped;
            int idx[GTN_MAXGPU], na = amd_cards(st, idx);
            for (int j = 0; j < na; j++) {
                const gtune_gpu *g = &st->gpu[idx[j]];
                int k = t->ngpu++;
                t->g[k].asleep = g->asleep; t->g[k].od = g->od; t->g[k].vo = g->vo_mv; t->g[k].sclk = g->sclk_off_mhz;
                t->g[k].mclk = g->mclk_max_mhz; t->g[k].cap = g->cap_w;
                t->g[k].lact_have = g->lact_have; t->g[k].lact_matches = g->lact_matches;
            }
            free(st);
        }
    }
    if (r) {
        gtune_cpu_co(r);
        t->co_state = r->state;
        if (r->state == COS_OK)
            for (int i = 0; i < r->n && i < CT_MAX_CORES; i++) t->co[t->co_n++] = r->co[i];
        free(r);
    }
}

/* LACT has applied its values to every card it has values for */
static int lact_done(const tune_now *t)
{
    for (int i = 0; i < t->ngpu; i++) if (t->g[i].lact_have && t->g[i].lact_matches != 1) return 0;
    return 1;
}

/* 4.3 final review A1: what the session's start-up applies still owe, in words (NULL = nothing). The start-up profile SRS's
   GPU service keeps is applied by the user's own autostart entry (srs-burner-startup.desktop: `burner startup run`, about half
   a minute after login), so a reading before that holds the card's values from before it - wait for it, but only while that
   entry is there (without it nobody asks for the profile in this session, and every login would wait for the cap). And
   while the service's socket is there but it has not answered yet (socket activation still starting it): with the entry the
   profile's state is not known yet, and a Curve Optimizer read that got no answer would be stored as "not readable" for
   the whole start-up. No socket (the service not set up), no ryzen_smu driver, a service that refuses: nothing to wait for */
static const char *still_coming(const tune_now *t)
{
    if (t->boot_wait && bpf_autostart_exists()) return "SRS's start-up GPU profile was not applied yet";
    if (t->svc_silent && (t->co_state == COS_FAILED || bpf_autostart_exists())) return "SRS's GPU service had not answered yet";
    return NULL;
}

static int boot_txt_here(const char *id)
{
    const char *h = getenv("HOME");
    char p[1200], *t, *q;
    int ok = 0;
    if (!h || h[0] != '/') return 0;
    snprintf(p, sizeof p, "%s/.cache/srs/root/boot-check/boot.txt", h);   /* srs-root's hand-over folder (sec_core.c) */
    if (!(t = slurp(p, 4096))) return 0;
    for (q = t; q && *q && !ok; q = strchr(q, '\n') ? strchr(q, '\n') + 1 : NULL)
        if (!strncmp(q, "boot_id=", 8)) ok = strcspn(q + 8, "\r\n") == 32 && !strncmp(q + 8, id, 32);
    free(t);
    return ok;
}

int bc_settle(int max_s, char *why, size_t wn)
{
    double t0 = now_s(), el;
    char id[33];
    const char *e = testing() ? getenv("SRS_TEST_BOOTCHECK_SETTLE_S") : NULL;
    const char *st = testing() ? getenv("SRS_TEST_BOOTCHECK_SETTLE_STEP_S") : NULL;
    double step = 5;
    int same = 1;   /* reads in a row with the same values */
    const char *owed;   /* still_coming's words for the last read */
    tune_now *a, *b;
    if (st && *st) { step = atof(st); if (!(step >= 0.05)) step = 0.05; if (step > 5) step = 5; }
    if (why && wn) why[0] = 0;
    if (e && *e) max_s = atoi(e);
    if (max_s < 0) max_s = 0;
    if (max_s > BC_SETTLE_MAX_S * 10) max_s = BC_SETTLE_MAX_S * 10;
    if (bc_boot_id(id)) {
        if (why && wn) snprintf(why, wn, "the boot ID could not be read");
        return 0;
    }
    /* 1. srs-root's data for this start-up (1 s polls) */
    for (;;) {
        if (boot_txt_here(id)) break;
        el = now_s() - t0;
        if (el >= max_s) {
            if (why && wn) snprintf(why, wn, "boot data not there yet");
            return (int)(el + 0.5);
        }
        nap(max_s - el < 1 ? max_s - el : 1);
    }
    /* 2. the card's and the CPU's tuning (5 s apart) until two reads agree and LACT has applied its values - or, when LACT's
       values never arrive (a stale settings file, LACT not running), until three reads in a row agree. Never while SRS's own
       start-up profile is still to be applied or its service has not answered yet (still_coming); the cap ends that too */
    a = calloc(1, sizeof *a);
    b = calloc(1, sizeof *b);
    if (!a || !b) { free(a); free(b); if (why && wn) snprintf(why, wn, "out of memory"); return (int)(now_s() - t0 + 0.5); }
    tune_read(a);
    owed = still_coming(a);
    for (;;) {
        el = now_s() - t0;
        if (el >= max_s) {
            if (why && wn) snprintf(why, wn, "%s", owed ? owed : "the settings were still changing");
            break;
        }
        nap(max_s - el < step ? max_s - el : step);
        tune_read(b);
        same = memcmp(a, b, sizeof *a) ? 1 : same + 1;
        owed = still_coming(b);
        if (!owed && same >= 2 && (lact_done(b) || same >= 3)) break;
        memcpy(a, b, sizeof *a);
    }
    free(a);
    free(b);
    return (int)(now_s() - t0 + 0.5);
}
