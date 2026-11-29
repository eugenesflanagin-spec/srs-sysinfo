/* nvml_stub.c - a stand-in for libnvidia-ml.so.1 (NVIDIA's NVML) and libnvidia-api.so.1 (the driver's NVAPI) for the
 * tests: the NVML calls GPU Top makes (tests/gpu-top-test.sh) and, since SRS 3.0, the calls of SRS's GPU service
 * srs-burnerd for an NVIDIA card (tests/burnerd-nvidia-test.sh). One made-up card. Never talks to hardware, opens no
 * device file, loads nothing.
 *
 * Build: gcc -shared -fPIC -o libnvml_stub.so tests/nvml_stub.c
 * Use:   GPU Top: SRS_TEST_NVML_LIB=/abs/libnvml_stub.so; srs-burnerd's TEST build: SRS_BURNERD_TEST_NVML_LIB=/abs/... and
 *        SRS_BURNERD_TEST_NVAPI_LIB=/abs/... (the same file: it also exports nvapi_QueryInterface)
 *
 * Without NVML_STUB_STATE it answers fixed values for one card at PCI 0000:01:00.0, exactly as before (GPU Top's test
 * depends on them). With NVML_STUB_STATE=FILE it is SCRIPTED: FILE holds "key = value" lines, read again at every
 * handle lookup and written back after every change the service makes, so a test can set the card's state between two
 * requests and read what the service did. Keys (all optional; the defaults are the fixed card's):
 *   pci = 0000:01:00.0            the card's PCI address (NVML's own form "00000000:01:00.0" is answered too)
 *   pci_device_id = 0x268410de    device id << 16 | vendor id, as NVML gives it
 *   pci_subsys_id = 0x88111eae    subsystem device << 16 | subsystem vendor
 *   uuid = GPU-...                name = ...
 *   core_off = 0                  core_min = -1000     core_max = 1000       the graphics clock offset (MHz, P-state 0)
 *   mem_off = 0                   mem_min = -2000      mem_max = 3000        the memory clock offset (MHz, P-state 0)
 *   power_mw = 450000             power_min_mw = 150000  power_max_mw = 600000  power_default_mw = 450000
 *   graphics_clocks = 210,1000,2000,2520,3105   the supported graphics clocks (MHz); max_graphics_mhz = 3105
 *   locked = none | MIN-MAX       the graphics clock lock as the stand-in holds it (NVML cannot read it back; the test can)
 *   mem_locked = none | set       a memory clock lock (another program's); NVML's reset clears it
 *   refuse = NAME,NAME            these calls fail with refuse_code (default 3, NOT_SUPPORTED): set_core, set_mem,
 *                                 set_power, lock, unlock, unlock_mem, get_offsets, get_power, init, pci_info
 *   refuse_code = 4               (4 = NO_PERMISSION, as a service without CAP_SYS_ADMIN would get [check])
 *   ignore = NAME,NAME            these changes are accepted and NOT stored (set_core, set_mem, set_power): a read-back
 *                                 mismatch
 *   apply_fail = NAME,NAME        these changes ARE stored and still answer refuse_code (a driver that applies a value and
 *                                 reports an error: RTM review L62), once each - the name is taken off the list
 *   lost_after = N                after N changes every call answers GPU_IS_LOST (15): the card fell off the bus
 *   lookup_fail_after = N         the handle lookup (nvmlDeviceGetHandleByPciBusId) after N more good ones answers
 *                                 UNKNOWN (999) once - a passing NVML error, not a lost card - then the key is -1 again
 *                                 (RTM review L39: NVML failing inside the return's own write, after its first read)
 *   nudge_core = N                a change of the core offset reads N MHz higher than asked (a driver that rounds)
 *   curve = flat | shaped | none  the NVAPI voltage/clock curve: every point offset alike, one point offset on its own
 *                                 (another program shaped it), or NVAPI not offered (its calls are missing)
 *   curve_points = 12             how many points the curve has (1 .. 255)
 *   driver_version = 999.99       what nvmlSystemGetDriverVersion answers (the service compares it with ROOT's
 *                                 /sys/module/nvidia/version: 3.0 phase 11 triple check)
 *   post_after = N                (3.0 phase 11 triple check: the reviewer's scenario hooks, done in C) right after
 *   post_path = PATH              change N was stored, write post_text (and a newline) to PATH - only a path under
 *   post_text = TEXT              FAKE_SYSFS_ROOT, written with a raw system call past the test's write shim (a card
 *                                 going to sleep, nvidia-settings or LACT appearing mid-change) - and with post_kill = 1
 *   post_kill = 1                 end the process at once with SIGKILL (the service killed after its first write)
 *   post_append = 1               append post_text instead of replacing the file (a line for the made-up uevent feed)
 *   post_sleep_ms = N             then wait N ms (so the service's reset watch has read that line)
 * STATE.atN (a file next to STATE): once N changes were made, its "key = value" lines are read after STATE's own at
 * every load (a value that changes in the middle of a change: the UUID, the default power limit).
 * A SECOND card (3.0 phase 11 triple check): NVML_STUB_STATE2=FILE holds the same keys for another card (default PCI
 * 0000:02:00.0, its own UUID); NVML answers both, NVAPI lists both (by their bus numbers), every call works on the card
 * whose handle it gets, and each card's state is written back to its own file. Without NVML_STUB_STATE2: one card only.
 * NVML_STUB_LOG=FILE gets one line per call ("NAME args -> rc"). The serial number call (nvmlDeviceGetSerial) logs
 * "SERIAL-ASKED" - SRS must never call it; an NVAPI interface id the stand-in does not offer is logged as
 * "NVAPI-UNKNOWN 0x..." and answered NULL (the curve WRITE id, 0x0733e009, among them: SRS has no curve write).
 * NVAPI's versioned structs are checked like the driver does: a wrong "version" (low 16 bits = the struct's size) is
 * refused with NVAPI_INCOMPATIBLE_STRUCT_VERSION (-9).
 *
 * Test code only; never installed, never shipped.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

typedef void *nvdev;
typedef struct { unsigned gpu, memory; } nv_util;
typedef struct { unsigned long long total, free, used; } nv_mem;
typedef struct { unsigned pid; unsigned long long used; unsigned gi, ci; } nv_proc;
/* nvmlPciInfo_t (v3): busIdLegacy[16], domain, bus, device, pciDeviceId, pciSubSystemId, busId[32] */
typedef struct { char busIdLegacy[16]; unsigned domain, bus, device, pciDeviceId, pciSubSystemId; char busId[32]; } nv_pci;
/* nvmlClockOffset_v1_t: version, type, pstate, clockOffsetMHz, minClockOffsetMHz, maxClockOffsetMHz */
typedef struct { unsigned version; int type, pstate, off, min, max; } nv_off;
_Static_assert(sizeof(nv_pci) == 68, "nvmlPciInfo_t");
_Static_assert(sizeof(nv_off) == 24, "nvmlClockOffset_v1_t");

static int inited;
static char card[2];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    int scripted, present;
    char pci[20], uuid[96], name[96];
    unsigned devid, subsys;
    int core_off, core_min, core_max, mem_off, mem_min, mem_max;
    unsigned power_mw, power_min_mw, power_max_mw, power_default_mw;
    unsigned clocks[64];
    int nclocks, max_graphics;
    int lock_min, lock_max;         /* -1 = none */
    int mem_locked;
    char refuse[200], ignore[200], apply_fail[200];
    int refuse_code, lost_after, changes, nudge_core, lookup_fail_after;
    char curve[16];
    int curve_points;
    char drv[40];
    int post_after, post_kill, post_append, post_sleep_ms;
    char post_path[300], post_text[300];
} stub_card;
static stub_card C[2];
static stub_card *S_ = &C[0];
#define S (*S_)

static void defaults(void)
{
    memset(&S, 0, sizeof S);
    snprintf(S.pci, sizeof S.pci, S_ == &C[1] ? "0000:02:00.0" : "0000:01:00.0");
    snprintf(S.uuid, sizeof S.uuid, S_ == &C[1] ? "GPU-22222222-1111-2222-3333-444444444444" : "GPU-00000000-1111-2222-3333-444444444444");
    snprintf(S.name, sizeof S.name, "NVIDIA GeForce RTX 4090 (stub)");
    S.devid = 0x268410deu;
    S.subsys = 0x88111eaeu;
    S.core_min = -1000; S.core_max = 1000;
    S.mem_min = -2000; S.mem_max = 3000;
    S.power_mw = 450000; S.power_min_mw = 150000; S.power_max_mw = 600000; S.power_default_mw = 450000;
    S.clocks[0] = 210; S.clocks[1] = 1000; S.clocks[2] = 2000; S.clocks[3] = 2520; S.clocks[4] = 3105;
    S.nclocks = 5;
    S.max_graphics = 3105;
    S.lock_min = S.lock_max = -1;
    S.refuse_code = 3;
    S.lost_after = -1;
    S.lookup_fail_after = -1;
    snprintf(S.curve, sizeof S.curve, "flat");
    S.curve_points = 12;
    snprintf(S.drv, sizeof S.drv, "999.99");
    S.post_after = -1;
}
/* the state file of the card S_ points at ("" = none) */
static const char *state_file(void) { const char *p = getenv(S_ == &C[1] ? "NVML_STUB_STATE2" : "NVML_STUB_STATE"); return p ? p : ""; }

static void slog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void slog(const char *fmt, ...)
{
    const char *p = getenv("NVML_STUB_LOG");
    FILE *f;
    va_list ap;
    if (!p || !*p || !(f = fopen(p, "a"))) return;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void parse(const char *p)   /* (mu held) "key = value" lines of file p into S */
{
    FILE *f;
    char line[400];
    if (!p || !*p || !(f = fopen(p, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        char k[64], v[300];
        line[strcspn(line, "\n")] = 0;
        if (sscanf(line, " %63[a-z_] = %299[^\n]", k, v) != 2) continue;
#define NUM(name, field) else if (!strcmp(k, name)) field = (int)strtol(v, NULL, 0)
#define UNUM(name, field) else if (!strcmp(k, name)) field = (unsigned)strtoul(v, NULL, 0)
#define STR(name, field) else if (!strcmp(k, name)) snprintf(field, sizeof field, "%s", v)
        if (0) {}
        STR("pci", S.pci); STR("uuid", S.uuid); STR("name", S.name);
        UNUM("pci_device_id", S.devid); UNUM("pci_subsys_id", S.subsys);
        NUM("core_off", S.core_off); NUM("core_min", S.core_min); NUM("core_max", S.core_max);
        NUM("mem_off", S.mem_off); NUM("mem_min", S.mem_min); NUM("mem_max", S.mem_max);
        UNUM("power_mw", S.power_mw); UNUM("power_min_mw", S.power_min_mw); UNUM("power_max_mw", S.power_max_mw);
        UNUM("power_default_mw", S.power_default_mw);
        NUM("max_graphics_mhz", S.max_graphics); NUM("refuse_code", S.refuse_code); NUM("lost_after", S.lost_after);
        NUM("lookup_fail_after", S.lookup_fail_after);
        NUM("changes", S.changes); NUM("nudge_core", S.nudge_core); NUM("curve_points", S.curve_points);
        STR("refuse", S.refuse); STR("ignore", S.ignore); STR("apply_fail", S.apply_fail); STR("curve", S.curve); STR("driver_version", S.drv);
        NUM("post_after", S.post_after); NUM("post_kill", S.post_kill); STR("post_path", S.post_path); STR("post_text", S.post_text);
        NUM("post_append", S.post_append); NUM("post_sleep_ms", S.post_sleep_ms);
        else if (!strcmp(k, "graphics_clocks")) {
            char *t, *sv = NULL;
            S.nclocks = 0;
            for (t = strtok_r(v, ",", &sv); t && S.nclocks < 64; t = strtok_r(NULL, ",", &sv)) S.clocks[S.nclocks++] = (unsigned)atoi(t);
        } else if (!strcmp(k, "locked")) {
            if (sscanf(v, "%d-%d", &S.lock_min, &S.lock_max) != 2) S.lock_min = S.lock_max = -1;
        } else if (!strcmp(k, "mem_locked")) S.mem_locked = !strcmp(v, "set");
#undef NUM
#undef UNUM
#undef STR
    }
    fclose(f);
}

static void load1(void)   /* (mu held) the card S_ points at: its defaults, its file, then FILE.atN */
{
    const char *p = state_file();
    char at[600];
    FILE *f;
    defaults();
    if (!*p || !(f = fopen(p, "r"))) return;
    fclose(f);
    S.scripted = S.present = 1;
    parse(p);
    snprintf(at, sizeof at, "%s.at%d", p, S.changes);
    if (S.changes > 0 && !access(at, R_OK)) parse(at);
    if (S.curve_points < 1) S.curve_points = 1;
    if (S.curve_points > 255) S.curve_points = 255;
}

static void load(void)   /* (mu held) both cards; S_ is left as it was */
{
    stub_card *keep = S_;
    S_ = &C[0]; load1(); C[0].present = 1;
    S_ = &C[1]; load1();
    S_ = keep;
}

/* (mu held) the card a handle names (NULL or unknown: the first) */
static void pick(nvdev d) { S_ = d == (nvdev)&card[1] && C[1].present ? &C[1] : &C[0]; }

static void post_hook(void);
static void save(void)   /* (mu held) the state back, for the test to read */
{
    const char *p = state_file();
    char tmp[600];
    FILE *f;
    int i;
    if (!S.scripted || !p || !*p) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    if (!(f = fopen(tmp, "w"))) return;
    fprintf(f, "pci = %s\nuuid = %s\nname = %s\npci_device_id = 0x%08x\npci_subsys_id = 0x%08x\n", S.pci, S.uuid, S.name, S.devid, S.subsys);
    fprintf(f, "core_off = %d\ncore_min = %d\ncore_max = %d\nmem_off = %d\nmem_min = %d\nmem_max = %d\n", S.core_off, S.core_min, S.core_max,
            S.mem_off, S.mem_min, S.mem_max);
    fprintf(f, "power_mw = %u\npower_min_mw = %u\npower_max_mw = %u\npower_default_mw = %u\n", S.power_mw, S.power_min_mw, S.power_max_mw,
            S.power_default_mw);
    fprintf(f, "graphics_clocks = ");
    for (i = 0; i < S.nclocks; i++) fprintf(f, "%s%u", i ? "," : "", S.clocks[i]);
    fprintf(f, "\nmax_graphics_mhz = %d\n", S.max_graphics);
    if (S.lock_min >= 0) fprintf(f, "locked = %d-%d\n", S.lock_min, S.lock_max); else fprintf(f, "locked = none\n");
    fprintf(f, "mem_locked = %s\n", S.mem_locked ? "set" : "none");
    if (S.refuse[0]) fprintf(f, "refuse = %s\n", S.refuse);
    if (S.ignore[0]) fprintf(f, "ignore = %s\n", S.ignore);
    fprintf(f, "apply_fail = %s\n", S.apply_fail);
    fprintf(f, "refuse_code = %d\nlost_after = %d\nchanges = %d\nnudge_core = %d\ncurve = %s\ncurve_points = %d\n", S.refuse_code, S.lost_after,
            S.changes, S.nudge_core, S.curve, S.curve_points);
    if (strcmp(S.drv, "999.99")) fprintf(f, "driver_version = %s\n", S.drv);
    if (S.lookup_fail_after >= 0) fprintf(f, "lookup_fail_after = %d\n", S.lookup_fail_after);
    if (S.post_after >= 0) fprintf(f, "post_after = %d\npost_kill = %d\npost_path = %s\npost_text = %s\npost_append = %d\npost_sleep_ms = %d\n", S.post_after,
                                   S.post_kill, S.post_path, S.post_text, S.post_append, S.post_sleep_ms);
    fclose(f);
    rename(tmp, p);
    post_hook();
}

/* (mu held) the scenario hook right after change N: a file under FAKE_SYSFS_ROOT written past the write shim (raw system
   calls), or the process killed; done once (post_after is then cleared in the state file) */
static void post_hook(void)
{
    const char *root = getenv("FAKE_SYSFS_ROOT");
    if (S.post_after < 0 || S.changes != S.post_after) return;
    S.post_after = -1;
    if (S.post_path[0] && root && *root && !strncmp(S.post_path, root, strlen(root)) && S.post_path[strlen(root)] == '/' && !strstr(S.post_path, "/../")) {
        char t[310];
        int fd = (int)syscall(SYS_openat, AT_FDCWD, S.post_path, O_WRONLY | O_CREAT | (S.post_append ? O_APPEND : O_TRUNC) | O_CLOEXEC, 0644);
        int l = snprintf(t, sizeof t, "%s\n", S.post_text);
        if (fd >= 0) { if (syscall(SYS_write, fd, t, (size_t)l) < 0) {} syscall(SYS_close, fd); }
        slog("POST-HOOK wrote %s", S.post_path);
    }
    if (S.post_sleep_ms > 0 && S.post_sleep_ms <= 5000) { struct timespec ts = { S.post_sleep_ms / 1000, (long)(S.post_sleep_ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }
    {   /* written back without the hook, so it runs once */
        int k = S.post_kill;
        S.post_kill = 0;
        save();
        if (k) { slog("POST-HOOK kill"); kill(getpid(), SIGKILL); }
    }
}

static int listed(const char *list, const char *name)
{
    size_t l = strlen(name);
    const char *p = list;
    while ((p = strstr(p, name))) {
        if ((p == list || p[-1] == ',') && (p[l] == 0 || p[l] == ',')) return 1;
        p += l;
    }
    return 0;
}

/* (mu held) apply_fail: this change was stored and answers an error anyway, once (the name taken off the list) */
static int applied_fail(const char *what)
{
    if (!listed(S.apply_fail, what)) return 0;
    S.apply_fail[0] = 0;
    return 1;
}

/* (mu held) 0 = go on; else the answer: the card is lost, or this call is scripted to fail */
static int gate(const char *what)
{
    if (S.lost_after >= 0 && S.changes >= S.lost_after) return 15;   /* NVML_ERROR_GPU_IS_LOST */
    if (listed(S.refuse, what)) return S.refuse_code;
    return 0;
}

static int norm_pci_eq(const char *a, const char *b)   /* "00000000:01:00.0" == "0000:01:00.0" */
{
    if (strlen(a) == 16 && !strncmp(a, "0000", 4)) a += 4;
    if (strlen(b) == 16 && !strncmp(b, "0000", 4)) b += 4;
    return !strcasecmp(a, b);
}

int nvmlInit_v2(void)
{
    int rc;
    pthread_mutex_lock(&mu);
    load();
    rc = gate("init");
    if (!rc) inited = 1;
    pthread_mutex_unlock(&mu);
    slog("nvmlInit_v2 -> %d", rc);
    return rc;
}
int nvmlShutdown(void) { inited = 0; slog("nvmlShutdown -> 0"); return 0; }
const char *nvmlErrorString(int rc)
{
    return rc == 3 ? "Not Supported" : rc == 4 ? "Insufficient Permissions" : rc == 15 ? "GPU is lost" : rc == 2 ? "Invalid Argument" : "Unknown Error";
}
int nvmlDeviceGetHandleByPciBusId_v2(const char *pci, nvdev *d)
{
    int rc;
    if (!inited) return 1;
    int k = 0;
    pthread_mutex_lock(&mu);
    load();
    if (C[1].present && norm_pci_eq(pci, C[1].pci)) k = 1;
    S_ = &C[k];
    rc = S.lost_after >= 0 && S.changes >= S.lost_after ? 15 : norm_pci_eq(pci, S.pci) ? 0 : 6;   /* NVML_ERROR_NOT_FOUND */
    if (!rc && S.lookup_fail_after >= 0) {   /* (RTM review L39) one passing error after N good lookups */
        if (S.lookup_fail_after == 0) rc = 999;
        S.lookup_fail_after = S.lookup_fail_after == 0 ? -1 : S.lookup_fail_after - 1;
        save();
    }
    pthread_mutex_unlock(&mu);
    if (!rc) *d = &card[k];
    if (S.scripted) slog("nvmlDeviceGetHandleByPciBusId_v2 %s -> %d", pci, rc);
    return rc;
}
int nvmlDeviceGetName(nvdev d, char *b, unsigned n) { pick(d); snprintf(b, n, "%s", S.name); return 0; }
int nvmlDeviceGetUUID(nvdev d, char *b, unsigned n) { pick(d); snprintf(b, n, "%s", S.uuid); return 0; }
int nvmlDeviceGetSerial(nvdev d, char *b, unsigned n) { (void)d; slog("SERIAL-ASKED"); snprintf(b, n, "1320000000000"); return 0; }
int nvmlSystemGetDriverVersion(char *b, unsigned n) { snprintf(b, n, "%s", C[0].drv[0] ? C[0].drv : "999.99"); return 0; }
int nvmlDeviceGetVbiosVersion(nvdev d, char *b, unsigned n) { (void)d; snprintf(b, n, "95.02.18.80.5F"); return 0; }
int nvmlDeviceGetMemoryBusWidth(nvdev d, unsigned *v) { (void)d; *v = 384; return 0; }
int nvmlDeviceGetNumGpuCores(nvdev d, unsigned *v) { (void)d; *v = 16384; return 0; }
int nvmlDeviceGetClockInfo(nvdev d, int t, unsigned *v) { (void)d; *v = t == 0 ? 2520 : t == 2 ? 10501 : 1000; return 0; }
int nvmlDeviceGetMaxClockInfo(nvdev d, int t, unsigned *v) { pick(d); *v = t == 0 ? (unsigned)S.max_graphics : t == 2 ? 10501 : 2000; return 0; }
int nvmlDeviceGetUtilizationRates(nvdev d, nv_util *u) { (void)d; u->gpu = 87; u->memory = 41; return 0; }
int nvmlDeviceGetEncoderUtilization(nvdev d, unsigned *u, unsigned *p) { (void)d; *u = 12; *p = 167000; return 0; }
int nvmlDeviceGetDecoderUtilization(nvdev d, unsigned *u, unsigned *p) { (void)d; *u = 5; *p = 167000; return 0; }
int nvmlDeviceGetMemoryInfo(nvdev d, nv_mem *m)
{
    (void)d;
    m->total = 24ULL << 30; m->used = 6ULL << 30; m->free = m->total - m->used;
    return 0;
}
int nvmlDeviceGetPowerUsage(nvdev d, unsigned *v) { (void)d; *v = 312500; return 0; }
int nvmlDeviceGetEnforcedPowerLimit(nvdev d, unsigned *v) { (void)d; *v = S.power_mw; return 0; }
int nvmlDeviceGetPowerManagementLimitConstraints(nvdev d, unsigned *a, unsigned *b) { pick(d); *a = S.power_min_mw; *b = S.power_max_mw; return 0; }
int nvmlDeviceGetPowerManagementDefaultLimit(nvdev d, unsigned *v) { pick(d); *v = S.power_default_mw; return 0; }
int nvmlDeviceGetTemperature(nvdev d, int s, unsigned *v) { (void)d; (void)s; *v = 66; return 0; }
int nvmlDeviceGetTemperatureThreshold(nvdev d, int t, unsigned *v) { (void)d; *v = t == 0 ? 92 : 87; return 0; }
int nvmlDeviceGetFanSpeed(nvdev d, unsigned *v) { (void)d; *v = 55; return 0; }
int nvmlDeviceGetCurrPcieLinkGeneration(nvdev d, unsigned *v) { (void)d; *v = 4; return 0; }
int nvmlDeviceGetCurrPcieLinkWidth(nvdev d, unsigned *v) { (void)d; *v = 16; return 0; }
int nvmlDeviceGetMaxPcieLinkGeneration(nvdev d, unsigned *v) { (void)d; *v = 4; return 0; }
int nvmlDeviceGetMaxPcieLinkWidth(nvdev d, unsigned *v) { (void)d; *v = 16; return 0; }
int nvmlDeviceGetPcieThroughput(nvdev d, int c, unsigned *v) { (void)d; *v = c == 0 ? 1234 : 5678; return 0; }
int nvmlDeviceGetCurrentClocksEventReasons(nvdev d, unsigned long long *r) { (void)d; *r = 0x4 | 0x20; return 0; }
int nvmlDeviceGetPerformanceState(nvdev d, int *p) { (void)d; *p = 2; return 0; }
int nvmlDeviceGetComputeRunningProcesses_v2(nvdev d, unsigned *n, nv_proc *p)
{
    (void)d;
    if (*n < 1) { *n = 1; return 7; }
    p[0].pid = 1001; p[0].used = 2ULL << 30; p[0].gi = p[0].ci = 0;
    *n = 1;
    return 0;
}
int nvmlDeviceGetGraphicsRunningProcesses_v2(nvdev d, unsigned *n, nv_proc *p)
{
    (void)d;
    if (*n < 2) { *n = 2; return 7; }
    p[0].pid = 1001; p[0].used = 2ULL << 30;   /* the same process: listed once */
    p[1].pid = 1002; p[1].used = 512ULL << 20;
    *n = 2;
    return 0;
}

/* ------------------------------------------------------------------ the calls of SRS's GPU service (3.0) */
int nvmlDeviceGetPciInfo_v3(nvdev d, nv_pci *p)
{
    int rc;
    unsigned dom = 0, bus = 0, dev = 0, fn = 0;
    pick(d);
    pthread_mutex_lock(&mu);
    rc = gate("pci_info");
    if (!rc) {
        memset(p, 0, sizeof *p);
        sscanf(S.pci, "%x:%x:%x.%x", &dom, &bus, &dev, &fn);
        snprintf(p->busId, sizeof p->busId, "%08X:%02X:%02X.%X", dom, bus, dev, fn);
        snprintf(p->busIdLegacy, sizeof p->busIdLegacy, "%04X:%02X:%02X.%X", dom, bus, dev, fn);
        p->domain = dom; p->bus = bus; p->device = dev;
        p->pciDeviceId = S.devid;
        p->pciSubSystemId = S.subsys;
    }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceGetPciInfo_v3 -> %d", rc);
    return rc;
}
int nvmlDeviceGetClockOffsets(nvdev d, nv_off *o)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    if (o->version != (24u | (1u << 24))) rc = 25;   /* NVML_ERROR_ARGUMENT_VERSION_MISMATCH */
    else if (o->pstate != 0 || (o->type != 0 && o->type != 2)) rc = 2;
    else if ((rc = gate("get_offsets")) == 0) {
        o->off = o->type == 0 ? S.core_off : S.mem_off;
        o->min = o->type == 0 ? S.core_min : S.mem_min;
        o->max = o->type == 0 ? S.core_max : S.mem_max;
    }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceGetClockOffsets type %d pstate %d -> %d", o->type, o->pstate, rc);
    return rc;
}
int nvmlDeviceSetClockOffsets(nvdev d, nv_off *o)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    load();
    if (o->version != (24u | (1u << 24))) rc = 25;
    else if (o->pstate != 0 || (o->type != 0 && o->type != 2)) rc = 2;
    else if ((rc = gate(o->type == 0 ? "set_core" : "set_mem")) == 0) {
        int lo = o->type == 0 ? S.core_min : S.mem_min, hi = o->type == 0 ? S.core_max : S.mem_max;
        if (o->off < lo || o->off > hi) rc = 2;   /* NVML_ERROR_INVALID_ARGUMENT */
        else {
            S.changes++;
            if (!listed(S.ignore, o->type == 0 ? "set_core" : "set_mem")) {
                if (o->type == 0) S.core_off = o->off + (o->off ? S.nudge_core : 0);
                else S.mem_off = o->off;
            }
            if (applied_fail(o->type == 0 ? "set_core" : "set_mem")) rc = S.refuse_code;
            save();
        }
    }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceSetClockOffsets type %d pstate %d offset %d -> %d", o->type, o->pstate, o->off, rc);
    return rc;
}
int nvmlDeviceGetPowerManagementLimit(nvdev d, unsigned *v)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    if (!(rc = gate("get_power"))) *v = S.power_mw;
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceGetPowerManagementLimit -> %d", rc);
    return rc;
}
int nvmlDeviceSetPowerManagementLimit(nvdev d, unsigned mw)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    load();
    if ((rc = gate("set_power")) == 0) {
        if (mw < S.power_min_mw || mw > S.power_max_mw) rc = 2;
        else {
            S.changes++;
            if (!listed(S.ignore, "set_power")) S.power_mw = mw;
            if (applied_fail("set_power")) rc = S.refuse_code;
            save();
        }
    }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceSetPowerManagementLimit %u -> %d", mw, rc);
    return rc;
}
int nvmlDeviceGetSupportedMemoryClocks(nvdev d, unsigned *n, unsigned *c)
{
    pick(d);
    if (*n < 1) { *n = 1; return 7; }
    c[0] = 10501;
    *n = 1;
    slog("nvmlDeviceGetSupportedMemoryClocks -> 0");
    return 0;
}
int nvmlDeviceGetSupportedGraphicsClocks(nvdev d, unsigned mem, unsigned *n, unsigned *c)
{
    int i;
    pick(d);
    if (mem != 10501) return 2;
    if (*n < (unsigned)S.nclocks) { *n = (unsigned)S.nclocks; return 7; }
    for (i = 0; i < S.nclocks; i++) c[i] = S.clocks[S.nclocks - 1 - i];   /* NVML lists them highest first */
    *n = (unsigned)S.nclocks;
    slog("nvmlDeviceGetSupportedGraphicsClocks -> 0");
    return 0;
}
int nvmlDeviceSetGpuLockedClocks(nvdev d, unsigned lo, unsigned hi)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    load();
    if ((rc = gate("lock")) == 0) {
        if (lo > hi || hi > (unsigned)S.max_graphics) rc = 2;
        else { S.changes++; S.lock_min = (int)lo; S.lock_max = (int)hi; save(); }
    }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceSetGpuLockedClocks %u %u -> %d", lo, hi, rc);
    return rc;
}
int nvmlDeviceResetGpuLockedClocks(nvdev d)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    load();
    if ((rc = gate("unlock")) == 0) { S.changes++; S.lock_min = S.lock_max = -1; save(); }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceResetGpuLockedClocks -> %d", rc);
    return rc;
}
int nvmlDeviceResetMemoryLockedClocks(nvdev d)
{
    int rc;
    pick(d);
    pthread_mutex_lock(&mu);
    load();
    if ((rc = gate("unlock_mem")) == 0) { S.changes++; S.mem_locked = 0; save(); }
    pthread_mutex_unlock(&mu);
    slog("nvmlDeviceResetMemoryLockedClocks -> %d", rc);
    return rc;
}

/* ------------------------------------------------------------------ NVAPI (libnvidia-api.so.1), the curve: READ only */
typedef struct { unsigned freq_khz, voltage_uv; unsigned char rsvd[32]; } vf_tuple;
typedef struct { unsigned type, freq_khz, voltage_uv; vf_tuple base, offset; unsigned char rsvd[256]; } vf_status_pt;
typedef struct { unsigned version, mask[8]; unsigned char base_supported, rsvd[64]; vf_status_pt pts[255]; } vf_status;
typedef struct { unsigned type; unsigned char voltage_based, rsvd[16]; } vf_info_pt;
typedef struct { unsigned version, mask[8]; unsigned char rsvd[32]; vf_info_pt pts[255]; } vf_info;
typedef struct { unsigned type; unsigned char rsvd[16]; int freq_offset_khz; unsigned char rsvd2[12]; } vf_ctl_pt;
typedef struct { unsigned version, mask[8]; unsigned char rsvd[32]; vf_ctl_pt pts[255]; } vf_ctl;
_Static_assert(sizeof(vf_status) == 88844, "ClockClientClkVfPointsStatusV3");
_Static_assert(sizeof(vf_info) == 6188, "ClockClientClkVfPointsInfoV1");
_Static_assert(sizeof(vf_ctl) == 9248, "ClockClientClkVfPointsControlV1");

static char nvgpu[2];
static void pickg(void *h) { S_ = h == (void *)&nvgpu[1] && C[1].present ? &C[1] : &C[0]; }
static int napi_init(void) { pthread_mutex_lock(&mu); load(); pthread_mutex_unlock(&mu); slog("NvAPI_Initialize -> 0"); return 0; }
static int napi_unload(void) { slog("NvAPI_Unload -> 0"); return 0; }
static int napi_err(int st, char *b) { snprintf(b, 64, "stub status %d", st); return 0; }
static int napi_enum(void **h, unsigned *n) { h[0] = &nvgpu[0]; *n = 1; if (C[1].present) { h[1] = &nvgpu[1]; *n = 2; } slog("NvAPI_EnumPhysicalGPUs -> 0"); return 0; }
static int napi_bus(void *h, unsigned *bus)
{
    unsigned dom = 0, b = 0;
    pickg(h);
    sscanf(S.pci, "%x:%x", &dom, &b);
    *bus = b;
    return 0;
}
static int pt_mhz(int i) { return 900 + 150 * i; }
static int pt_mv(int i) { return 700 + 30 * i; }
static void mask_set(unsigned *m) { int i; memset(m, 0, 32); for (i = 0; i < S.curve_points; i++) m[i / 32] |= 1u << (i % 32); }
static int napi_info(void *h, vf_info *v)
{
    int i;
    pickg(h);
    if (v->version != ((unsigned)sizeof *v | (1u << 16))) { slog("NVAPI vf_info bad version 0x%x", v->version); return -9; }
    mask_set(v->mask);
    for (i = 0; i < S.curve_points; i++) { v->pts[i].type = 0; v->pts[i].voltage_based = 1; }
    slog("NvAPI vf_info -> 0");
    return 0;
}
static int point_offset_khz(int i) { return (S.core_off + (!strcmp(S.curve, "shaped") && i == S.curve_points / 2 ? 45 : 0)) * 1000; }
static int napi_status(void *h, vf_status *v)
{
    int i;
    pickg(h);
    if (v->version != ((unsigned)sizeof *v | (3u << 16))) { slog("NVAPI vf_status bad version 0x%x", v->version); return -9; }
    for (i = 0; i < S.curve_points; i++) {
        v->pts[i].base.freq_khz = (unsigned)pt_mhz(i) * 1000u;
        v->pts[i].base.voltage_uv = (unsigned)pt_mv(i) * 1000u;
        v->pts[i].freq_khz = (unsigned)(pt_mhz(i) * 1000 + point_offset_khz(i));
        v->pts[i].voltage_uv = (unsigned)pt_mv(i) * 1000u;
    }
    slog("NvAPI vf_status -> 0");
    return 0;
}
static int napi_ctl_get(void *h, vf_ctl *v)
{
    int i;
    pickg(h);
    if (v->version != ((unsigned)sizeof *v | (1u << 16))) { slog("NVAPI vf_control bad version 0x%x", v->version); return -9; }
    for (i = 0; i < S.curve_points; i++) v->pts[i].freq_offset_khz = point_offset_khz(i) - S.core_off * 1000;
    slog("NvAPI vf_control_get -> 0");
    return 0;
}
void *nvapi_QueryInterface(unsigned id)
{
    int none;
    pthread_mutex_lock(&mu);
    load();
    none = !strcmp(S.curve, "none");
    pthread_mutex_unlock(&mu);
    switch (id) {
    case 0x0150E828u: return (void *)napi_init;
    case 0xD22BDD7Eu: return (void *)napi_unload;
    case 0x6C2D048Cu: return (void *)napi_err;
    case 0xE5AC921Fu: return (void *)napi_enum;
    case 0x1BE0B8E5u: return (void *)napi_bus;
    case 0x507B4B59u: if (!none) return (void *)napi_info; break;
    case 0x21537AD4u: if (!none) return (void *)napi_status; break;
    case 0x23F1B133u: if (!none) return (void *)napi_ctl_get; break;
    default: break;
    }
    slog("NVAPI-UNKNOWN 0x%08x", id);
    return NULL;
}
