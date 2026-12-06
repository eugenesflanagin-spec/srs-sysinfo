/* tests/cpu_smu_unit.c - cpu_smu.c, the CPU's SMU (SRS 3.2 read, design section 13; 4.0 Task 5: the one per-core CO set),
 * against the made-up ryzen_smu driver of tests/fake_sysfs.c (preloaded): the message ID table, the argument and answer,
 * the core layout, a good read, a status error, an echo, an impossible value, two passes that disagree (retry, then "could
 * not be read reliably" with the other SMU program named), a family not verified / unknown (no command sent at all), no
 * driver, the test-mode guard, the answer's JSON both ways and every sentence the window shows.
 * 4.0 (Task 5): the set message's argument (cs_set_arg), the message tables and the never-list (cpu_smu_msgs.c) and the
 * one send function (cs_smu_send: never-list first, then the table, the row's argument check, the byte counts), the
 * write gate (one CCD with all 8 cores, desktop Raphael only), a set and its read-back (the status is never proof),
 * the made-up SMU's set faults, FORBIDDEN for anything else written to it, the core 0 echo (V3), the ZenSMU lock file and
 * the one SMU lock for reads and sets (two threads, the order of every command checked by the made-up driver).
 *
 *   LD_PRELOAD=dist/test/fake-sysfs.so dist/test/cpu-smu-unit      (make test-cycler runs it so)
 *
 * SAFETY: every tree is a scratch folder (mkdtemp); SRS_TESTING=1; the shim refuses (and logs BLOCKED) any open of the
 * real /sys/kernel/ryzen_smu_drv, and this test fails when the log has a BLOCKED line. No load, no real SMU.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "cpu_smu_msgs.h"
#include "cpu_topo.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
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
    b = calloc(1, 8 << 20);   /* the two-thread lock test logs a few thousand lines */
    n = fread(b, 1, (8 << 20) - 1, f);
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
    /* 4.0 Task 5: the set message is on the Raphael row only */
    CHECK(f && f->set_msg == CS_MSG_SET_CO && CS_MSG_SET_CO == 0x06u && f->write_ok == 1, "Raphael: set message RSMU 0x06, writes allowed");
    CHECK(CS_MSG_GET_CO == 0xD5u && f && f->msg == CS_MSG_GET_CO, "the read message is CS_MSG_GET_CO (0xD5)");
    {
        static const int others[] = { 12, 14, 21, 23, 24 };
        int ok = 1;
        size_t k;
        for (k = 0; k < sizeof others / sizeof others[0]; k++)
            if (!cs_family_of(others[k]) || cs_family_of(others[k])->set_msg || cs_family_of(others[k])->write_ok) ok = 0;
        CHECK(ok, "every other family: no set message, no writes (Vermeer, Cezanne, Phoenix, Granite Ridge, Hawk Point)");
    }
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
    {   /* 4.0: the read through cs_smu_send logs exactly what 3.2 did (burnerd-co-test.sh and the Core Cycler suites grep it):
           32 lines, each an smu_args "arg0" line or an rsmu_cmd 0xD5 line, nothing else */
        char *lg = slurp(logf_), *ln, *sv = NULL;
        int lines = 0, other = 0;
        for (ln = strtok_r(lg, "\n", &sv); ln; ln = strtok_r(NULL, "\n", &sv)) {
            lines++;
            if (!strstr(ln, "smu_args\targ0 0x") && !strstr(ln, "rsmu_cmd\t0xD5 arg 0x")) other++;
        }
        free(lg);
        CHECK(lines == 32 && !other, "the read's log is unchanged from 3.2: 32 lines, only smu_args arg0 and rsmu_cmd 0xD5 lines");
    }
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

/* ================================================================== 4.0 Task 5: the one per-core CO set */
static const char *const R7800 = "AMD Ryzen 7 7800X3D 8-Core Processor";

static void cpuinfo(const char *model)   /* ROOT/proc/cpuinfo with one processor block */
{
    char t[400];
    mkp("/proc");
    snprintf(t, sizeof t, "processor\t: 0\nvendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: %s\nstepping\t: 2\n\n", model);
    PUTS(t, "/proc/cpuinfo");
}
static int log_count(const char *needle) { char *l = slurp(logf_); int n = count(l, needle); free(l); return n; }
static int log_lines(void) { return log_count("\n"); }
static void le32w(unsigned char *b, unsigned v) { b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24); }

/* a write to the made-up driver's FILE straight from the test (bypassing SRS): what write() returned, -2 = not opened */
static ssize_t drv_write(const char *file, const void *b, size_t n)
{
    char p[600];
    int fd;
    ssize_t w;
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/%s", root, file);
    if ((fd = open(p, O_WRONLY | O_CLOEXEC)) < 0) return -2;
    w = write(fd, b, n);
    close(fd);
    return w;
}
static ssize_t drv_args(unsigned a0) { unsigned char a[24]; memset(a, 0, sizeof a); le32w(a, a0); return drv_write("smu_args", a, 24); }
static ssize_t drv_cmd(const char *file, unsigned op) { unsigned char m[4]; le32w(m, op); return drv_write(file, m, 4); }

/* an 8-core Raphael desktop (one CCD), fake_co = CO8 */
static void raphael8(const char *name)
{
    machine(name, 8, NULL, NULL, "20\n");
    cpuinfo(R7800);
    fake_co(CO8);
    unsetenv("FAKE_SYSFS_FAULT");
    log_reset();
}

static void t_set_arg_raphael(void)
{
    const cs_family *f = cs_family_of(20);
    unsigned a = 0;
    printf("== the set message's argument (cs_set_arg)\n");
    CHECK(!cs_set_arg(f, 0, 3, -28, &a) && a == ((3u << 20) | 0xFFE4u), "core 3 at -28: (3 << 20) | 0xFFE4 = 0x0030FFE4");
    CHECK(!cs_set_arg(f, 0, 0, -1, &a) && a == 0x0000FFFFu, "core 0 at -1: 0x0000FFFF");
    CHECK(!cs_set_arg(f, 0, 3, -25, &a) && a == 0x0030FFE7u, "core 3 at -25: 0x0030FFE7 (as ZenSMU's log on a Ryzen 7 7800X3D, 12-04/05)");
    CHECK(!cs_set_arg(f, 0, 7, -9, &a) && a == 0x0070FFF7u, "core 7 at -9: 0x0070FFF7");
    CHECK(!cs_set_arg(f, 0, 0, 5, &a) && a == 0x00000005u, "core 0 at +5: 0x00000005 (a positive value: its low 16 bits)");
    CHECK(!cs_set_arg(f, 1, 2, -10, &a) && a == 0x1020FFF6u, "CCD 1 core 2 at -10: 0x1020FFF6");
    CHECK(!cs_set_arg(f, 0, 1, CS_CO_MIN, &a) && a == 0x0010FFCEu && !cs_set_arg(f, 0, 1, CS_CO_MAX, &a) && a == 0x00100032u, "-50 and +50 are encoded");
    a = 0x12345678u;
    CHECK(cs_set_arg(f, 0, 3, -51, &a) == -1 && cs_set_arg(f, 0, 3, 51, &a) == -1, "co -51 and +51: -1 (outside CS_CO_MIN..CS_CO_MAX)");
    CHECK(cs_set_arg(cs_family_of(12), 0, 3, -10, &a) == -1, "Zen 3 Vermeer (set_msg 0): -1");
    CHECK(cs_set_arg(cs_family_of(23), 0, 3, -10, &a) == -1 && cs_set_arg(NULL, 0, 3, -10, &a) == -1, "Granite Ridge (set_msg 0) and no family: -1");
    CHECK(cs_set_arg(f, 16, 0, -10, &a) == -1 && cs_set_arg(f, -1, 0, -10, &a) == -1 && cs_set_arg(f, 0, -1, -10, &a) == -1,
          "a CCD outside 0..15 or a negative slot: -1 (it would not fit the mask)");
}

static void t_msg_tables(void)
{
    size_t k;
    int ok = 1;
    printf("== the message tables and the never-list (cpu_smu_msgs.c, IR-1)\n");
    CHECK(cs_co_nmsgs == 2, "A's table has two rows");
    CHECK(cs_msg_find(cs_co_msgs, cs_co_nmsgs, 0xD5u) && cs_msg_find(cs_co_msgs, cs_co_nmsgs, 0xD5u)->which == CS_W_GET_CO &&
          cs_msg_find(cs_co_msgs, cs_co_nmsgs, 0x06u) && cs_msg_find(cs_co_msgs, cs_co_nmsgs, 0x06u)->which == CS_W_SET_CO,
          "  ... 0xD5 = read the CO, 0x06 = set the CO");
    for (k = 0; k < cs_co_nmsgs; k++) if (cs_never_hit(CS_MB_RSMU, cs_co_msgs[k].opcode) || cs_co_msgs[k].codename != 20) ok = 0;
    CHECK(ok, "t_never_vs_tables: no row of cs_co_msgs is on the never-list (and both rows are Raphael's)");
    CHECK(cs_never_hit(CS_MB_RSMU, 0x07) && cs_never_hit(CS_MB_RSMU, 0x5B) && cs_never_hit(CS_MB_RSMU, 0x5D) && cs_never_hit(CS_MB_RSMU, 0x5E) &&
          cs_never_hit(CS_MB_RSMU, 0x5F) && cs_never_hit(CS_MB_RSMU, 0x60) && cs_never_hit(CS_MB_RSMU, 0x61) && cs_never_hit(CS_MB_RSMU, 0xA6) &&
          cs_never_hit(CS_MB_RSMU, 0xA7), "never-list: RSMU 0x07, 0x5B, 0x5D-0x61, 0xA6, 0xA7");
    CHECK(cs_never_hit(CS_MB_MP1, 0x36) && cs_never_hit(CS_MB_MP1, 0x35) && cs_never_hit(CS_MB_MP1, 0x06) && cs_never_hit(CS_MB_HSMP, 0x01) &&
          cs_never_hit(CS_MB_HSMP, 0xD5), "never-list: every MP1 and HSMP opcode");
    CHECK(!cs_never_hit(CS_MB_RSMU, 0x06) && !cs_never_hit(CS_MB_RSMU, 0xD5) && !cs_never_hit(CS_MB_RSMU, 0x56), "not on it: RSMU 0x06, 0xD5 (0x56 is refused by the table instead)");
}

static void t_opcode_whitelist(void)
{
    unsigned out = 0, st = 0;
    char why[300] = "";
    static const cs_msg_row bad_tab[] = { { 20, CS_W_SET_CO, 0x07u, "CO", CS_CO_MIN, CS_CO_MAX, "test only: an all-core row", NULL } };
    printf("== only 0xD5 / 0x06 are sent, and nothing on the never-list (V2, IR-1)\n");
    raphael8("whitelist");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x07u, 0x0000FFE7u, &out, &st, why, sizeof why) == -1 && strstr(why, "never-list") &&
          log_lines() == 0, "RSMU 0x07 (all-core CO): refused as on the never-list, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x36u, 0x0000FFE7u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0x36 (MP1's all-core number) on rsmu_cmd: refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x60u, 0x00300000u, &out, &st, why, sizeof why) == -1 && strstr(why, "never-list") &&
          log_lines() == 0, "0x60 (per-core OC frequency): refused, nothing written");
    CHECK(cs_smu_send(root, bad_tab, 1, 0x07u, 0x0000FFE7u, &out, &st, why, sizeof why) == -1 && strstr(why, "on the never-list") && log_lines() == 0,
          "t_never_first: a table that lists 0x07 is still refused (\"on the never-list\"), nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x56u, 0x00000000u, &out, &st, why, sizeof why) == -1 && strstr(why, "not in") && log_lines() == 0,
          "t_table_only: 0x56 (not in A's table) is refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0xD5u, 0x00300000u, &out, &st, why, sizeof why) == 0 && st == 1 && out == 0xFFFFFFE7u,
          "0xD5 with a bare mask goes through (core 3 reads -25)");
    CHECK(log_count("FORBIDDEN") == 0, "  ... and the made-up SMU saw nothing forbidden");
    /* the net: the made-up SMU itself catches what SRS never sends */
    log_reset();
    CHECK(drv_args(0x0000FFE7u) == 24 && drv_cmd("rsmu_cmd", 0x07u) == 4 && log_count("FORBIDDEN") == 1, "0x07 written to the made-up rsmu_cmd directly: FORBIDDEN");
    CHECK(drv_write("rsmu_cmd", "6", 1) == 1 && log_count("FORBIDDEN") == 2, "a 1-byte (text) opcode \"6\": FORBIDDEN");
    CHECK(drv_cmd("mp1_smu_cmd", 0x35u) >= 0 && log_count("mp1_smu_cmd") >= 1 && log_count("FORBIDDEN") >= 3, "a write to mp1_smu_cmd: FORBIDDEN");
    {
        int before = log_count("FORBIDDEN");
        CHECK(drv_cmd("hsmp_smu_cmd", 0x01u) >= 0 && log_count("FORBIDDEN") > before, "a write to hsmp_smu_cmd: FORBIDDEN");
    }
    {
        char *l = slurp(logf_);
        CHECK(!strstr(l, "status 0x01 set") && !strstr(l, "result"), "  ... and none of them ran (no set, no answer)");
        free(l);
    }
    log_reset();
    CHECK(drv_args(0x00000000u) == 24 && drv_cmd("rsmu_cmd", 0x56u) == 4 && log_count("FORBIDDEN") == 1, "t_fake_reads_tables: 0x56 written directly: FORBIDDEN");
    log_reset();
    CHECK(drv_args(0x00300000u) == 24 && drv_cmd("rsmu_cmd", 0xD5u) == 4 && drv_args(0x0030FFE4u) == 24 && drv_cmd("rsmu_cmd", 0x06u) == 4 &&
          log_count("FORBIDDEN") == 0 && log_count("status 0x01 set core-mask 0x00300000 co -28") == 1,
          "  ... 0xD5 and 0x06 written directly are not (the set stored -28 on core 3)");
    log_reset();
    CHECK(drv_args(0x003FFFE4u) == 24 && drv_cmd("rsmu_cmd", 0x06u) == 4 && log_count("FORBIDDEN") == 1, "  ... 0x06 with bits 19:16 set, written directly: FORBIDDEN (the row's own check)");
    log_reset();
}

static void t_arg_checks(void)
{
    unsigned out = 0, st = 0;
    char why[300] = "";
    printf("== arg0 is checked before anything is sent (V2)\n");
    raphael8("argchecks");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x06u, 0x003FFFE7u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0x06 with bits 19:16 set (0x003FFFE7, the 20-bit form): refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x06u, 0x0130FFE7u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0x06 with bit 24 set (bits 27:24): refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x06u, 0x0030FFC0u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0x06 with a CO of -64: refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0x06u, 0x00300033u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0x06 with a CO of +51: refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0xD5u, 0x00300001u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0xD5 with low bits set (not a bare mask): refused, nothing written");
    CHECK(cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, 0xD5u, 0x01300000u, &out, &st, why, sizeof why) == -1 && log_lines() == 0,
          "0xD5 with bit 24 set: refused, nothing written");
    CHECK(log_count("FORBIDDEN") == 0, "  ... nothing forbidden reached the made-up SMU");
}

static void t_short_write(void)
{
    char why[300] = "";
    printf("== a short write is an error, nothing more is sent (V2)\n");
    raphael8("short");
    setenv("FAKE_SYSFS_FAULT", "smu-short-write", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == -1 && strstr(why, "short write"), "smu_args takes 16 of 24 bytes: -1, \"short write\"");
    CHECK(log_count("rsmu_cmd") == 0, "  ... and no rsmu_cmd write follows");
    unsetenv("FAKE_SYSFS_FAULT");
}

static void t_guard_real(void)
{
    unsigned out = 0, st = 0;
    char why[300] = "", z[1] = "";
    cs_read r;
    static const char *const roots[] = { "", "/", "//", "/tmp/..", "/./" };
    size_t k;
    int ok = 1;
    printf("== test mode: the set path never reaches the real driver\n");
    raphael8("guard");
    for (k = 0; k < sizeof roots / sizeof roots[0]; k++) {
        if (cs_smu_set(roots[k], 1, -12, why, sizeof why) != -1 || !strstr(why, "test mode")) ok = 0;
        if (cs_smu_send(roots[k], cs_co_msgs, cs_co_nmsgs, 0x06u, 0x0010FFF4u, &out, &st, why, sizeof why) != -1 || !strstr(why, "test mode")) ok = 0;
        if (cs_write_gate(roots[k], &r, why, sizeof why) != 0) ok = 0;
    }
    CHECK(ok, "cs_smu_set, cs_smu_send and cs_write_gate refuse \"\", \"/\", \"//\", \"/tmp/..\" and \"/./\" (test mode)");
    CHECK(log_lines() == 0 && !log_count("BLOCKED"), "  ... nothing written, nothing real opened");
    CHECK(cs_smu_set(NULL, 1, -12, why, sizeof why) == -1 && cs_write_gate(NULL, &r, why, sizeof why) == 0 && cs_smu_set(z, 1, -12, why, sizeof why) == -1,
          "  ... nor a NULL root");
}

static void t_write_gate(void)
{
    static const int l3[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8 };
    cs_read r;
    char why[300];
    printf("== the write gate (cs_write_gate)\n");
    raphael8("gate");
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 1 && r.state == COS_OK && r.n == 8 && r.co[2] == -20 && r.co[7] == -25,
          "Raphael, one CCD, 8 cores, Ryzen 7 7800X3D: 1, start holds every core's CO");
    CHECK(log_count("FORBIDDEN") == 0 && log_count("status 0x01 set") == 0, "  ... nothing but reads sent");
    machine("gate2ccd", 16, l3, NULL, "20\n");
    cpuinfo("AMD Ryzen 9 7950X 16-Core Processor");
    log_reset();
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "core numbering") && cmds_logged() == 0, "two CCDs: 0, \"core numbering\", nothing sent");
    CHECK(cs_smu_set(root, 1, -12, why, sizeof why) == -1 && strstr(why, "core numbering") && cmds_logged() == 0, "  ... and cs_smu_set refuses it by itself");
    machine("gategranite", 8, NULL, NULL, "23\n");
    cpuinfo("AMD Ryzen 7 9700X 8-Core Processor");
    fake_co(CO8);
    log_reset();
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "read-only") && cmds_logged() == 0, "Granite Ridge: 0, \"read-only\", nothing sent");
    CHECK(cs_smu_set(root, 1, -12, why, sizeof why) == -1 && strstr(why, "read-only") && cmds_logged() == 0, "  ... and cs_smu_set refuses it by itself");
    machine("gatenodrv", 8, NULL, NULL, NULL);
    cpuinfo(R7800);
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "ryzen_smu driver") && cmds_logged() == 0, "no driver: 0");
    machine("gatenocpuinfo", 8, NULL, NULL, "20\n");
    fake_co(CO8);
    log_reset();
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "model name") && cmds_logged() == 0, "no /proc/cpuinfo: 0, the model name could not be read (fail closed)");
    raphael8("gateecho");
    setenv("FAKE_SYSFS_FAULT", "smu-echo", 1);
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "could not be read") && log_count("status 0x01 set") == 0, "the read fails: 0");
    unsetenv("FAKE_SYSFS_FAULT");
}

static void t_write_gate_six_core(void)
{
    cs_read r;
    char why[300];
    printf("== fewer than 8 cores in the CCD: read only (V1)\n");
    machine("six", 6, NULL, NULL, "20\n");
    cpuinfo("AMD Ryzen 5 7600X 6-Core Processor");
    fake_co(CO8);
    log_reset();
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && !strcmp(why, "fewer than 8 cores in its CCD: which core slot is which is not verified; read only"),
          "one CCD, core_id 0..5, Ryzen 5 7600X: 0, \"fewer than 8 cores in its CCD: ...; read only\"");
    CHECK(cmds_logged() == 0, "  ... nothing sent");
    CHECK(cs_smu_set(root, 1, -12, why, sizeof why) == -1 && strstr(why, "fewer than 8 cores") && cmds_logged() == 0, "  ... and cs_smu_set refuses it by itself");
}

static void t_write_gate_dragon_range(void)
{
    cs_read r;
    char why[300];
    printf("== Dragon Range (Ryzen 7045HX) reports as Raphael: read only (Q8 interim)\n");
    machine("dragon", 8, NULL, NULL, "20\n");
    cpuinfo("AMD Ryzen 7 7745HX");
    fake_co(CO8);
    log_reset();
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 &&
          !strcmp(why, "a Ryzen 7045HX laptop (Dragon Range) reports as Raphael; SRS writes CO only on desktop Raphael so far"),
          "codename 20, one CCD, \"AMD Ryzen 7 7745HX\": 0, the Dragon Range sentence");
    CHECK(cmds_logged() == 0, "  ... nothing sent");
    CHECK(cs_smu_set(root, 1, -12, why, sizeof why) == -1 && strstr(why, "Dragon Range") && cmds_logged() == 0, "  ... and cs_smu_set refuses it by itself");
    cpuinfo("AMD Ryzen 9 7945HX3D with Radeon Graphics");
    CHECK(cs_write_gate(root, &r, why, sizeof why) == 0 && strstr(why, "Dragon Range"), "  ... a 7945HX3D too");
}

static void t_smu_set_roundtrip(void)
{
    cs_read r;
    char why[300], *l;
    int want_core[8], want_co[8], diff[8], unc = 7, i;
    printf("== a set and its read-back\n");
    raphael8("roundtrip");
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0, "set core 2 to -12: 0 (status OK, not proof)");
    CHECK(cs_smu_read(root, &r) == 0 && r.state == COS_OK, "  ... read back");
    CHECK(r.co[2] == -12 && r.co[0] == -25 && r.co[1] == -25 && r.co[3] == -25 && r.co[7] == -25, "  ... core 2 reads -12, every other core unchanged");
    l = slurp(logf_);
    CHECK(count(l, "\tstatus 0x01 set ") == 1 && strstr(l, "rsmu_cmd\t0x06 arg 0x0020FFF4\tstatus 0x01 set core-mask 0x00200000 co -12") && !strstr(l, "FORBIDDEN"),
          "  ... the log has exactly one set line (0x06 arg 0x0020FFF4) and nothing forbidden");
    free(l);
    for (i = 0; i < 8; i++) { want_core[i] = i; want_co[i] = i == 2 ? -12 : -25; }
    CHECK(cs_vec_diff(&r, want_core, want_co, 8, diff, &unc) == 0 && unc == 0, "  ... cs_vec_diff: 0 differences, nothing unconfirmed");
    CHECK(cs_smu_set(root, 0, 3, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[0] == 3, "a positive value: core 0 at +3 reads +3");
    CHECK(cs_smu_set(root, 9, -12, why, sizeof why) == -1 && strstr(why, "core 9"), "a core that is not there: -1");
    CHECK(cs_smu_set(root, 2, -51, why, sizeof why) == -1 && cs_smu_set(root, 2, 51, why, sizeof why) == -1, "a CO outside -50..50: -1");
    CHECK(log_count("FORBIDDEN") == 0, "  ... nothing forbidden");
}

static void t_smu_set_faults(void)
{
    cs_read r;
    char why[300];
    int want_core[8], want_co[8], diff[8], unc = 0, i, n;
    printf("== set faults: the status of a set proves nothing\n");
    for (i = 0; i < 8; i++) { want_core[i] = i; want_co[i] = i == 2 ? -12 : -25; }   /* core 2 set to -12, the others as CO8 */
    raphael8("setignore");
    setenv("FAKE_SYSFS_FAULT", "smu-set-ignore", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0, "t_smu_set_ignore: the set returns 0 (status OK)");
    CHECK(cs_smu_read(root, &r) == 0 && r.co[2] == -20, "  ... the read shows the old value (-20)");
    n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
    CHECK(n == 1 && diff[0] == 2 && !unc, "  ... cs_vec_diff: 1 difference, core 2");
    raphael8("setwrong");
    setenv("FAKE_SYSFS_FAULT", "smu-set-wrong-core", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[2] == -20 && r.co[3] == -12,
          "t_smu_set_wrong_core: stored on core 3 instead of core 2");
    n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
    CHECK(n == 2 && diff[0] == 2 && diff[1] == 3, "  ... cs_vec_diff names 2 cores (2 and 3)");
    raphael8("setoff");
    setenv("FAKE_SYSFS_FAULT", "smu-set-off-by-one", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[2] == -11 &&
          cs_vec_diff(&r, want_core, want_co, 8, diff, &unc) == 1, "smu-set-off-by-one: -11 stored, 1 difference");
    raphael8("setbusy");
    setenv("FAKE_SYSFS_FAULT", "smu-set-busy", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == -1 && strstr(why, "0xFC"), "t_smu_set_busy: -1, why names 0xFC");
    unsetenv("FAKE_SYSFS_FAULT");
    CHECK(cs_smu_read(root, &r) == 0 && r.co[2] == -20, "  ... nothing stored");
    raphael8("setonce");
    setenv("FAKE_SYSFS_FAULT", "smu-set-busy-once", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == -1 && cs_smu_set(root, 2, -12, why, sizeof why) == 0 &&
          cs_smu_read(root, &r) == 0 && r.co[2] == -12, "smu-set-busy-once: only the first set is busy");
    raphael8("setignoreonce");
    setenv("FAKE_SYSFS_FAULT", "smu-set-ignore-once", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[2] == -20 &&
          cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[2] == -12, "smu-set-ignore-once: only the first set is ignored");
    raphael8("setwrongonce");
    setenv("FAKE_SYSFS_FAULT", "smu-set-wrong-core-once", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[3] == -12 && r.co[2] == -20 &&
          cs_smu_set(root, 2, -13, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[2] == -13 && r.co[3] == -12,
          "smu-set-wrong-core-once: only the first set lands on the next core");
    raphael8("setignoreafter");
    setenv("FAKE_SYSFS_FAULT", "smu-set-ignore-after-1", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_set(root, 3, -11, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 &&
          r.co[2] == -12 && r.co[3] == -25, "smu-set-ignore-after-1: the first set is stored, the second ignored");
    raphael8("foreign");
    setenv("FAKE_SYSFS_FAULT", "smu-foreign-after-1:0x00500000:-5", 1);
    CHECK(cs_smu_set(root, 2, -12, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[5] == -5 && r.co[2] == -12,
          "smu-foreign-after-1:0x00500000:-5: another program sets core 5 after the first command");
    n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
    CHECK(n == 1 && diff[0] == 5, "  ... cs_vec_diff names core 5");
    unsetenv("FAKE_SYSFS_FAULT");
    {   /* not a COS_OK reading, or a core it does not have: never a match */
        cs_read bad;
        memset(&bad, 0, sizeof bad);
        bad.state = COS_UNRELIABLE;
        CHECK(cs_vec_diff(&bad, want_core, want_co, 8, diff, &unc) == 8, "cs_vec_diff of a reading that is not OK: every core differs");
        r.n = 7;   /* core 7 not in the reading */
        n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
        CHECK(n >= 1 && diff[n - 1] == 7, "  ... a core the reading does not have differs");
    }
}

static void t_readback_echo(void)
{
    cs_read r;
    char why[300];
    int want_core[8], want_co[8], diff[8], unc = 0, i, n;
    printf("== the core 0 echo (V3)\n");
    raphael8("echo0");
    fake_co("0x00000000 0\n0x00100000 -25\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    setenv("FAKE_SYSFS_FAULT", "smu-read-echo-core0", 1);
    for (i = 0; i < 8; i++) { want_core[i] = i; want_co[i] = i == 0 ? 0 : i == 2 ? -20 : -25; }
    CHECK(cs_smu_read(root, &r) == 0 && r.co[0] == 0, "t_readback_core0_echo: core 0's read refused (OK + mask 0 echoed) reads 0");
    n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
    CHECK(n == 0 && unc == 1, "  ... cs_vec_diff against an expected 0: 0 differences, unconfirmed = 1 (never a match)");
    fake_co("0x00000000 -10\n0x00100000 -25\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    want_co[0] = -10;
    CHECK(cs_smu_read(root, &r) == 0 && r.co[0] == 0, "  ... core 0 really at -10, the same fault: the read gives 0");
    n = cs_vec_diff(&r, want_core, want_co, 8, diff, &unc);
    CHECK(n == 1 && diff[0] == 0 && unc == 0, "  ... cs_vec_diff against -10: 1 difference (a mismatch, not unconfirmed)");
    unsetenv("FAKE_SYSFS_FAULT");
    want_co[0] = 0;
    fake_co("0x00000000 0\n0x00100000 -25\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    CHECK(cs_smu_read(root, &r) == 0 && cs_vec_diff(&r, want_core, want_co, 8, diff, &unc) == 0 && unc == 1,
          "  ... even a real 0 on core 0 is unconfirmed (an echo reads the same)");
    want_co[1] = 0;
    fake_co("0x00000000 -25\n0x00100000 0\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    want_co[0] = -25;
    CHECK(cs_smu_read(root, &r) == 0 && cs_vec_diff(&r, want_core, want_co, 8, diff, &unc) == 0 && unc == 0, "  ... core 1 at 0 is a plain match (its mask is not 0)");
    /* the same hole after a set: a set ignored, then core 0's reads refused */
    raphael8("echo0after");
    fake_co("0x00000000 -10\n0x00100000 -25\n0x00200000 -20\n0x00300000 -25\n0x00400000 -25\n0x00500000 -25\n0x00600000 -25\n0x00700000 -25\n");
    setenv("FAKE_SYSFS_FAULT", "smu-set-ignore,smu-read-echo-core0-after-1", 1);
    for (i = 0; i < 8; i++) want_co[i] = i == 0 ? 0 : i == 2 ? -20 : -25;
    CHECK(cs_smu_set(root, 0, 0, why, sizeof why) == 0 && cs_smu_read(root, &r) == 0 && r.co[0] == 0 &&
          cs_vec_diff(&r, want_core, want_co, 8, diff, &unc) == 0 && unc == 1,
          "smu-read-echo-core0-after-1: core 0 set to 0 (ignored, still -10), its reads echoed: unconfirmed, not a match");
    printf("== another core's echo (V3)\n");
    raphael8("echo3");
    setenv("FAKE_SYSFS_FAULT", "smu-read-echo-mask:0x00300000", 1);
    CHECK(cs_smu_read(root, &r) && r.state != COS_OK && strstr(r.why, "core 3"), "t_readback_other_echo: core 3's echo is not COS_OK, why names core 3");
    raphael8("echo3after");
    setenv("FAKE_SYSFS_FAULT", "smu-read-echo-mask-after-1:0x00300000", 1);
    CHECK(cs_smu_set(root, 3, -20, why, sizeof why) == 0 && cs_smu_read(root, &r) && r.state != COS_OK && strstr(r.why, "core 3"),
          "smu-read-echo-mask-after-1:0x00300000: after a set, core 3's reads echo: not COS_OK");
    unsetenv("FAKE_SYSFS_FAULT");
}

static void t_zensmu_lock(void)
{
    char p[600], why[300];
    int fd = -5, held;
    struct stat sb;
    printf("== ZenSMU's lock file (/run/lock/zensmu.lock), taken as cooperation\n");
    raphael8("zlock");
    snprintf(p, sizeof p, "%s/run/lock/zensmu.lock", root);
    CHECK(cs_zensmu_lock(root, 100, &fd, why, sizeof why) == 0 && fd == -1 && stat(p, &sb), "no lock file: nothing to take (and SRS never creates it)");
    mkp("/run/lock");
    PUTS("", "/run/lock/zensmu.lock");
    held = open(p, O_RDONLY | O_CLOEXEC);
    CHECK(held >= 0 && !flock(held, LOCK_EX | LOCK_NB), "(the test holds it, as ZenSMU would)");
    CHECK(cs_zensmu_lock(root, 150, &fd, why, sizeof why) == -1 && strstr(why, "ZenSMU") && fd == -1, "held by another program: -1 after the wait, why names ZenSMU");
    if (held >= 0) { flock(held, LOCK_UN); close(held); }
    CHECK(cs_zensmu_lock(root, 150, &fd, why, sizeof why) == 0 && fd >= 0, "let go: taken (an fd)");
    held = open(p, O_RDONLY | O_CLOEXEC);
    CHECK(held >= 0 && flock(held, LOCK_EX | LOCK_NB) == -1, "  ... while SRS holds it, another program cannot take it");
    cs_zensmu_unlock(fd);
    CHECK(held >= 0 && !flock(held, LOCK_EX | LOCK_NB), "  ... after cs_zensmu_unlock it can");
    if (held >= 0) close(held);
    CHECK(cs_zensmu_lock("", 100, &fd, why, sizeof why) == -1 && strstr(why, "test mode") && fd == -1, "test mode: the real /run/lock is never touched");
    CHECK(log_lines() == 0, "  ... and the lock sends nothing");
}

/* t_smu_mutex: two threads, 200 reads and 200 sets; the made-up driver logs INTERLEAVED when one thread's smu_args write
   comes between another thread's smu_args write and its rsmu_cmd */
typedef struct { int bad; } mt_t;
static void *mt_reads(void *p)
{
    mt_t *x = p;
    cs_read *r = malloc(sizeof *r);
    int i;
    for (i = 0; r && i < 200; i++) if (cs_smu_read(root, r) && r->state == COS_FAILED) x->bad++;
    free(r);
    return NULL;
}
static void *mt_sets(void *p)
{
    mt_t *x = p;
    char why[300];
    int i;
    for (i = 0; i < 200; i++) if (cs_smu_set(root, 2, i % 2 ? -12 : -13, why, sizeof why)) x->bad++;
    return NULL;
}
static void *ctl_args(void *p) { (void)p; drv_args(0x00200000u); drv_cmd("rsmu_cmd", 0xD5u); return NULL; }
static void t_smu_mutex(void)
{
    pthread_t a, b;
    mt_t xa = { 0 }, xb = { 0 };
    printf("== one SMU lock for reads and sets (two threads)\n");
    raphael8("mutex");
    drv_args(0x00100000u);   /* the control: this thread's arguments, then another thread's, before this thread's command */
    if (!pthread_create(&a, NULL, ctl_args, NULL)) pthread_join(a, NULL);
    CHECK(log_count("INTERLEAVED") >= 1, "control: the made-up driver catches an smu_args write between another thread's smu_args and rsmu_cmd");
    log_reset();
    if (pthread_create(&a, NULL, mt_reads, &xa)) { CHECK(0, "thread A"); return; }
    if (pthread_create(&b, NULL, mt_sets, &xb)) { pthread_join(a, NULL); CHECK(0, "thread B"); return; }
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    CHECK(xb.bad == 0 && xa.bad == 0, "200 reads and 200 sets ran (no file errors)");
    CHECK(log_count("\tstatus 0x01 set ") == 200, "  ... 200 set lines");
    CHECK(log_count("INTERLEAVED") == 0 && log_count("FORBIDDEN") == 0, "  ... and no command's smu_args / rsmu_cmd pair was split by another thread");
    log_reset();
}

static void t_fake_d_hook_absent(void)
{
    char p[600];
    int fd, e;
    printf("== IR-8: no chain D made-up hardware linked\n");
    raphael8("dhook");
    mkp("/sys/devices/system/cpu/cpufreq");
    PUTS("1\n", "/sys/devices/system/cpu/cpufreq/boost");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/boost", root);
    fd = open(p, O_WRONLY | O_CLOEXEC);
    e = errno;
    if (fd >= 0) close(fd);
    CHECK(fd < 0 && e == EACCES && log_count("cpufreq/boost\t(open for writing)\tDENIED") == 1, "a write-open of ROOT/sys/devices/system/cpu/cpufreq/boost is DENIED");
    log_reset();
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
    t_set_arg_raphael();
    t_msg_tables();
    t_opcode_whitelist();
    t_arg_checks();
    t_short_write();
    t_guard_real();
    t_write_gate();
    t_write_gate_six_core();
    t_write_gate_dragon_range();
    t_smu_set_roundtrip();
    t_smu_set_faults();
    t_readback_echo();
    t_zensmu_lock();
    t_smu_mutex();
    t_fake_d_hook_absent();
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
