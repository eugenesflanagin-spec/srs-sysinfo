/* burner_nvml.c - srs-burnerd's NVML and NVAPI calls for an NVIDIA card (see burner_nvml.h). UNTESTED ON REAL HARDWARE.
 *
 * Based on Tux Burner's service (tux-burnerd: gpu/backend.rs and gpu/nvapi.rs; Copyright (C) 2026 Eugene Flanagin, a
 * fork of PenguinBurner by jpietek; both GPL-3.0-or-later), facts only: which NVML calls read and change an NVIDIA card's
 * clock offsets (P-state 0), clock lock and power limit; the NVAPI interface ids and struct sizes of the curve READ calls;
 * matching the NVAPI card by its PCI bus number. Written anew in C for SRS. Changes from it: NVML loaded at run time by
 * SRS's own prototypes (no Rust wrapper), only for a card the service found itself; the card opened by PCI address (not
 * an index) and its PCI ids compared with the kernel's; the UUID checked before every write and never shown; the curve
 * WRITE interface is never resolved; an NVAPI card is never chosen by index when its bus number does not match.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner_nvml.h"

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <link.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* the sonames loaded in the release build (a test link may name its own, never a system library: tests/nvml-release-test.sh) */
#ifndef BN_NVML_SONAME
#define BN_NVML_SONAME "libnvidia-ml.so.1"
#endif
#ifndef BN_NVAPI_SONAME
#define BN_NVAPI_SONAME "libnvidia-api.so.1"
#endif
#define BN_RETRY_MS 5000            /* NVML that could not be loaded or started is tried again only after this long */
#define BN_MAX_W 99999              /* a power value above this many watts is not believed (a hostile or broken library) */
#define BN_MAX_MHZ 100000           /* nor a clock above this many MHz */

typedef void *nvdev_t;
/* nvmlPciInfo_t (nvml.h, v3) */
typedef struct { char busIdLegacy[16]; unsigned domain, bus, device, pciDeviceId, pciSubSystemId; char busId[32]; } nv_pci_t;
/* nvmlClockOffset_v1_t (nvml.h): version, type (nvmlClockType_t), pstate (nvmlPstates_t), the offset and its range */
typedef struct { unsigned version; int type, pstate, off, min, max; } nv_off_t;
_Static_assert(sizeof(nv_pci_t) == 68, "nvmlPciInfo_t");
_Static_assert(sizeof(nv_off_t) == 24, "nvmlClockOffset_v1_t");
#define NV_OFF_VERSION ((unsigned)sizeof(nv_off_t) | (1u << 24))   /* NVML_STRUCT_VERSION(ClockOffset, 1) */
enum { NVC_GRAPHICS = 0, NVC_MEM = 2 };                             /* nvmlClockType_t */
enum { NVE_GPU_IS_LOST = 15, NVE_RESET_REQUIRED = 16 };

static struct {
    int test, tried, ok;
    long long fail_ms;              /* when loading or starting NVML last failed (monotonic ms), 0 = never */
    char nvml_lib[256], nvapi_lib[256], why[300];
    char root[200];                 /* in front of /sys/module/nvidia/version ("" = the real system) */
    long owner;                     /* who must own the library file and its folder (root; a test: its own user) */
    void *h;
    int (*init)(void), (*shutdown)(void), (*drvver)(char *, unsigned);
    const char *(*errstr)(int);
    int (*by_pci)(const char *, nvdev_t *);
    int (*pci_info)(nvdev_t, nv_pci_t *);
    int (*uuid)(nvdev_t, char *, unsigned);
    int (*name)(nvdev_t, char *, unsigned);
    int (*get_off)(nvdev_t, nv_off_t *), (*set_off)(nvdev_t, nv_off_t *);
    int (*get_pl)(nvdev_t, unsigned *), (*pl_range)(nvdev_t, unsigned *, unsigned *), (*pl_default)(nvdev_t, unsigned *);
    int (*set_pl)(nvdev_t, unsigned);
    int (*mem_clocks)(nvdev_t, unsigned *, unsigned *), (*gfx_clocks)(nvdev_t, unsigned, unsigned *, unsigned *);
    int (*max_clock)(nvdev_t, int, unsigned *), (*clock)(nvdev_t, int, unsigned *);
    int (*lock)(nvdev_t, unsigned, unsigned), (*unlock)(nvdev_t), (*unlock_mem)(nvdev_t);
    int (*temp)(nvdev_t, int, unsigned *), (*usage)(nvdev_t, unsigned *), (*reasons)(nvdev_t, unsigned long long *);
} N;
static pthread_mutex_t nlk = PTHREAD_MUTEX_INITIALIZER;
/* 3.0 phase 11 triple check: a library that failed a TRUST check (not root's alone, not NVIDIA's own, lacking calls) is
   not loaded again until the service starts again - its start-up code would otherwise run as root every 5 s */
static int distrusted;

void (*bn_lost)(const char *pci, const char *what);

void bn_set_env(const char *root, long owner_uid)
{
    pthread_mutex_lock(&nlk);
    snprintf(N.root, sizeof N.root, "%s", root ? root : "");
    N.owner = owner_uid;
    pthread_mutex_unlock(&nlk);
}

void bn_configure(int test_build, const char *nvml_lib, const char *nvapi_lib)
{
    pthread_mutex_lock(&nlk);
    N.test = test_build;
    N.fail_ms = 0;
    distrusted = 0;
    N.nvml_lib[0] = N.nvapi_lib[0] = 0;
    if (nvml_lib && nvml_lib[0] == '/' && strlen(nvml_lib) < sizeof N.nvml_lib) snprintf(N.nvml_lib, sizeof N.nvml_lib, "%s", nvml_lib);
    if (nvapi_lib && nvapi_lib[0] == '/' && strlen(nvapi_lib) < sizeof N.nvapi_lib) snprintf(N.nvapi_lib, sizeof N.nvapi_lib, "%s", nvapi_lib);
    pthread_mutex_unlock(&nlk);
}

static const char *estr(int rc)
{
    const char *s = N.errstr ? N.errstr(rc) : NULL;
    return s && *s ? s : "error";
}

static long long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000LL + t.tv_nsec / 1000000L;
}

/* 3.0 phase 11 triple check: is the library at handle h a file only its owner (root) may change, in a folder only root may
   change? (dlinfo: the file the loader really took, symbolic links resolved). 0 = yes; else why. NOTE: this and the driver
   version check below run AFTER dlopen, so the library's own start-up code has already run by then; what keeps another
   program's library out is that only root controls the service's library search path (no RPATH, no LD_LIBRARY_PATH in
   the unit) and that NVML is loaded only for a card the service found itself with vendor 0x10de and the driver nvidia */
static int lib_trusted(void *h, const char *what, long owner, char *why, size_t n)
{
    struct link_map *lm = NULL;
    char rp[PATH_MAX], dir[PATH_MAX], *sl;
    struct stat st, ds;
    if (dlinfo(h, RTLD_DI_LINKMAP, &lm) || !lm || !lm->l_name || !lm->l_name[0] || !realpath(lm->l_name, rp)) {
        snprintf(why, n, "SRS cannot tell which file %s was loaded from, so it does not use it", what);
        return -1;
    }
    snprintf(dir, sizeof dir, "%s", rp);
    if ((sl = strrchr(dir, '/'))) { if (sl == dir) sl[1] = 0; else *sl = 0; }
    if (stat(rp, &st) || !S_ISREG(st.st_mode) || (long)st.st_uid != owner || (st.st_mode & 022) || stat(dir, &ds) || (long)ds.st_uid != owner ||
        ((ds.st_mode & 022) && !(ds.st_mode & S_ISVTX))) {
        snprintf(why, n, "the %s that was found (%.120s) is not a file that only root may change, in a folder only root may change, so SRS does not "
                 "use it", what, rp);
        return -1;
    }
    return 0;
}

/* (nlk held) NVML as it was before loading: nothing kept, the library closed again */
static void nvml_drop(void)
{
    void *h = N.h;
    int test = N.test;
    long long fail = N.fail_ms;
    char why[300], root[200], a[256], b[256];
    long owner = N.owner;
    memcpy(why, N.why, sizeof why); memcpy(root, N.root, sizeof root); memcpy(a, N.nvml_lib, sizeof a); memcpy(b, N.nvapi_lib, sizeof b);
    memset(&N, 0, sizeof N);
    N.test = test; N.fail_ms = fail; N.owner = owner;
    memcpy(N.why, why, sizeof why); memcpy(N.root, root, sizeof root); memcpy(N.nvml_lib, a, sizeof a); memcpy(N.nvapi_lib, b, sizeof b);
    if (h) dlclose(h);
}

/* (nlk held) NVML loaded, checked and started. 1 = usable. A failure is kept for BN_RETRY_MS (3.0 phase 11 triple check:
   not loaded and started again for every question - NVML may try to load the driver's module each time) */
static int nvml_up(void)
{
    const char *lib;
    char drv[96] = "", kmod[96] = "", p[300], why[300] = "";
    FILE *f;
    int rc;
    if (N.ok) return 1;
    if (N.test && !N.nvml_lib[0]) { snprintf(N.why, sizeof N.why, "the test build loads only a stand-in NVML, and none was named"); return 0; }
    if (distrusted) return 0;   /* (N.why still says why; a restart of the service tries again) */
    if (N.fail_ms && mono_ms() - N.fail_ms < BN_RETRY_MS) return 0;   /* (N.why still says why) */
    lib = N.test ? N.nvml_lib : BN_NVML_SONAME;
#define FAIL(...) do { snprintf(why, sizeof why, __VA_ARGS__); goto fail; } while (0)
    if (!(N.h = dlopen(lib, RTLD_NOW | RTLD_LOCAL)))
        FAIL("NVIDIA's management library (libnvidia-ml.so.1, part of the NVIDIA driver) is not installed or could not be loaded");
    if (lib_trusted(N.h, "NVIDIA management library (NVML)", N.owner, why, sizeof why)) { distrusted = 1; goto fail; }
#define SYM(f, s) (*(void **)&N.f = dlsym(N.h, s))
    SYM(init, "nvmlInit_v2"); SYM(shutdown, "nvmlShutdown"); SYM(drvver, "nvmlSystemGetDriverVersion"); SYM(errstr, "nvmlErrorString");
    SYM(by_pci, "nvmlDeviceGetHandleByPciBusId_v2");
    SYM(pci_info, "nvmlDeviceGetPciInfo_v3"); SYM(uuid, "nvmlDeviceGetUUID"); SYM(name, "nvmlDeviceGetName");
    SYM(get_off, "nvmlDeviceGetClockOffsets"); SYM(set_off, "nvmlDeviceSetClockOffsets");
    SYM(get_pl, "nvmlDeviceGetPowerManagementLimit"); SYM(pl_range, "nvmlDeviceGetPowerManagementLimitConstraints");
    SYM(pl_default, "nvmlDeviceGetPowerManagementDefaultLimit"); SYM(set_pl, "nvmlDeviceSetPowerManagementLimit");
    SYM(mem_clocks, "nvmlDeviceGetSupportedMemoryClocks"); SYM(gfx_clocks, "nvmlDeviceGetSupportedGraphicsClocks");
    SYM(max_clock, "nvmlDeviceGetMaxClockInfo"); SYM(clock, "nvmlDeviceGetClockInfo");
    SYM(lock, "nvmlDeviceSetGpuLockedClocks"); SYM(unlock, "nvmlDeviceResetGpuLockedClocks"); SYM(unlock_mem, "nvmlDeviceResetMemoryLockedClocks");
    SYM(temp, "nvmlDeviceGetTemperature"); SYM(usage, "nvmlDeviceGetPowerUsage");
    if (!SYM(reasons, "nvmlDeviceGetCurrentClocksEventReasons")) SYM(reasons, "nvmlDeviceGetCurrentClocksThrottleReasons");
#undef SYM
    if (!N.init || !N.by_pci || !N.pci_info || !N.uuid || !N.drvver) distrusted = 1;
    if (distrusted)
        FAIL("the NVML library found lacks calls SRS needs (it may be very old, or not NVIDIA's own)");
    if ((rc = N.init()))
        FAIL("NVML did not start (NVML error %d: %s). Inside SRS's GPU service this usually means its unit does not give it the NVIDIA device "
             "files: run its set-up again on this PC (see man 8 srs-burnerd, NVIDIA)", rc, estr(rc));
    /* 3.0 phase 11 triple check: the NVML that answers must be the loaded NVIDIA driver's own - its driver version is the
       nvidia kernel module's (/sys/module/nvidia/version). Another program's libnvidia-ml.so.1 (ZLUDA's, a CUDA "compat"
       copy) or a driver updated without a restart is refused */
    snprintf(p, sizeof p, "%s/sys/module/nvidia/version", N.root);
    if ((f = fopen(p, "re"))) { if (!fgets(kmod, sizeof kmod, f)) kmod[0] = 0; fclose(f); }
    kmod[strcspn(kmod, " \t\r\n")] = 0;
    if ((rc = N.drvver(drv, sizeof drv))) drv[0] = 0;
    drv[sizeof drv - 1] = 0;
    drv[strcspn(drv, " \t\r\n")] = 0;
    if (!kmod[0]) {
        if (N.shutdown) N.shutdown();
        FAIL("the NVIDIA kernel module's version cannot be read (/sys/module/nvidia/version), so SRS cannot check that this NVML belongs to the "
             "loaded NVIDIA driver, and does not use it");
    }
    if (!drv[0] || strcmp(drv, kmod)) {
        if (N.shutdown) N.shutdown();
        distrusted = 1;
        FAIL("the NVML library found says driver version %.20s, but the loaded NVIDIA kernel module is %.20s: it is not this driver's own NVML (or "
             "the driver was updated without a restart of the PC), so SRS does not use it", drv[0] ? drv : "(none)", kmod);
    }
#undef FAIL
    N.ok = 1;
    N.fail_ms = 0;
    N.why[0] = 0;
    return 1;
fail:
    snprintf(N.why, sizeof N.why, "%s", why);
    N.fail_ms = mono_ms();
    if (!N.fail_ms) N.fail_ms = 1;
    nvml_drop();
    return 0;
}

/* milliwatts -> whole watts: how -1 up, 1 down (3.0 phase 11 triple check: in 64 bits, so a value near 2^32 cannot wrap
   round to 0 W; below 1 W or above BN_MAX_W watts = BC_NONE, not believed) */
static int u2w(unsigned mw, int how)
{
    unsigned long long w = how < 0 ? ((unsigned long long)mw + 999ULL) / 1000ULL : (unsigned long long)mw / 1000ULL;
    return w < 1 || w > BN_MAX_W ? BC_NONE : (int)w;
}

static int lost_rc(int rc) { return rc == NVE_GPU_IS_LOST || rc == NVE_RESET_REQUIRED; }

struct bn_dev {
    nvdev_t h;
    char pci[16], uuid[96];
    unsigned vid, did, svid, sdid;
};

/* (nlk held) the handle of the card at pci whose NVML PCI ids are these. 0 = found; else why */
static int find(const char *pci, unsigned vid, unsigned did, unsigned svid, unsigned sdid, nvdev_t *h, char *uuid, size_t un, int *lost,
                const char **code, char *why, size_t n)
{
    nv_pci_t pi;
    int rc;
    *lost = 0;
    *code = "nvml-unavailable";
    if ((rc = N.by_pci(pci, h))) {
        *lost = lost_rc(rc);
        snprintf(why, n, "NVML does not know the card at PCI %s (NVML error %d: %s)", pci, rc, estr(rc));
        return -1;
    }
    memset(&pi, 0, sizeof pi);
    if ((rc = N.pci_info(*h, &pi))) {
        *lost = lost_rc(rc);
        snprintf(why, n, "NVML cannot tell which card answers at PCI %s (NVML error %d: %s)", pci, rc, estr(rc));
        return -1;
    }
    if ((pi.pciDeviceId & 0xffff) != vid || (pi.pciDeviceId >> 16) != did || (pi.pciSubSystemId & 0xffff) != svid || (pi.pciSubSystemId >> 16) != sdid) {
        *code = "wrong-card";
        snprintf(why, n, "NVML names another card at PCI %s than the kernel does (NVML: %04x:%04x subsystem %04x:%04x; the kernel: %04x:%04x "
                 "subsystem %04x:%04x), so SRS changes nothing on it", pci, pi.pciDeviceId & 0xffff, pi.pciDeviceId >> 16, pi.pciSubSystemId & 0xffff,
                 pi.pciSubSystemId >> 16, vid, did, svid, sdid);
        return -1;
    }
    uuid[0] = 0;
    rc = N.uuid(*h, uuid, (unsigned)un);
    if (un) uuid[un - 1] = 0;   /* (a library that fills the whole buffer: never read past it) */
    if (rc || !uuid[0]) {
        *lost = lost_rc(rc);
        snprintf(why, n, "NVML gives no identity (UUID) for the card at PCI %s, so SRS cannot check it before a change", pci);
        return -1;
    }
    return 0;
}

/* (nlk held) c's values through handle h. 3.0 phase 11 triple check: a value that cannot be true is not believed (a
   range whose ends are BC_NONE, a clock of 0 or above BN_MAX_MHZ, a power value below 1 W or above BN_MAX_W - also a
   library that answers watts instead of milliwatts gives no power range at all). Whole watts: the current limit, the
   highest and the default rounded DOWN, the lowest UP; the exact default (mW) is kept in nv_default_mw */
static void read_values(nvdev_t h, bc_card *c)
{
    nv_off_t o;
    unsigned u, a, b, mem[32], gfx[512], nm = 32;
    unsigned long long r;
    int lo = BC_NONE, hi = BC_NONE;
    if (N.name && !N.name(h, c->nv_name, sizeof c->nv_name)) c->nv_name[sizeof c->nv_name - 1] = 0; else c->nv_name[0] = 0;
    if (N.get_off) {
        memset(&o, 0, sizeof o); o.version = NV_OFF_VERSION; o.type = NVC_GRAPHICS; o.pstate = 0;
        if (!N.get_off(h, &o) && o.min <= o.max && o.min != BC_NONE && o.off != BC_NONE) { c->nv_core_off = o.off; c->nv_r_core[0] = o.min; c->nv_r_core[1] = o.max; }
        memset(&o, 0, sizeof o); o.version = NV_OFF_VERSION; o.type = NVC_MEM; o.pstate = 0;
        if (!N.get_off(h, &o) && o.min <= o.max && o.min != BC_NONE && o.off != BC_NONE) { c->nv_mem_off = o.off; c->nv_r_mem[0] = o.min; c->nv_r_mem[1] = o.max; }
    }
    /* the power limit: the MANAGEMENT limit (what was set; the enforced one can be lowered by other limiters) */
    if (N.get_pl && !N.get_pl(h, &u) && u2w(u, 1) != BC_NONE) { c->cap_w = u2w(u, 1); c->cap_uw = (long long)u * 1000LL; }
    if (N.pl_range && !N.pl_range(h, &a, &b) && a <= b && u2w(a, -1) != BC_NONE && u2w(b, 1) != BC_NONE && u2w(a, -1) <= u2w(b, 1)) {
        c->cap_min_w = u2w(a, -1);
        c->cap_max_w = u2w(b, 1);
    }
    if (N.pl_default && !N.pl_default(h, &u) && u2w(u, 1) != BC_NONE) { c->cap_default_w = u2w(u, 1); c->nv_default_mw = u; }
    /* the supported graphics clocks (for every memory clock): a lock stays inside them */
    if (N.mem_clocks && N.gfx_clocks && !N.mem_clocks(h, &nm, mem)) {
        unsigned i, j;
        for (i = 0; i < nm && i < 32; i++) {
            unsigned ng = 512;
            if (N.gfx_clocks(h, mem[i], &ng, gfx)) continue;
            for (j = 0; j < ng && j < 512; j++) {
                if (!gfx[j] || gfx[j] > BN_MAX_MHZ) continue;
                if (lo == BC_NONE || (int)gfx[j] < lo) lo = (int)gfx[j];
                if (hi == BC_NONE || (int)gfx[j] > hi) hi = (int)gfx[j];
            }
        }
    }
    if (N.max_clock && !N.max_clock(h, NVC_GRAPHICS, &u) && u && u <= BN_MAX_MHZ && hi != BC_NONE && (int)u < hi) hi = (int)u;   /* never above NVML's own top */
    if (lo != BC_NONE && hi != BC_NONE && lo <= hi) { c->nv_clk_min = lo; c->nv_clk_max = hi; }
    /* live */
    if (N.temp && !N.temp(h, 0, &u)) c->edge_c = u;
    if (N.usage && !N.usage(h, &u)) c->power_w = u / 1000.0;
    if (N.clock && !N.clock(h, NVC_GRAPHICS, &u)) c->clock_mhz = u;
    if (N.reasons && !N.reasons(h, &r)) c->nv_reasons = r;
}

void bn_fill(bc_card *c)
{
    nvdev_t h;
    char uuid[96];
    const char *code;
    int lost = 0;
    pthread_mutex_lock(&nlk);
    if (!nvml_up()) {
        c->nv = -1;
        snprintf(c->nv_why, sizeof c->nv_why, "%s", N.why);
        pthread_mutex_unlock(&nlk);
        return;
    }
    if (find(c->pci, c->vendor_id, c->device_id, c->sub_vendor, c->sub_device, &h, uuid, sizeof uuid, &lost, &code, c->nv_why, sizeof c->nv_why)) {
        c->nv = -1;
        pthread_mutex_unlock(&nlk);
        if (lost && bn_lost) bn_lost(c->pci, "NVML: the card was lost or needs a reset");
        return;
    }
    read_values(h, c);
    c->nv = 1;
    explicit_bzero(uuid, sizeof uuid);
    pthread_mutex_unlock(&nlk);
}

int bn_open(const bc_card *c, bn_dev **d, const char **code, char *why, size_t n)
{
    bn_dev *x;
    int lost = 0;
    *d = NULL;
    *code = "nvml-unavailable";
    if (!(x = calloc(1, sizeof *x))) { snprintf(why, n, "out of memory"); return -1; }
    pthread_mutex_lock(&nlk);
    if (!nvml_up()) { snprintf(why, n, "%s", N.why); pthread_mutex_unlock(&nlk); free(x); return -1; }
    if (find(c->pci, c->vendor_id, c->device_id, c->sub_vendor, c->sub_device, &x->h, x->uuid, sizeof x->uuid, &lost, code, why, n)) {
        pthread_mutex_unlock(&nlk);
        if (lost && bn_lost) bn_lost(c->pci, "NVML: the card was lost or needs a reset");
        free(x);
        return -1;
    }
    pthread_mutex_unlock(&nlk);
    snprintf(x->pci, sizeof x->pci, "%s", c->pci);
    x->vid = c->vendor_id; x->did = c->device_id; x->svid = c->sub_vendor; x->sdid = c->sub_device;
    *d = x;
    return 0;
}

int bn_same(bn_dev *d, int *lostp, char *why, size_t n)
{
    nvdev_t h;
    char uuid[96];
    const char *code;
    int lost = 0, same;
    pthread_mutex_lock(&nlk);
    same = N.ok && !find(d->pci, d->vid, d->did, d->svid, d->sdid, &h, uuid, sizeof uuid, &lost, &code, why, n);
    *lostp = lost;
    if (same && (h != d->h || strcmp(uuid, d->uuid))) {
        same = 0;
        snprintf(why, n, "NVML now answers for another card at PCI %s than when this change began", d->pci);   /* (never the UUID itself) */
    }
    explicit_bzero(uuid, sizeof uuid);
    pthread_mutex_unlock(&nlk);
    if (lost && bn_lost) bn_lost(d->pci, "NVML: the card was lost or needs a reset");
    return same;
}

int bn_do(bn_dev *d, const bn_op *op, int *lost, char *err, size_t n)
{
    nv_off_t o;
    int rc = 0;
    *lost = 0;
    if (n) err[0] = 0;
    pthread_mutex_lock(&nlk);
    switch (op->op) {
    case BN_OP_MEM: case BN_OP_CORE:
        if (!N.set_off) { rc = -1; break; }
        memset(&o, 0, sizeof o);
        o.version = NV_OFF_VERSION;
        o.type = op->op == BN_OP_MEM ? NVC_MEM : NVC_GRAPHICS;
        o.pstate = 0;
        o.off = op->a;
        rc = N.set_off(d->h, &o);
        break;
    case BN_OP_LOCK: rc = N.lock ? N.lock(d->h, (unsigned)op->a, (unsigned)op->b) : -1; break;
    case BN_OP_UNLOCK: rc = N.unlock ? N.unlock(d->h) : -1; break;
    case BN_OP_UNLOCK_MEM: rc = N.unlock_mem ? N.unlock_mem(d->h) : -1; break;
    case BN_OP_POWER:   /* b = the exact milliwatts (NVML's own default, for "back to factory"), else a whole watts */
        if (!N.set_pl) rc = -1;
        else if (op->b > 0 && op->b <= BN_MAX_W * 1000) rc = N.set_pl(d->h, (unsigned)op->b);
        else if (op->a > 0 && op->a <= BN_MAX_W) rc = N.set_pl(d->h, (unsigned)op->a * 1000u);
        else rc = -2;
        break;
    default: rc = -1; break;
    }
    if (rc == -1) snprintf(err, n, "this NVML has no call for it");
    else if (rc == -2) snprintf(err, n, "not written: %d W is not a power limit SRS writes", op->a);
    else if (rc) snprintf(err, n, "NVML error %d: %s%s", rc, estr(rc), rc == 4 ? " (no permission: see man 8 srs-burnerd, NVIDIA)" : "");
    pthread_mutex_unlock(&nlk);
    if (rc == -2) rc = -1;
    if (rc > 0 && lost_rc(rc)) {
        *lost = 1;
        if (bn_lost) bn_lost(d->pci, "NVML: the card was lost or needs a reset");
    }
    return rc;
}

int bn_reread(bn_dev *d, bc_card *c)
{
    pthread_mutex_lock(&nlk);
    if (!N.ok) { pthread_mutex_unlock(&nlk); return -1; }
    bc_nv_clear(c);
    c->cap_w = c->cap_min_w = c->cap_max_w = c->cap_default_w = BC_NONE;
    c->cap_uw = -1;
    read_values(d->h, c);
    c->nv = 1;
    pthread_mutex_unlock(&nlk);
    return 0;
}

int bn_default_mw(bn_dev *d, long long *mw)
{
    unsigned u = 0;
    int rc = -1;
    pthread_mutex_lock(&nlk);
    if (N.ok && N.pl_default && !N.pl_default(d->h, &u) && u2w(u, 1) != BC_NONE) { *mw = u; rc = 0; }
    pthread_mutex_unlock(&nlk);
    return rc;
}

void bn_close(bn_dev *d)
{
    if (!d) return;
    explicit_bzero(d, sizeof *d);   /* (the UUID: never left in freed memory) */
    free(d);
}

/* ------------------------------------------------------------------ the curve (NVAPI, read only) */
/* interface ids (Tux Burner, gpu/nvapi.rs). The curve's SET id is deliberately not here */
#define Q_INITIALIZE 0x0150E828u
#define Q_UNLOAD 0xD22BDD7Eu
#define Q_ENUM_PHYSICAL_GPUS 0xE5AC921Fu
#define Q_GET_BUS_ID 0x1BE0B8E5u
#define Q_GET_VF_INFO 0x507B4B59u
#define Q_GET_VF_STATUS 0x21537AD4u
#define Q_GET_VF_CONTROL 0x23F1B133u
typedef struct { unsigned freq_khz, voltage_uv; unsigned char rsvd[32]; } vf_tuple;
typedef struct { unsigned type, freq_khz, voltage_uv; vf_tuple base, offset; unsigned char rsvd[256]; } vf_status_pt;
typedef struct { unsigned version, mask[8]; unsigned char base_supported, rsvd[64]; vf_status_pt pts[255]; } vf_status;
typedef struct { unsigned type; unsigned char voltage_based, rsvd[16]; } vf_info_pt;
typedef struct { unsigned version, mask[8]; unsigned char rsvd[32]; vf_info_pt pts[255]; } vf_info;
typedef struct { unsigned type; unsigned char rsvd[16]; int freq_offset_khz; unsigned char rsvd2[12]; } vf_ctl_pt;
typedef struct { unsigned version, mask[8]; unsigned char rsvd[32]; vf_ctl_pt pts[255]; } vf_ctl;
_Static_assert(sizeof(vf_tuple) == 40, "ClockClientClkVfPointTupleV1");
_Static_assert(sizeof(vf_status_pt) == 348, "ClockClientClkVfPointStatusV3");
_Static_assert(sizeof(vf_status) == 88844, "ClockClientClkVfPointsStatusV3");
_Static_assert(sizeof(vf_info) == 6188, "ClockClientClkVfPointsInfoV1");
_Static_assert(sizeof(vf_ctl) == 9248, "ClockClientClkVfPointsControlV1");
#define VF_VERSION(t, v) (((unsigned)sizeof(t) & 0xffffu) | ((unsigned)(v) << 16))

static pthread_mutex_t alk = PTHREAD_MUTEX_INITIALIZER;
static void *api_h;
static int api_distrusted;          /* (alk held) NVAPI failed the trust check: not loaded again until a restart */
static char api_why[300];

int bn_curve(const char *pci, bn_vfpt *pts, int max, int *shaped, char *why, size_t n)
{
    void *(*q)(unsigned);
    int (*init)(void), (*unload)(void), (*en)(void **, unsigned *), (*bus)(void *, unsigned *), (*gi)(void *, vf_info *);
    int (*gs)(void *, vf_status *), (*gc)(void *, vf_ctl *);
    void *gpus[64], *gpu = NULL;
    unsigned cnt = 0, want_bus = 0, dom = 0, k;
    vf_info *vi = NULL;
    vf_status *vs = NULL;
    vf_ctl *vc = NULL;
    int got = -1, rc, first = 1, off0 = 0;
    const char *lib;
    long owner;
    unsigned same_bus = 0;
    *shaped = -1;
    if (sscanf(pci, "%x:%x", &dom, &want_bus) != 2) { snprintf(why, n, "not a PCI address"); return -1; }
    pthread_mutex_lock(&alk);
    pthread_mutex_lock(&nlk);
    lib = N.test ? (N.nvapi_lib[0] ? N.nvapi_lib : NULL) : BN_NVAPI_SONAME;
    owner = N.owner;
    pthread_mutex_unlock(&nlk);
    if (!lib) { snprintf(why, n, "the test build loads only a stand-in NVAPI, and none was named"); goto out; }
    if (api_distrusted) { snprintf(why, n, "%s", api_why); goto out; }   /* (not loaded again until the service starts again) */
    if (!api_h) {
        if (!(api_h = dlopen(lib, RTLD_NOW | RTLD_LOCAL))) {
            snprintf(why, n, "the NVIDIA driver's NVAPI library (libnvidia-api.so.1) is not installed or could not be loaded: the curve cannot be shown");
            goto out;
        }
        if (lib_trusted(api_h, "NVIDIA driver's NVAPI library", owner, why, n)) {   /* (3.0 phase 11 triple check) */
            dlclose(api_h); api_h = NULL; api_distrusted = 1; snprintf(api_why, sizeof api_why, "%s", why); goto out;
        }
    }
    if (!(*(void **)&q = dlsym(api_h, "nvapi_QueryInterface"))) { snprintf(why, n, "libnvidia-api.so.1 offers no nvapi_QueryInterface"); dlclose(api_h); api_h = NULL; goto out; }
    *(void **)&init = q(Q_INITIALIZE); *(void **)&unload = q(Q_UNLOAD); *(void **)&en = q(Q_ENUM_PHYSICAL_GPUS);
    *(void **)&bus = q(Q_GET_BUS_ID); *(void **)&gi = q(Q_GET_VF_INFO); *(void **)&gs = q(Q_GET_VF_STATUS); *(void **)&gc = q(Q_GET_VF_CONTROL);
    if (!init || !unload || !en || !bus || !gi || !gs || !gc) {
        snprintf(why, n, "this NVIDIA driver does not offer the curve calls SRS reads (they are undocumented and may change)");
        goto out;
    }
    if ((rc = init())) { snprintf(why, n, "NVAPI did not start (status %d)", rc); goto out; }
    if ((rc = en(gpus, &cnt)) || !cnt) { snprintf(why, n, "NVAPI lists no card (status %d)", rc); goto done; }
    /* by PCI bus number - never "the first card". NVAPI gives no PCI domain, so two cards on the same bus number in two
       domains cannot be told apart: then no curve is shown (3.0 phase 11 triple check; the service also refuses when its
       own card list has another NVIDIA card on that bus number in another domain, burnerd_nvidia.c) */
    for (k = 0; k < cnt && k < 64; k++) {
        unsigned b = 0;
        if (!bus(gpus[k], &b) && b == want_bus) { if (!gpu) gpu = gpus[k]; same_bus++; }
    }
    if (!gpu) { snprintf(why, n, "NVAPI does not list a card on PCI bus %02x", want_bus); goto done; }
    if (same_bus > 1) {
        snprintf(why, n, "NVAPI lists %u cards on PCI bus %02x (in different PCI domains) and does not say which is which, so SRS shows no curve", same_bus, want_bus);
        gpu = NULL;
        goto done;
    }
    vi = calloc(1, sizeof *vi); vs = calloc(1, sizeof *vs); vc = calloc(1, sizeof *vc);
    if (!vi || !vs || !vc) { snprintf(why, n, "out of memory"); goto done; }
    vi->version = VF_VERSION(vf_info, 1);
    if ((rc = gi(gpu, vi))) { snprintf(why, n, "NVAPI did not give the curve's points (status %d)", rc); goto done; }
    vs->version = VF_VERSION(vf_status, 3);
    memcpy(vs->mask, vi->mask, sizeof vs->mask);
    if ((rc = gs(gpu, vs))) { snprintf(why, n, "NVAPI did not give the curve's values (status %d)", rc); goto done; }
    vc->version = VF_VERSION(vf_ctl, 1);
    memcpy(vc->mask, vi->mask, sizeof vc->mask);
    if ((rc = gc(gpu, vc))) { snprintf(why, n, "NVAPI did not give the curve's offsets (status %d)", rc); goto done; }
    got = 0;
    *shaped = 0;
    for (k = 0; k < 255 && got < max; k++) {   /* (the mask has 256 bits, the arrays 255 points: bit 255 is never read) */
        bn_vfpt *p;
        if (!(vi->mask[k / 32] & (1u << (k % 32)))) continue;
        p = &pts[got++];
        p->index = (int)k;
        p->type = (int)vi->pts[k].type;
        p->voltage_based = vi->pts[k].voltage_based;
        p->clock_mhz = vs->pts[k].freq_khz / 1000.0;
        p->voltage_mv = vs->pts[k].voltage_uv / 1000.0;
        p->base_clock_mhz = vs->pts[k].base.freq_khz / 1000.0;
        p->offset_mhz = vc->pts[k].freq_offset_khz / 1000.0;
        if (p->type == 0 && p->voltage_based) {
            if (first) { off0 = vc->pts[k].freq_offset_khz; first = 0; }
            else if (vc->pts[k].freq_offset_khz != off0) *shaped = 1;
        }
    }
    if (!got) { snprintf(why, n, "NVAPI lists no points on this card's curve"); got = -1; *shaped = -1; }
done:
    unload();
out:
    free(vi); free(vs); free(vc);
    pthread_mutex_unlock(&alk);
    return got;
}
