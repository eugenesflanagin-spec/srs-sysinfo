/* tests/cpu_smu_unit.c - cpu_smu.c, the CPU's SMU read only (SRS 3.2, design section 13), against the made-up ryzen_smu
 * driver of tests/fake_sysfs.c (preloaded): the message ID table, the argument and answer, the core layout, a good read,
 * a status error, an echo, an impossible value, two passes that disagree (retry, then "could not be read reliably" with
 * the other SMU program named), a family not verified / unknown (no command sent at all), no driver, the test-mode guard,
 * the answer's JSON both ways and every sentence the window shows.
 *
 *   LD_PRELOAD=dist/test/fake-sysfs.so dist/test/cpu-smu-unit      (make test-cycler runs it so)
 *
 * SAFETY: every tree is a scratch folder (mkdtemp); SRS_TESTING=1; the shim refuses (and logs BLOCKED) any open of the
 * real /sys/kernel/ryzen_smu_drv, and this test fails when the log has a BLOCKED line. No load, no real SMU.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "cpu_topo.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

static char base[128], root[200], logf_[256], offroot[200];
static int blocked;

/* the shim acts on FAKE_SYSFS_ROOT only: off while this test writes its own made-up files, on (= root) otherwise */
static void shim(int on) { setenv("FAKE_SYSFS_ROOT", on ? root : offroot, 1); }

static void mkp(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mkp(const char *fmt, ...)   /* mkdir -p under root */
{
    char p[600], *s;
    size_t l = (size_t)snprintf(p, sizeof p, "%s", root);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p + l, sizeof p - l, fmt, ap);
    va_end(ap);
    for (s = p + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
    mkdir(p, 0755);
}

static void putb(const void *b, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void putb(const void *b, size_t n, const char *fmt, ...)
{
    char p[600];
    size_t l = (size_t)snprintf(p, sizeof p, "%s", root);
    va_list ap;
    FILE *f;
    va_start(ap, fmt);
    vsnprintf(p + l, sizeof p - l, fmt, ap);
    va_end(ap);
    shim(0);
    if ((f = fopen(p, "wb"))) { fwrite(b, 1, n, f); fclose(f); }
    shim(1);
}
#define PUTS(text, ...) putb(text, strlen(text), __VA_ARGS__)

/* a made-up machine: ncore cores (CPUs i and i + ncore), L3 id l3[i]; the driver with codename cn (NULL = no driver) */
static int offline[64];   /* machine(): CPUs to mark offline (online = 0) */
static void machine(const char *name, int ncore, const int *l3, const int *core_id, const char *cn)
{
    int i, t;
    char v[32];
    snprintf(root, sizeof root, "%s/%s", base, name);
    mkdir(root, 0755);
    shim(1);
    for (i = 0; i < ncore; i++)
        for (t = 0; t < 2; t++) {
            int cpu = i + t * ncore;
            mkp("/sys/devices/system/cpu/cpu%d/topology", cpu);
            mkp("/sys/devices/system/cpu/cpu%d/cache/index3", cpu);
            snprintf(v, sizeof v, "%d\n", core_id ? core_id[i] : i);
            PUTS(v, "/sys/devices/system/cpu/cpu%d/topology/core_id", cpu);
            PUTS("0\n", "/sys/devices/system/cpu/cpu%d/topology/physical_package_id", cpu);
            PUTS("0\n", "/sys/devices/system/cpu/cpu%d/topology/die_id", cpu);
            snprintf(v, sizeof v, "%d\n", l3 ? l3[i] : 0);
            PUTS(v, "/sys/devices/system/cpu/cpu%d/cache/index3/id", cpu);
            if (cpu < 64 && offline[cpu]) PUTS("0\n", "/sys/devices/system/cpu/cpu%d/online", cpu);
        }
    if (cn) {
        static const unsigned char z[24];
        mkp("/sys/kernel/ryzen_smu_drv");
        PUTS(cn, "/sys/kernel/ryzen_smu_drv/codename");
        putb(z, 24, "/sys/kernel/ryzen_smu_drv/smu_args");
        putb(z, 4, "/sys/kernel/ryzen_smu_drv/rsmu_cmd");
    }
    mkp("/proc");
}

static void fake_co(const char *text) { PUTS(text, "/sys/kernel/ryzen_smu_drv/fake_co"); }

static char *slurp(const char *p)
{
    FILE *f = fopen(p, "r");
    char *b;
    size_t n;
    if (!f) return calloc(1, 1);
    b = calloc(1, 1 << 20);
    n = fread(b, 1, (1 << 20) - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}
static int count(const char *hay, const char *needle)
{
    int n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle))) { n++; p += strlen(needle); }
    return n;
}
static void log_reset(void)
{
    char *l = slurp(logf_);
    FILE *f;
    if (strstr(l, "BLOCKED")) blocked = 1;   /* checked at the end */
    free(l);
    if ((f = fopen(logf_, "w"))) fclose(f);
}
static int cmds_logged(void) { char *l = slurp(logf_); int n = count(l, "rsmu_cmd\t"); free(l); return n; }

static void t_table(void)
{
    const cs_family *f = cs_family_of(20);
    int co = 99;
    printf("== the message table, the argument, the answer\n");
    CHECK(f && f->msg == 0xD5 && f->arg == CS_ARG_CCD_CORE && f->verified && !strcmp(f->name, "Raphael"), "Raphael (20): RSMU 0xD5, core mask, verified");
    CHECK(cs_family_of(23) && cs_family_of(23)->msg == 0xD5 && !cs_family_of(23)->verified, "Granite Ridge (23): 0xD5, not verified");
    CHECK(cs_family_of(12) && cs_family_of(12)->msg == 0x7C && !cs_family_of(12)->verified, "Vermeer (12): 0x7C, not verified");
    CHECK(cs_family_of(14) && cs_family_of(14)->msg == 0xC3 && cs_family_of(14)->arg == CS_ARG_INDEX && !cs_family_of(14)->verified, "Cezanne (14): 0xC3, core number, not verified");
    CHECK(cs_family_of(21) && cs_family_of(21)->msg == 0xE1 && !cs_family_of(21)->verified && cs_family_of(24) && cs_family_of(24)->msg == 0xE1,
          "Phoenix (21) / Hawk Point (24): 0xE1, not verified");
    CHECK(!cs_family_of(4) && !cs_family_of(22) && !cs_family_of(0) && !cs_family_of(99), "Matisse, Strix Point, unknown: no CO read known");
    CHECK(cs_codename_name(20) && !strcmp(cs_codename_name(20), "Raphael") && !cs_codename_name(0) && !cs_codename_name(99), "codename names");
    CHECK(cs_core_arg(f, 0, 0, 0) == 0 && cs_core_arg(f, 0, 1, 1) == 0x00100000u && cs_core_arg(f, 0, 7, 7) == 0x00700000u &&
          cs_core_arg(f, 1, 3, 11) == 0x10300000u, "core mask: (ccd << 28) | (core << 20)");
    CHECK(cs_core_arg(cs_family_of(21), 0, 5, 5) == 5, "APU argument: the core's number");
    CHECK(!cs_decode(0xFFFFFFE7u, &co) && co == -25, "0xFFFFFFE7 -> -25 (sign-extended, as the real SMU answers: 7800X3D, 2026-12-05)");
    CHECK(!cs_decode(0xFFFFFFF6u, &co) && co == -10, "0xFFFFFFF6 -> -10 (the second real value: 7800X3D after the BIOS was set to -10, 2026-12-05)");
    CHECK(cs_decode(0x0000FFF6u, &co), "0x0000FFF6 -> rejected (zero-extended, like an echo)");
    CHECK(cs_decode(0x0000FFE7u, &co), "0x0000FFE7 -> rejected (the upper half is not the sign extension of bit 15)");
    CHECK(cs_decode(0xABCD0003u, &co), "0xABCD0003 -> rejected (upper half 0xABCD)");
    CHECK(!cs_decode(0x00000005u, &co) && co == 5, "0x00000005 -> +5");
    CHECK(!cs_decode(0x00000000u, &co) && co == 0, "0x00000000 -> 0 (also core 0's echo: told apart by the other cores, not here)");
    CHECK(!cs_decode(0xFFFFFFCEu, &co) && co == -50 && !cs_decode(0x32u, &co) && co == 50, "-50 and +50 are believed");
    CHECK(cs_decode(0xFFFFFFCDu, &co) && cs_decode(0x1234u, &co) && cs_decode(0x00100000u, &co), "-51, 0x1234 and an echoed mask 0x00100000 are not");
    CHECK(cs_sign_extended(0xFFFF8000u) && cs_sign_extended(0x00007FFFu) && !cs_sign_extended(0x00008000u) && !cs_sign_extended(0xFFFF7FFFu),
          "cs_sign_extended: 0xFFFF8000 and 0x00007FFF yes, 0x00008000 and 0xFFFF7FFF no");
}

static void t_layout(void)
{
    ct_core c[4];
    int ccd[4], cin[4], i;
    printf("== the core layout (CCD by L3 cache)\n");
    memset(c, 0, sizeof c);
    for (i = 0; i < 4; i++) { c[i].index = i; c[i].core_id = i; c[i].l3 = 0; }
    CHECK(cs_layout(c, 4, ccd, cin) == 1 && ccd[3] == 0 && cin[3] == 3, "one L3, core ids 0..3: the tested layout");
    c[2].l3 = c[3].l3 = 8;
    c[2].core_id = 8; c[3].core_id = 9;
    CHECK(cs_layout(c, 4, ccd, cin) == 0 && ccd[2] == 1 && cin[2] == 0 && cin[3] == 1, "two L3 (core ids 8, 9): CCD 1, positions 0 and 1 (core_id % 8), not verified");
    for (i = 0; i < 4; i++) { c[i].l3 = 0; c[i].core_id = i; }
    c[3].core_id = 5;
    CHECK(cs_layout(c, 4, ccd, cin) == 0 && cin[3] == 5, "a gap in core ids (core 3 is core_id 5): position 5 from its core_id, not its place in the list; not verified");
    c[3].core_id = 1;
    CHECK(cs_layout(c, 4, ccd, cin) == -1, "two cores of one CCD on one position: -1 (cannot be read)");
    c[3].core_id = 3;
    c[1].l3 = -1;
    CHECK(cs_layout(c, 4, ccd, cin) == 0, "an L3 not known: not verified");
}

static const char *const CO8 = "0x00000000 -25\n0x00100000 -25\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n"
                               "0x00600000 -25\n0x00700000 -25\n";

static void t_good(void)
{
    cs_read r;
    char line[300], *l;
    int co = 0;
    printf("== a good read (Raphael, one CCD, 8 cores)\n");
    machine("good", 8, NULL, NULL, "20\n");
    fake_co(CO8);
    log_reset();
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK && r.n == 8 && r.tries == 1 && r.layout_ok, "read on the first try, layout verified");
    CHECK(r.co[0] == -25 && r.co[2] == -20 && r.co[7] == -25 && r.core[7] == 7, "each core's value");
    CHECK(cs_co_of(&r, 2, &co) && co == -20 && !cs_co_of(&r, 9, &co), "cs_co_of");
    CHECK(cmds_logged() == 16, "16 commands: every core twice");
    {
        char rt[600];
        cs_raw_text(&r, rt, sizeof rt);
        CHECK(r.nraw == 8 && r.raw[1] == 0xFFFFFFE7u && r.raw_core[7] == 7 && strstr(rt, "core 1 0xFFFFFFE7, core 2 0xFFFFFFEC"),
              "the raw answer words of the last pass are kept (core 1 0xFFFFFFE7, core 2 0xFFFFFFEC)");
    }
    l = slurp(logf_);
    CHECK(strstr(l, "0xD5 arg 0x00100000\tstatus 0x01 result 0xFFFFFFE7") != NULL, "core 1: message 0xD5, its mask, -25 back (0xFFFFFFE7)");
    CHECK(!strstr(l, "BLOCKED") && !strstr(l, "mp1_smu_cmd"), "nothing real opened, no MP1 command");
    free(l);
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO (read from the CPU): per core, -25 to -20"), "line: per core, -25 to -20");
    fake_co("0x00000000 -25\n0x00100000 -25\n0x00200000 -25\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK, "all -25 read");
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO (read from the CPU): all-core -25"), "line: all-core -25");
    {
        char *j = cs_json(&r);
        cs_read b;
        CHECK(j && strstr(j, "\"state\":\"ok\"") && strstr(j, "\"codename\":20") && strstr(j, "{\"core\":7,\"co\":-25}"), "JSON answer");
        CHECK(j && !cs_from_json(j, &b) && b.state == COS_OK && b.n == 8 && b.co[7] == -25 && b.codename == 20 && b.layout_ok &&
              !strcmp(b.family, "Raphael"), "JSON back to the same reading");
        CHECK(j && strstr(j, "\"raw\":[{\"core\":0,\"word\":\"0xFFFFFFE7\"}") && b.nraw == 8 && b.raw[7] == 0xFFFFFFE7u, "JSON: the raw words both ways");
        free(j);
        r.raw[0] = 0xABCD0003u;   /* a word SRS does not believe is still shown as it came */
        j = cs_json(&r);
        CHECK(j && !cs_from_json(j, &b) && b.raw[0] == 0xABCD0003u, "JSON: a raw word that is not believed (0xABCD0003) is still carried for the details line");
        free(j);
        CHECK(cs_from_json("{\"state\":\"ok\",\"cores\":[{\"core\":0,\"co\":-77}]}", &b) && b.state == COS_FAILED, "JSON: an impossible value is refused");
        CHECK(cs_from_json("{\"state\":\"ok\",\"cores\":[]}", &b) && b.state == COS_FAILED, "JSON: ok without cores is refused");
        CHECK(cs_from_json("{\"state\":\"maybe\"}", &b) && b.state == COS_FAILED, "JSON: an unknown state is refused");
        CHECK(!cs_from_json("{\"state\":\"no-driver\",\"codename\":null,\"cores\":[]}", &b) && b.state == COS_NO_DRIVER, "JSON: no-driver");
    }
}

static void t_two_ccd(void)
{
    static const int l3[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8 };
    cs_read r;
    char line[300], *l;
    printf("== two CCDs (read, numbering not verified)\n");
    machine("twoccd", 16, l3, NULL, "20\n");
    fake_co("0x00000000 -10\n0x00100000 -10\n0x00200000 -10\n0x00300000 -10\n0x00400000 -10\n0x00500000 -10\n0x00600000 -10\n0x00700000 -10\n"
            "0x10000000 -15\n0x10100000 -15\n0x10200000 -15\n0x10300000 -15\n0x10400000 -15\n0x10500000 -15\n0x10600000 -15\n0x10700000 -15\n");
    log_reset();
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK && r.n == 16 && !r.layout_ok && r.co[8] == -15 && r.co[7] == -10,
          "16 cores read, core 8 = CCD 1 core 0 (mask 0x10000000)");
    l = slurp(logf_);
    CHECK(strstr(l, "0xD5 arg 0x10000000") != NULL, "CCD 1's mask sent");
    free(l);
    cs_line(&r, line, sizeof line);
    CHECK(strstr(line, "per core, -15 to -10") && strstr(line, "core numbering not verified"), "line says the numbering is not verified");
}

static void t_faults(void)
{
    cs_read r;
    char line[300];
    printf("== status error, echo, impossible value, passes that disagree\n");
    machine("faults", 8, NULL, NULL, "20\n");
    fake_co(CO8);
    setenv("FAKE_SYSFS_FAULT", "smu-busy", 1);
    log_reset();
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE && r.tries == 3 && strstr(r.why, "0xFC"), "busy every time: 3 tries, not reliable");
    CHECK(cmds_logged() == 3, "one command per try (it stops at the first bad status)");
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO: could not be read reliably (another SMU program may be busy)"), "line, no program seen");
    mkp("/proc/4242");
    putb("python3\0/opt/zentune/src/Assets/daemon/daemon.py", 48, "/proc/4242/cmdline");
    mkp("/proc/4243");
    putb("ryzen_monitor", 14, "/proc/4243/cmdline");
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE, "busy again");
    cs_line(&r, line, sizeof line);
    CHECK(strstr(line, "CO: could not be read reliably (another SMU program is busy: ") && strstr(line, "ZenTune") && strstr(line, "ryzen_monitor"),
          "line names ZenTune and ryzen_monitor");
    setenv("FAKE_SYSFS_FAULT", "smu-busy-once", 1);
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK && r.tries == 2, "busy once: read on the second try");
    setenv("FAKE_SYSFS_FAULT", "smu-unstable", 1);
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE && r.tries == 3 && strstr(r.why, "different values"), "passes never agree: not reliable");
    setenv("FAKE_SYSFS_FAULT", "smu-unstable-once", 1);
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK && r.tries == 2 && r.co[1] == -25, "passes disagree once: read on the second try");
    setenv("FAKE_SYSFS_FAULT", "smu-echo", 1);
    CHECK(cs_smu_read(root, &r) && r.state == COS_FAILED && !strcmp(r.why, "the SMU did not answer this read message (0xD5)") && !r.busy[0],
          "every try refused with an echo by every core: failed, \"the SMU did not answer this read message (0xD5)\" (not \"another program is busy\")");
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO: not read - the SMU did not answer this read message (0xD5)"), "  ... its line");
    setenv("FAKE_SYSFS_FAULT", "smu-zero-extend", 1);   /* 0x0000FFE7: not sign-extended - treated like an echo */
    CHECK(cs_smu_read(root, &r) && r.state == COS_FAILED && !strcmp(r.why, "the SMU did not answer this read message (0xD5)") && r.raw[1] == 0x0000FFE7u,
          "every answer zero-extended (0x0000FFE7): not believed, like an echo from every core -> \"did not answer this read message\"");
    setenv("FAKE_SYSFS_FAULT", "smu-echo-after-8", 1);   /* try 1: pass A answers, pass B is refused; tries 2, 3 refused */
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE && r.tries == 3,
          "pass A fully answered, then every later command refused: could not be read reliably (a fully answered pass A clears \"all refused\")");
    setenv("FAKE_SYSFS_FAULT", "smu-erofs", 1);   /* the unit's read-only /sys: the driver was loaded after the service started */
    CHECK(cs_smu_read(root, &r) && r.state == COS_FAILED &&
          strstr(r.why, "smu_args could not be written: read-only here: the ryzen_smu driver was loaded after SRS's GPU service started - "
                        "restart it once (sudo systemctl restart srs-burnerd.service)"),
          "smu_args read-only (EROFS): failed, the message names the cure (restart srs-burnerd.service once)");
    setenv("FAKE_SYSFS_FAULT", "smu-out-of-range", 1);
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE && strstr(r.why, "impossible value"), "an impossible value is caught");
    unsetenv("FAKE_SYSFS_FAULT");
    fake_co("0x00000000 -25\n0x00100000 -25\n");   /* cores 2..7 not answered: the false OK */
    CHECK(cs_smu_read(root, &r) && r.state == COS_UNRELIABLE && strstr(r.why, "came back unchanged"), "some cores echo, others answer (mixed): could not be read reliably");
    {   /* the driver takes exactly 24 / 4 bytes, else 0 */
        char p[600];
        int fd;
        ssize_t w;
        snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/smu_args", root);
        fd = open(p, O_WRONLY | O_CLOEXEC);
        w = fd >= 0 ? write(fd, "12345678901234567890123", 23) : -2;
        if (fd >= 0) close(fd);
        CHECK(w == 0, "made-up driver: 23 bytes to smu_args -> 0 (nothing kept)");
    }
}

static void t_offline(void)
{
    cs_read r;
    char line[300], *l;
    printf("== a core offline: positions from core_id, not from the list\n");
    memset(offline, 0, sizeof offline);
    offline[3] = offline[11] = 1;   /* core 3: both its CPUs offline */
    machine("offline", 8, NULL, NULL, "20\n");
    memset(offline, 0, sizeof offline);
    fake_co("0x00000000 -20\n0x00100000 -21\n0x00200000 -22\n0x00300000 -23\n0x00400000 -24\n0x00500000 -25\n0x00600000 -26\n0x00700000 -27\n");
    log_reset();
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK && r.n == 7 && !r.layout_ok, "7 cores read, numbering not verified");
    CHECK(r.core[3] == 3 && r.co[3] == -24 && r.co[6] == -27, "Core 3 of the list is core_id 4: mask 0x00400000 (-24), not 0x00300000 (-23)");
    l = slurp(logf_);
    CHECK(!strstr(l, "arg 0x00300000") && strstr(l, "arg 0x00700000"), "the offline core's mask is never sent");
    free(l);
    cs_line(&r, line, sizeof line);
    CHECK(strstr(line, "core numbering not verified") != NULL, "  ... the line says so");
    offline[11] = 1;   /* only the second thread of core 3 offline: every core still there */
    machine("onethread", 8, NULL, NULL, "20\n");
    memset(offline, 0, sizeof offline);
    fake_co("0x00000000 -20\n0x00100000 -21\n0x00200000 -22\n0x00300000 -23\n0x00400000 -24\n0x00500000 -25\n0x00600000 -26\n0x00700000 -27\n");
    CHECK(cs_smu_read(root, &r) == 0 && r.n == 8 && r.layout_ok && r.co[3] == -23, "one thread offline: 8 cores, the tested layout, core 3 = -23");
}

static void t_not_read(void)
{
    cs_read r;
    char line[300], z[1] = "";
    printf("== families not read, no driver, test-mode guard\n");
    machine("granite", 8, NULL, NULL, "23\n");
    fake_co(CO8);
    log_reset();
    CHECK(cs_smu_read(root, &r) && r.state == COS_NOT_YET && !strcmp(r.family, "Granite Ridge") && strstr(r.why, "0xD5"), "Granite Ridge: not read yet");
    CHECK(cmds_logged() == 0, "  ... and no command sent");
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO: not read on this CPU yet"), "line: not read on this CPU yet");
    machine("vermeer", 8, NULL, NULL, "12\n");
    CHECK(cs_precheck(root, &r) == 0 && r.state == COS_NOT_YET && cs_smu_read(root, &r) && r.state == COS_NOT_YET && cmds_logged() == 0,
          "Vermeer: not read yet, nothing sent");
    machine("matisse", 8, NULL, NULL, "4\n");
    CHECK(cs_smu_read(root, &r) && r.state == COS_NOT_YET && strstr(r.why, "Matisse") && cmds_logged() == 0, "Matisse (no CO read known): not read yet");
    machine("unknown", 8, NULL, NULL, "99\n");
    CHECK(cs_smu_read(root, &r) && r.state == COS_NOT_YET && strstr(r.why, "codename 99") && cmds_logged() == 0, "an unknown codename: not read yet");
    machine("nodriver", 8, NULL, NULL, NULL);
    CHECK(cs_smu_read(root, &r) && r.state == COS_NO_DRIVER && cmds_logged() == 0, "no driver folder");
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO: needs the ryzen_smu driver"), "line: needs the ryzen_smu driver");
    machine("raphael", 8, NULL, NULL, "20\n");
    CHECK(cs_precheck(root, &r) == 1, "precheck: Raphael is worth asking");
    CHECK(cs_precheck(z, &r) == 0 && r.state == COS_NOT_ASKED, "SRS_TESTING=1 with no made-up root: not asked (the real driver is never read)");
    CHECK(cs_smu_read("/", &r) && r.state == COS_NOT_ASKED, "  ... nor with \"/\"");
    CHECK(cs_smu_read("//", &r) && r.state == COS_NOT_ASKED && cs_smu_read("/tmp/..", &r) && r.state == COS_NOT_ASKED &&
          cs_smu_read("/./", &r) && r.state == COS_NOT_ASKED, "  ... nor with \"//\", \"/tmp/..\" or \"/./\" (they resolve to /)");
    cs_line(&r, line, sizeof line);
    CHECK(!strncmp(line, "CO: not read - test mode", 24), "line: not read - test mode");
    r.state = COS_NO_SERVICE;
    cs_line(&r, line, sizeof line);
    CHECK(!strcmp(line, "CO: needs the SRS GPU service (Setup on the SRS Burner page)"), "line: needs the SRS GPU service");
    CHECK(!strcmp(cs_short(COS_NO_DRIVER), "needs the ryzen_smu driver") && !strcmp(cs_short(COS_NO_SERVICE), "needs the SRS GPU service") &&
          !strcmp(cs_short(COS_NOT_YET), "not read on this CPU yet") && !strcmp(cs_short(COS_UNRELIABLE), "could not be read reliably"),
          "the column's short texts");
}

/* 4.0 (Task 3a): smu_mu is exported as cs_smu_lock / cs_smu_unlock, and cs_smu_read takes the same lock. Thread A (this
   one) holds it; thread B says it started, A then holds on 0.4 s more; B's cs_smu_read ends only after A lets go */
static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
typedef struct { cs_read r; int rc, started; double start, end; } lock_read_t;
static void *read_in_b(void *p)
{
    lock_read_t *x = p;
    x->start = mono_s();
    __atomic_store_n(&x->started, 1, __ATOMIC_RELEASE);   /* A starts its hold only once B is about to read */
    x->rc = cs_smu_read(root, &x->r);
    x->end = mono_s();
    return NULL;
}
static void t_smu_lock_export(void)
{
    static lock_read_t x;
    pthread_t th;
    double t_unlock, t0;
    struct timespec hold = { 0, 400 * 1000000L };
    printf("== the shared SMU lock (cs_smu_lock / cs_smu_unlock)\n");
    machine("lock", 8, NULL, NULL, "20\n");
    fake_co(CO8);
    log_reset();
    t0 = mono_s();
    x.rc = 0;
    CHECK(cs_smu_read(root, &x.r) == 0 && mono_s() - t0 < 5.0, "a read with nobody holding the lock ends (well under 5 s)");
    memset(&x, 0, sizeof x);
    cs_smu_lock();
    if (pthread_create(&th, NULL, read_in_b, &x)) { cs_smu_unlock(); CHECK(0, "thread B"); return; }
    while (!__atomic_load_n(&x.started, __ATOMIC_ACQUIRE)) { struct timespec w = { 0, 1000000L }; nanosleep(&w, NULL); }
    nanosleep(&hold, NULL);   /* B's read is waiting on the lock now (or about to): it cannot end before A lets go */
    t_unlock = mono_s();
    cs_smu_unlock();
    pthread_join(th, NULL);
    CHECK(x.rc == 0 && x.r.state == COS_OK && x.r.n == 8, "thread B's read is good");
    CHECK(x.start < t_unlock && x.end >= t_unlock, "thread B's read started while A held the lock and ended only after A let go");
    cs_smu_lock();   /* let go again: the lock is usable after a read */
    cs_smu_unlock();
    CHECK(cs_smu_read(root, &x.r) == 0, "a read after that still works (cs_smu_read let go of the lock)");
}

int main(void)
{
    const char *pre = getenv("LD_PRELOAD");
    if (!pre || !strstr(pre, "fake-sysfs.so")) { printf("usage: LD_PRELOAD=dist/test/fake-sysfs.so %s\n", "cpu-smu-unit"); return 2; }
    snprintf(base, sizeof base, "%s/srs-cs.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    snprintf(logf_, sizeof logf_, "%s/writes.log", base);
    snprintf(offroot, sizeof offroot, "%s/shim-off", base);
    snprintf(root, sizeof root, "%s", offroot);
    setenv("SRS_TESTING", "1", 1);
    shim(1);
    setenv("FAKE_SYSFS_LOG", logf_, 1);
    unsetenv("FAKE_SYSFS_FAULT");
    t_table();
    t_layout();
    t_good();
    t_two_ccd();
    t_offline();
    t_faults();
    t_not_read();
    t_smu_lock_export();
    log_reset();
    CHECK(!blocked, "the shim never saw an open of the real driver");
    {   /* the shim's guard folds the path first: a guarded real path spelled with extra slashes, "." and ".." is still refused
           (tried on /proc/sys with a name that does not exist: harmless even if the guard failed) */
        int fd = open("///proc//./sys/../sys/srs-test-no-such-file", O_WRONLY | O_CREAT | O_CLOEXEC, 0600), e = errno;
        char *l = slurp(logf_);
        if (fd >= 0) close(fd);
        CHECK(fd < 0 && e == EACCES && strstr(l, "/proc/sys/srs-test-no-such-file\t(open for writing)\tBLOCKED"),
              "the shim refuses \"///proc//./sys/../sys/...\" as /proc/sys (the path folded), BLOCKED in its log");
        free(l);
    }
    {
        char cmd[300];
        snprintf(cmd, sizeof cmd, "rm -rf -- '%s'", base);
        if (system(cmd)) { /* best effort */ }
    }
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
