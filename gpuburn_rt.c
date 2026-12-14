/* gpuburn_rt.c - ROCm / HIP and NVIDIA CUDA back ends of GPU Burnin and the GPU Compute comparison
 * (see gpu_backend.h). One file because the two driver APIs are twins: the same calls with a hip or cu
 * prefix. Everything is opened with dlopen / dlsym at run time (no build dependency):
 *   HIP : libamdhip64 (runtime), libhiprtc (own kernels, compiled at run time), libhipblas (library GEMM)
 *   CUDA: libcuda (driver), libnvrtc (own kernels, only as a fallback), libcublas (library GEMM)
 * CUDA's own kernels come precompiled as PTX text (gpu_kernels_ptx.inc, made by clang from gpu_kernels.h):
 * cuModuleLoadData takes PTX directly and the driver (or ZLUDA) finishes it for the GPU, so CUDA needs no
 * runtime compiler. The built-in PTX is always tried first (the same kernels on every PC); NVRTC builds the
 * same source only when the driver refuses the PTX. HIP has no such portable form: hipModuleLoadData wants
 * a code object for the exact GPU (gfx1201, gfx1100, ...), one per GPU generation, megabytes each and
 * changing with every ROCm release, so HIP keeps compiling with hipRTC.
 * If libcuda turns out to be ZLUDA (CUDA calls translated to an AMD GPU), the column says so. 3.0 RTM M12: on a PC
 * without an NVIDIA graphics card only ZLUDA's CUDA libraries are loaded, never NVIDIA's own (see cu_load below).
 * Not tested on real hardware by the author: the binding is checked with dlsym only. All calls for one
 * context must come from the thread that opened it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gpu_backend.h"
#include "gpu_kernels.h"
#include "gpu_fill.h"
#include "gpu_libscan.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__) && UINTPTR_MAX > 0xffffffffu
#include <dlfcn.h>
#include <pthread.h>
#include <limits.h>
#include <dirent.h>
#include <glob.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include "gpu_kernels_ptx.inc"

#define MEM_SEED 0x5EED1234u
#define WATCHDOG_S 5.0


typedef struct {
    int cuda, tried, ok;
    char miss[96], libpath[PATH_MAX];
    void *lib, *rtc, *blas;
    int zluda, have_rtc, have_blas;
    char refused[PATH_MAX], refused2[PATH_MAX];   /* CUDA (3.0 RTM M12): NVIDIA's libcuda / libnvrtc or libcublas found but not loaded */
    /* runtime */
    int (*Init)(unsigned);
    int (*DeviceGetCount)(int *);
    int (*DeviceGet)(int *, int);
    int (*DeviceGetName)(char *, int, int);
    int (*DeviceTotalMem)(size_t *, int);
    int (*DeviceGetPCIBusId)(char *, int, int);
    int (*DriverGetVersion)(int *);
    int (*RuntimeGetVersion)(int *);
    int (*SetDevice)(int);
    int (*CtxCreate)(void **, unsigned, int);
    int (*CtxDestroy)(void *);
    int (*Malloc)(void **, size_t);
    int (*Free)(void *);
    int (*HostAlloc)(void **, size_t);
    int (*HostFree)(void *);
    int (*HtoD)(void *, const void *, size_t);
    int (*DtoH)(void *, void *, size_t);
    int (*MemsetD32)(void *, unsigned, size_t);
    int (*ModuleLoadData)(void **, const void *);
    int (*ModuleUnload)(void *);
    int (*ModuleGetFunction)(void **, void *, const char *);
    int (*Launch)(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, void *, void **, void **);
    int (*EventCreate)(void **, unsigned);
    int (*EventRecord)(void *, void *);
    int (*EventQuery)(void *);
    int (*EventElapsed)(float *, void *, void *);
    int (*EventDestroy)(void *);
    const char *(*HipErrStr)(int);
    int (*CuErrStr)(int, const char **);
    /* runtime compiler */
    int (*RtcCreate)(void **, const char *, const char *, int, const char **, const char **);
    int (*RtcCompile)(void *, int, const char **);
    int (*RtcSize)(void *, size_t *);
    int (*RtcCode)(void *, char *);
    int (*RtcLogSize)(void *, size_t *);
    int (*RtcLog)(void *, char *);
    int (*RtcDestroy)(void **);
    /* BLAS */
    int (*BlasCreate)(void **);
    int (*BlasDestroy)(void *);
    int (*Sgemm)(void *, int, int, int, int, int, const float *, const void *, int, const void *, int, const float *, void *, int);
    int (*Dgemm)(void *, int, int, int, int, int, const double *, const void *, int, const void *, int, const double *, void *, int);
    int (*Hgemm)(void *, int, int, int, int, int, const uint16_t *, const void *, int, const void *, int, const uint16_t *, void *, int);
} rt_api;

static rt_api g_rt[2];   /* [0] HIP, [1] CUDA */

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void *open_one(const char *const *names, char *path, size_t pn)
{
    int i;
    for (i = 0; names[i]; i++) {
        void *h = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        if (h) { if (path) snprintf(path, pn, "%s", names[i]); return h; }
    }
    return NULL;
}

/* does this library file carry ZLUDA's marker? (the real NVIDIA driver library does not) */
static int file_has(const char *path, const char *needle)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    void *m;
    int hit = 0;
    if (fd < 0) return 0;
    if (fstat(fd, &st) == 0 && st.st_size > 0 && (m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0)) != MAP_FAILED) {
        hit = memmem(m, (size_t)st.st_size, needle, strlen(needle)) != NULL;
        munmap(m, (size_t)st.st_size);
    }
    close(fd);
    return hit;
}

/* ---------------------------------------------------------------- 3.0 RTM M12: which CUDA library file may be loaded
   On a PC without an NVIDIA graphics card SRS never loads NVIDIA's own libcuda, libnvrtc or libcublas (nvidia-utils or
   the CUDA toolkit can be installed next to ZLUDA, or instead of it). Each name is first looked up as a file, the way the
   dynamic loader looks (LD_LIBRARY_PATH, the folders of /etc/ld.so.conf, the system folders), WITHOUT loading it; the
   file is loaded - by that full path, so what was checked is what is loaded - only when it is ZLUDA's. With an NVIDIA
   card in the PC (vendor 0x10de, a display controller) the names are loaded as before. Tests (SRS_TESTING=1 only):
   SRS_TEST_CUDA_DIRS = the ONLY folders searched (colon-separated), SRS_PCI_SYSFS = a made-up PCI device tree. */
static const char *const cu_rt[] = { "libcuda.so.1", "libcuda.so", NULL };
static const char *const cu_rtc[] = { "libnvrtc.so.13", "libnvrtc.so.12", "libnvrtc.so.11.2", "libnvrtc.so", NULL };
static const char *const cu_blas[] = { "libcublas.so.13", "libcublas.so.12", "libcublas.so.11", "libcublas.so", NULL };

static int test_on(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }
static const char *cu_test_dirs(void) { const char *d = getenv("SRS_TEST_CUDA_DIRS"); return test_on() && d && *d ? d : NULL; }

static int rd_first(const char *path, char *b, size_t n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t k;
    if (fd < 0) return 0;
    k = read(fd, b, n - 1);
    close(fd);
    if (k < 0) k = 0;
    b[k] = 0;
    return k > 0;
}

/* is the PCI device folder dev bound to the kernel driver named drv (its "driver" link ends in /drv)? */
static int pci_bound_to(const char *dev, const char *drv)
{
    char p[PATH_MAX], l[PATH_MAX];
    const char *b;
    ssize_t k;
    snprintf(p, sizeof p, "%s/driver", dev);
    if ((k = readlink(p, l, sizeof l - 1)) <= 0) return 0;
    l[k] = 0;
    b = strrchr(l, '/');
    return !strcmp(b ? b + 1 : l, drv);
}

/* an NVIDIA (vendor 0x10de) display controller (class 0x03xxxx) on the PCI bus, bound to NVIDIA's own driver "nvidia"
   (3.0 RTM final fixes, triage #38: a card on vfio-pci or nouveau cannot run NVIDIA's CUDA, so it does not count - as for
   NVML, L63; the CUDA toolkit check uses the same rule) */
static int cu_nvidia_gpu(void)
{
    const char *root = test_on() && getenv("SRS_PCI_SYSFS") && *getenv("SRS_PCI_SYSFS") ? getenv("SRS_PCI_SYSFS") : "/sys/bus/pci/devices";
    DIR *d;
    struct dirent *e;
    int hit = 0;
    if (!(d = opendir(root))) return 0;
    while (!hit && (e = readdir(d))) {
        char p[PATH_MAX], v[32], c[32];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s/vendor", root, e->d_name);
        if (!rd_first(p, v, sizeof v) || strtoul(v, NULL, 16) != 0x10de) continue;
        snprintf(p, sizeof p, "%s/%s/class", root, e->d_name);
        if (!rd_first(p, c, sizeof c) || (strtoul(c, NULL, 16) >> 16) != 0x03) continue;
        snprintf(p, sizeof p, "%s/%s", root, e->d_name);
        if (pci_bound_to(p, "nvidia")) hit = 1;
    }
    closedir(d);
    return hit;
}

/* an ELF file of this program's own kind (class, byte order, machine): the loader skips the others, for example a
   32-bit libcuda in /usr/lib32, which /etc/ld.so.conf can name before /usr/lib */
static int elf_ours(const char *path)
{
    static unsigned char me[20];
    static int have;
    unsigned char h[20];
    int fd;
    if (!have) {
        if ((fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC)) < 0) return 0;
        have = read(fd, me, sizeof me) == (ssize_t)sizeof me && !memcmp(me, "\177ELF", 4);
        close(fd);
        if (!have) return 0;
    }
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0) return 0;
    if (read(fd, h, sizeof h) != (ssize_t)sizeof h) { close(fd); return 0; }
    close(fd);
    return !memcmp(h, "\177ELF", 4) && h[4] == me[4] && h[5] == me[5] && h[18] == me[18] && h[19] == me[19];
}

/* what the lookup takes (set by cu_pick, under g_bind_mu): any file of our ELF kind, or (sel) only an allowed one - ZLUDA's,
   or any with an NVIDIA card (nv) - noting the first refused one; a refused NVIDIA copy in an earlier folder does not hide
   ZLUDA's copy of the same name in a later one */
static struct { int sel, nv; char *refused; size_t rn; } g_cu;

/* ZLUDA's library? Its path says so, or the file carries ZLUDA's own names ("ZLUDA_..." in libcuda, "zluda_..." in all
   of its libraries, libcublas included); NVIDIA's libraries carry neither */
static int is_zluda_file(const char *path)
{
    char rp[PATH_MAX];
    const char *p = realpath(path, rp) ? rp : path;
    return strcasestr(p, "zluda") || file_has(p, "ZLUDA_") || file_has(p, "zluda_");
}

/* name in one folder: a regular file of our ELF kind (and allowed, when the lookup selects) */
static int in_dir(const char *dir, size_t dl, const char *name, char *out, size_t on)
{
    struct stat st;
    if (!dl || dir[0] != '/') return 0;   /* an empty or relative entry would be the current folder */
    if ((size_t)snprintf(out, on, "%.*s/%s", (int)dl, dir, name) >= on) return 0;
    if (stat(out, &st) || !S_ISREG(st.st_mode) || !elf_ours(out)) return 0;
    if (!g_cu.sel || g_cu.nv || is_zluda_file(out)) return 1;
    if (g_cu.refused && g_cu.rn && !g_cu.refused[0]) snprintf(g_cu.refused, g_cu.rn, "%s", out);
    return 0;
}
static int in_list(const char *list, const char *seps, const char *name, char *out, size_t on)
{
    const char *p = list;
    while (p && *p) {
        size_t l = strcspn(p, seps);
        if (in_dir(p, l, name, out, on)) return 1;
        p += l;
        p += strspn(p, seps);
    }
    return 0;
}
/* the folders of an ld.so.conf file, its "include" files too (two levels) */
static int in_conf(const char *conf, int depth, const char *name, char *out, size_t on)
{
    FILE *f;
    char line[1024];
    int hit = 0;
    if (depth > 2 || !(f = fopen(conf, "re"))) return 0;
    while (!hit && fgets(line, sizeof line, f)) {
        char *s = line, *x;
        if ((x = strchr(s, '#'))) *x = 0;
        s += strspn(s, " \t");
        s[strcspn(s, "\r\n")] = 0;
        for (x = s + strlen(s); x > s && (x[-1] == ' ' || x[-1] == '\t'); ) *--x = 0;
        if (!*s) continue;
        if (!strncmp(s, "include", 7) && (s[7] == ' ' || s[7] == '\t')) {
            glob_t g;
            char pat[PATH_MAX];
            size_t k;
            s += 7;
            s += strspn(s, " \t");
            snprintf(pat, sizeof pat, "%s%s", s[0] == '/' ? "" : "/etc/", s);
            if (!glob(pat, 0, NULL, &g)) for (k = 0; !hit && k < g.gl_pathc; k++) hit = in_conf(g.gl_pathv[k], depth + 1, name, out, on);
            globfree(&g);
        } else hit = in_list(s, " \t,:", name, out, on);
    }
    fclose(f);
    return hit;
}
/* tests (SRS_TESTING=1): SRS_TEST_CUDA_CONF = a made-up ld.so.conf that replaces /etc/ld.so.conf AND the system folders */
static const char *cu_test_conf(void) { const char *d = getenv("SRS_TEST_CUDA_CONF"); return test_on() && d && *d ? d : NULL; }
static int cu_test_lookup(void) { return cu_test_dirs() || cu_test_conf(); }
/* the file the dynamic loader would take for this name, found without loading it */
static int cu_find(const char *name, char *out, size_t on)
{
    const char *t = cu_test_dirs(), *tc = cu_test_conf();
    if (strchr(name, '/')) { snprintf(out, on, "%s", name); return access(name, R_OK) == 0; }
    if (t) return in_list(t, ":", name, out, on);   /* tests: only the made-up folders */
    if (in_list(getenv("LD_LIBRARY_PATH"), ":;", name, out, on)) return 1;
    if (tc) return in_conf(tc, 0, name, out, on);   /* tests: only the made-up ld.so.conf */
    return in_conf("/etc/ld.so.conf", 0, name, out, on) || in_list("/lib64:/usr/lib64:/lib:/usr/lib", ":", name, out, on);
}
/* the first of names whose file may be loaded (ZLUDA's on any PC, any with an NVIDIA card: nv = 1), its full path in
   path; refused (if not yet set) = the first file found that may not be loaded */
static int cu_pick(const char *const *names, int nv, char *path, size_t pn, char *refused, size_t rn)
{
    int i, hit = 0;
    g_cu.sel = 1; g_cu.nv = nv; g_cu.refused = refused; g_cu.rn = rn;
    for (i = 0; names[i] && !hit; i++) {
        char f[PATH_MAX];
        if (cu_find(names[i], f, sizeof f)) { snprintf(path, pn, "%s", f); hit = 1; }
    }
    g_cu.sel = 0; g_cu.refused = NULL; g_cu.rn = 0;
    return hit;
}
/* load one of the CUDA libraries under the rule above (test_only: the test mode, which loads none of them unless the
   test names its own folders) */
static void *cu_load(const char *const *names, int test_only, char *path, size_t pn, char *refused, size_t rn)
{
    char f[PATH_MAX];
    void *h;
    int dirs = cu_test_lookup(), nv;
    if (test_only && !dirs) return NULL;
    nv = cu_nvidia_gpu();
    if (nv && !dirs) return open_one(names, path, pn);   /* an NVIDIA card: by name, as before */
    if (!cu_pick(names, nv, f, sizeof f, refused, rn)) return NULL;
    if ((h = dlopen(f, RTLD_NOW | RTLD_LOCAL)) && path) snprintf(path, pn, "%s", f);
    return h;
}

#define SYM(lib, field, hipn, cun) \
    do { const char *nm_ = r->cuda ? (cun) : (hipn); \
         if (nm_ && !(*(void **)&r->field = dlsym(lib, nm_)) && !r->miss[0]) snprintf(r->miss, sizeof r->miss, "%s", nm_); } while (0)

/* dlopen + dlsym only; never starts a GPU runtime */
static int rt_bind_once(int cuda)
{
    rt_api *r = &g_rt[cuda];
    const char *env = getenv(cuda ? "SRS_CUDA_LIB" : "SRS_HIP_LIB");
    const char *const hip_rt[] = { "libamdhip64.so.7", "libamdhip64.so.6", "libamdhip64.so", "/opt/rocm/lib/libamdhip64.so", NULL };
    const char *const hip_rtc[] = { "libhiprtc.so.7", "libhiprtc.so.6", "libhiprtc.so", "/opt/rocm/lib/libhiprtc.so", NULL };
    const char *const hip_blas[] = { "libhipblas.so.3", "libhipblas.so.2", "libhipblas.so", "/opt/rocm/lib/libhipblas.so", NULL };
    const char *only[2] = { NULL, NULL }, *envc, *tm = getenv("SRS_TESTING");
    /* 3.0 phase 11 triple check: in a test (SRS_TESTING=1) or the software-only mode, ONLY the libraries the test names
       (SRS_CUDA_LIB / SRS_HIP_LIB, _RTC, _BLAS) are loaded - never the system's libcuda (ZLUDA's on an AMD PC), HIP, NVRTC
       or cuBLAS: a window started by a GUI test would otherwise map them at its start-up back-end probe */
    int test_only = (tm && !strcmp(tm, "1")) || gb_software_only(0);
    if (r->tried) return r->ok;
    r->tried = 1;
    r->cuda = cuda;
    if (env && *env) { only[0] = env; r->lib = open_one(only, r->libpath, sizeof r->libpath); }
    else if (cuda) r->lib = cu_load(cu_rt, test_only, r->libpath, sizeof r->libpath, r->refused, sizeof r->refused);   /* 3.0 RTM M12 */
    else if (!test_only) r->lib = open_one(hip_rt, r->libpath, sizeof r->libpath);
    if (!r->lib) return 0;
    SYM(r->lib, Init, "hipInit", "cuInit");
    SYM(r->lib, DeviceGetCount, "hipGetDeviceCount", "cuDeviceGetCount");
    SYM(r->lib, DeviceGet, NULL, "cuDeviceGet");
    SYM(r->lib, DeviceGetName, "hipDeviceGetName", "cuDeviceGetName");
    SYM(r->lib, DeviceTotalMem, "hipDeviceTotalMem", "cuDeviceTotalMem_v2");
    SYM(r->lib, DeviceGetPCIBusId, "hipDeviceGetPCIBusId", "cuDeviceGetPCIBusId");
    SYM(r->lib, DriverGetVersion, "hipDriverGetVersion", "cuDriverGetVersion");
    SYM(r->lib, RuntimeGetVersion, "hipRuntimeGetVersion", NULL);
    SYM(r->lib, SetDevice, "hipSetDevice", NULL);
    SYM(r->lib, CtxCreate, NULL, "cuCtxCreate_v2");
    SYM(r->lib, CtxDestroy, NULL, "cuCtxDestroy_v2");
    SYM(r->lib, Malloc, "hipMalloc", "cuMemAlloc_v2");
    SYM(r->lib, Free, "hipFree", "cuMemFree_v2");
    SYM(r->lib, HtoD, "hipMemcpyHtoD", "cuMemcpyHtoD_v2");
    SYM(r->lib, DtoH, "hipMemcpyDtoH", "cuMemcpyDtoH_v2");
    SYM(r->lib, MemsetD32, "hipMemsetD32", "cuMemsetD32_v2");
    SYM(r->lib, ModuleLoadData, "hipModuleLoadData", "cuModuleLoadData");
    SYM(r->lib, ModuleUnload, "hipModuleUnload", "cuModuleUnload");
    SYM(r->lib, ModuleGetFunction, "hipModuleGetFunction", "cuModuleGetFunction");
    SYM(r->lib, Launch, "hipModuleLaunchKernel", "cuLaunchKernel");
    SYM(r->lib, EventCreate, "hipEventCreateWithFlags", "cuEventCreate");
    SYM(r->lib, EventRecord, "hipEventRecord", "cuEventRecord");
    SYM(r->lib, EventQuery, "hipEventQuery", "cuEventQuery");
    SYM(r->lib, EventElapsed, "hipEventElapsedTime", "cuEventElapsedTime");
    SYM(r->lib, EventDestroy, "hipEventDestroy", "cuEventDestroy_v2");
    SYM(r->lib, HipErrStr, "hipGetErrorString", NULL);
    SYM(r->lib, CuErrStr, NULL, "cuGetErrorString");
    if (r->miss[0]) return 0;
    if (cuda) {
        Dl_info di;
        if (dladdr((void *)r->Init, &di) && di.dli_fname) {
            char rp[PATH_MAX];
            const char *p = realpath(di.dli_fname, rp) ? rp : di.dli_fname;
            r->zluda = is_zluda_file(p);
        }
    }
    only[0] = NULL;
    /* tests: SRS_HIP_RTC / SRS_CUDA_RTC and SRS_HIP_BLAS / SRS_CUDA_BLAS open exactly that file instead of the compiler and the
       GEMM library (a name that does not exist = "not installed"), so a test never loads the real ones */
    envc = getenv(cuda ? "SRS_CUDA_RTC" : "SRS_HIP_RTC");
    if (envc && *envc) { only[0] = envc; r->rtc = open_one(only, NULL, 0); }
    else if (cuda) r->rtc = cu_load(cu_rtc, test_only, NULL, 0, r->refused2, sizeof r->refused2);   /* only after libcuda was allowed */
    else if (!test_only) r->rtc = open_one(hip_rtc, NULL, 0);
    if (r->rtc) {
        char save[96];
        snprintf(save, sizeof save, "%.90s", r->miss);
        SYM(r->rtc, RtcCreate, "hiprtcCreateProgram", "nvrtcCreateProgram");
        SYM(r->rtc, RtcCompile, "hiprtcCompileProgram", "nvrtcCompileProgram");
        SYM(r->rtc, RtcSize, "hiprtcGetCodeSize", "nvrtcGetPTXSize");
        SYM(r->rtc, RtcCode, "hiprtcGetCode", "nvrtcGetPTX");
        SYM(r->rtc, RtcLogSize, "hiprtcGetProgramLogSize", "nvrtcGetProgramLogSize");
        SYM(r->rtc, RtcLog, "hiprtcGetProgramLog", "nvrtcGetProgramLog");
        SYM(r->rtc, RtcDestroy, "hiprtcDestroyProgram", "nvrtcDestroyProgram");
        r->have_rtc = !r->miss[0];
        snprintf(r->miss, sizeof r->miss, "%.90s", save);
    }
    envc = getenv(cuda ? "SRS_CUDA_BLAS" : "SRS_HIP_BLAS");
    if (envc && *envc) { only[0] = envc; r->blas = open_one(only, NULL, 0); }
    else if (cuda) r->blas = cu_load(cu_blas, test_only, NULL, 0, r->refused2, sizeof r->refused2);
    else if (!test_only) r->blas = open_one(hip_blas, NULL, 0);
    if (r->blas) {
        char save[96];
        snprintf(save, sizeof save, "%.90s", r->miss);
        SYM(r->blas, BlasCreate, "hipblasCreate", "cublasCreate_v2");
        SYM(r->blas, BlasDestroy, "hipblasDestroy", "cublasDestroy_v2");
        SYM(r->blas, Sgemm, "hipblasSgemm", "cublasSgemm_v2");
        SYM(r->blas, Dgemm, "hipblasDgemm", "cublasDgemm_v2");
        SYM(r->blas, Hgemm, "hipblasHgemm", "cublasHgemm");
        r->have_blas = !r->miss[0];
        snprintf(r->miss, sizeof r->miss, "%.90s", save);
    }
    r->ok = 1;
    return 1;
}

/* the GUI thread (available()) and a worker thread (open) may bind at the same time: one at a time */
static pthread_mutex_t g_bind_mu = PTHREAD_MUTEX_INITIALIZER;
static int rt_bind(int cuda)
{
    int ok;
    pthread_mutex_lock(&g_bind_mu);
    ok = rt_bind_once(cuda);
    pthread_mutex_unlock(&g_bind_mu);
    return ok;
}

int gb_rt_bind_check(int cuda, char *detail, size_t dn)
{
    rt_api *r = &g_rt[cuda ? 1 : 0];
    if (!rt_bind(cuda ? 1 : 0)) {
        if (r->lib) { snprintf(detail, dn, "%s loaded, but %s is missing", r->libpath, r->miss); return 1; }
        snprintf(detail, dn, "not installed");
        return -1;
    }
    snprintf(detail, dn, "%s: all runtime symbols found; %scompiler %s, GEMM library %s%s", r->libpath, cuda ? "own kernels built in (PTX), " : "",
             r->have_rtc ? "found" : "missing", r->have_blas ? "found" : "missing", r->zluda ? "; this is ZLUDA" : "");
    return 0;
}

/* ---------------------------------------------------------------- 4.1: the matrix-unit library (GV_MX)
   hipBLASLt (HIP) / cuBLASLt (CUDA; ZLUDA's runs on hipBLASLt). Loaded ONLY by rt_prep of a GV_MX workload - after open(), so after the
   ROCm-on-RDNA4 choice - never by available(), list() or the bind checks (gb_rt_bind_check, gb_cuda_probe): those run before the choice.
   Every symbol is needed for the row, none for the back end: a missing library or symbol makes only that cell "not available".
   The call values are the installed headers' (no guess):
     hipBLASLt 1.5 (/opt/rocm/include/hipblaslt/hipblaslt.h, hipblas-common.h, hip/library_types.h): HIPBLAS_COMPUTE_32F = 2,
       HIP_R_16F = 2, HIP_R_32F = 0, HIPBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES = 1 (uint64_t), HIPBLAS_STATUS_NOT_SUPPORTED = 7;
       hipblasLtMatmulAlgo_t = { uint8_t data[16]; size_t max_workspace_bytes; } (24 bytes), hipblasLtMatmulHeuristicResult_t = 56 bytes
       (algo, size_t workspaceSize, hipblasStatus_t state, float wavesCount, int reserved[4]) - checked with offsetof against the header.
     cuBLASLt: no NVIDIA header on this PC (no CUDA toolkit; it must not be installed next to ZLUDA); the values are those of ZLUDA
       v7-preview.23's cuda_types (generated from NVIDIA's cublasLt.h / cublas_api.h / library_types.h): CUBLAS_COMPUTE_32F = 68,
       CUDA_R_16F = 2, CUDA_R_32F = 0, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES = 1, CUBLAS_STATUS_NOT_SUPPORTED = 15;
       cublasLtMatmulAlgo_t = { uint64_t data[8]; } (64 bytes), cublasLtMatmulHeuristicResult_t = 96 bytes (same fields after it).
   Matrix layouts: column-major, one n x n FP16 layout for A, B, C and D; no transpose (both default to N); FP32 accumulate, alpha /
   beta FP32. Row-major C = A * B is column-major C' = B' * A': B is passed first, as for hipblasHgemm (gemm_once). */
typedef struct { uint8_t data[16]; size_t max_ws; } lt_algo_hip;
typedef struct { lt_algo_hip algo; size_t ws; int state; float waves; int reserved[4]; } lt_heur_hip;
typedef struct { uint64_t data[8]; } lt_algo_cu;
typedef struct { lt_algo_cu algo; size_t ws; int state; float waves; int reserved[4]; } lt_heur_cu;
_Static_assert(sizeof(lt_algo_hip) == 24 && sizeof(lt_heur_hip) == 56 && offsetof(lt_heur_hip, ws) == 24 && offsetof(lt_heur_hip, state) == 32,
               "hipblasLtMatmulHeuristicResult_t layout (hipblaslt.h)");
_Static_assert(sizeof(lt_algo_cu) == 64 && sizeof(lt_heur_cu) == 96 && offsetof(lt_heur_cu, ws) == 64, "cublasLtMatmulHeuristicResult_t layout");
#define LT_COMPUTE_32F(cuda) ((cuda) ? 68 : 2)
#define LT_R_16F 2
#define LT_R_32F 0
#define LT_PREF_MAX_WORKSPACE 1
#define LT_NOT_SUPPORTED(cuda) ((cuda) ? 15 : 7)
#define LT_WORKSPACE ((uint64_t)32 << 20)   /* the most workspace the library may ask for (32 MiB) */

typedef struct {
    int tried, ok;
    void *lib;
    char path[PATH_MAX], why[160];
    int (*Create)(void **);
    int (*Destroy)(void *);
    int (*DescCreate)(void **, int, int);
    int (*DescDestroy)(void *);
    int (*LayoutCreate)(void **, int, uint64_t, uint64_t, int64_t);
    int (*LayoutDestroy)(void *);
    int (*PrefCreate)(void **);
    int (*PrefDestroy)(void *);
    int (*PrefSet)(void *, int, const void *, size_t);
    int (*Heuristic)(void *, void *, void *, void *, void *, void *, void *, int, void *, int *);
    int (*Matmul)(void *, void *, const void *, const void *, void *, const void *, void *, const void *, const void *, void *, void *, void *,
                  const void *, void *, size_t, void *);
} lt_api;
static lt_api g_lt[2];   /* [0] hipBLASLt, [1] cuBLASLt */

/* under g_bind_mu; the runtime is bound (rt_open). Tests (SRS_TESTING=1) and the software-only mode load only the file SRS_HIP_BLASLT /
   SRS_CUDA_BLASLT names (one that does not exist = "not installed"); CUDA's library goes through cu_load like libcublas (ZLUDA's on a
   PC without an NVIDIA card) */
static int lt_bind_once(int cuda)
{
    lt_api *l = &g_lt[cuda];
    const char *env = getenv(cuda ? "SRS_CUDA_BLASLT" : "SRS_HIP_BLASLT"), *tm = getenv("SRS_TESTING"), *only[2] = { NULL, NULL };
    const char *const hip_lt[] = { "libhipblaslt.so.1", "libhipblaslt.so", "/opt/rocm/lib/libhipblaslt.so.1", "/opt/rocm/lib/libhipblaslt.so", NULL };
    static const char *const cu_lt[] = { "libcublasLt.so.13", "libcublasLt.so.12", "libcublasLt.so.11", "libcublasLt.so", NULL };
    int test_only = (tm && !strcmp(tm, "1")) || gb_software_only(0);
    char refused[PATH_MAX] = "";
    const char *miss = NULL;
    if (l->tried) return l->ok;
    l->tried = 1;
    if (env && *env) { only[0] = env; l->lib = open_one(only, l->path, sizeof l->path); }
    else if (cuda) l->lib = cu_load(cu_lt, test_only, l->path, sizeof l->path, refused, sizeof refused);
    else if (!test_only) l->lib = open_one(hip_lt, l->path, sizeof l->path);
    if (!l->lib) { snprintf(l->why, sizeof l->why, GB_MX_NA_LIB_FMT, cuda ? "cuBLASLt" : "hipBLASLt"); return 0; }
#define LSYM(field, hn, cn) do { if (!(*(void **)&l->field = dlsym(l->lib, cuda ? (cn) : (hn))) && !miss) miss = cuda ? (cn) : (hn); } while (0)
    LSYM(Create, "hipblasLtCreate", "cublasLtCreate");
    LSYM(Destroy, "hipblasLtDestroy", "cublasLtDestroy");
    LSYM(DescCreate, "hipblasLtMatmulDescCreate", "cublasLtMatmulDescCreate");
    LSYM(DescDestroy, "hipblasLtMatmulDescDestroy", "cublasLtMatmulDescDestroy");
    LSYM(LayoutCreate, "hipblasLtMatrixLayoutCreate", "cublasLtMatrixLayoutCreate");
    LSYM(LayoutDestroy, "hipblasLtMatrixLayoutDestroy", "cublasLtMatrixLayoutDestroy");
    LSYM(PrefCreate, "hipblasLtMatmulPreferenceCreate", "cublasLtMatmulPreferenceCreate");
    LSYM(PrefDestroy, "hipblasLtMatmulPreferenceDestroy", "cublasLtMatmulPreferenceDestroy");
    LSYM(PrefSet, "hipblasLtMatmulPreferenceSetAttribute", "cublasLtMatmulPreferenceSetAttribute");
    LSYM(Heuristic, "hipblasLtMatmulAlgoGetHeuristic", "cublasLtMatmulAlgoGetHeuristic");
    LSYM(Matmul, "hipblasLtMatmul", "cublasLtMatmul");
#undef LSYM
    if (miss) { snprintf(l->why, sizeof l->why, "%s (%.100s) lacks %.40s", cuda ? "cuBLASLt" : "hipBLASLt", l->path, miss); return 0; }
    l->ok = 1;
    return 1;
}
static int lt_bind(int cuda)
{
    int ok;
    pthread_mutex_lock(&g_bind_mu);
    ok = lt_bind_once(cuda);
    pthread_mutex_unlock(&g_bind_mu);
    return ok;
}

/* the NVIDIA CUDA toolkit question (cuda_toolkit.c): is libcuda there, is it ZLUDA, is NVRTC there and which version.
   dlopen / dlsym and nvrtcVersion only (a plain function of the compiler library): never starts a GPU runtime (no cuInit),
   the same as available(). In the test mode (SRS_GPU_SOFTWARE_ONLY=1) it loads nothing unless SRS_CUDA_LIB names the
   library to load (the tests' fake runtime), so a test can never load the real libcuda this way.
   recheck = 1 looks for libnvrtc again (after an install) when it was missing. */
int gb_cuda_probe(gb_cuda_state *st, int recheck)
{
    rt_api *r = &g_rt[1];
    const char *env = getenv("SRS_CUDA_LIB");
    memset(st, 0, sizeof *st);
    if (gb_software_only(0) && !(env && *env)) return 0;
    pthread_mutex_lock(&g_bind_mu);
    rt_bind_once(1);
    if (recheck && r->ok && !r->have_rtc) {
        const char *envc = getenv("SRS_CUDA_RTC"), *only[2] = { envc, NULL };
        char save[96];
        if (r->rtc) { dlclose(r->rtc); r->rtc = NULL; }
        r->rtc = envc && *envc ? open_one(only, NULL, 0) : cu_load(cu_rtc, test_on() || gb_software_only(0), NULL, 0, r->refused2, sizeof r->refused2);
        if (r->rtc) {
            snprintf(save, sizeof save, "%.90s", r->miss);
            r->miss[0] = 0;
            SYM(r->rtc, RtcCreate, "hiprtcCreateProgram", "nvrtcCreateProgram");
            SYM(r->rtc, RtcCompile, "hiprtcCompileProgram", "nvrtcCompileProgram");
            SYM(r->rtc, RtcSize, "hiprtcGetCodeSize", "nvrtcGetPTXSize");
            SYM(r->rtc, RtcCode, "hiprtcGetCode", "nvrtcGetPTX");
            SYM(r->rtc, RtcLogSize, "hiprtcGetProgramLogSize", "nvrtcGetProgramLogSize");
            SYM(r->rtc, RtcLog, "hiprtcGetProgramLog", "nvrtcGetProgramLog");
            SYM(r->rtc, RtcDestroy, "hiprtcDestroyProgram", "nvrtcDestroyProgram");
            r->have_rtc = !r->miss[0];
            snprintf(r->miss, sizeof r->miss, "%.90s", save);
        }
    }
    st->libcuda = r->lib != NULL;
    st->runtime_ok = r->ok;
    st->zluda = r->zluda;
    st->nvrtc = r->ok && r->have_rtc;
    snprintf(st->cuda_lib, sizeof st->cuda_lib, "%s", r->lib ? r->libpath : "");
    if (st->nvrtc) {
        int (*ver)(int *, int *) = (int (*)(int *, int *))dlsym(r->rtc, "nvrtcVersion");
        Dl_info di;
        if (ver && ver(&st->nvrtc_major, &st->nvrtc_minor)) st->nvrtc_major = st->nvrtc_minor = 0;
        if (dladdr((void *)r->RtcCreate, &di) && di.dli_fname) snprintf(st->nvrtc_lib, sizeof st->nvrtc_lib, "%s", di.dli_fname);
    }
    pthread_mutex_unlock(&g_bind_mu);
    return st->libcuda;
}

/* ---------------------------------------------------------------- listing */
static const char *err_text(rt_api *r, int e, char *b, size_t n)
{
    const char *s = NULL;
    if (r->cuda) { if (r->CuErrStr) r->CuErrStr(e, &s); } else if (r->HipErrStr) s = r->HipErrStr(e);
    snprintf(b, n, "%s (error %d)", s ? s : "GPU runtime error", e);
    return b;
}

static void version_text(int cuda, int v, char *b, size_t n)
{
    if (cuda) snprintf(b, n, "%d.%d", v / 1000, (v % 1000) / 10);
    else snprintf(b, n, "%d.%d.%d", v / 10000000, (v / 100000) % 100, v % 100000);
}

/* why there is no runtime: not installed, or (CUDA, 3.0 RTM M12) NVIDIA's libcuda is there but this PC has no NVIDIA card */
static const char *rt_missing(int cuda, const char *refused, char *b, size_t n)
{
    if (cuda && refused && refused[0])
        snprintf(b, n, "not loaded - no NVIDIA graphics card, and NVIDIA's own libcuda is used only for one (ZLUDA's on any PC); "
                       "found: %.200s", refused);
    else snprintf(b, n, "%s", gb_hint[cuda ? GB_CUDA : GB_HIP]);
    return b;
}

static int rt_available_x(int cuda, char *hint, size_t hn)
{
    rt_api *r = &g_rt[cuda];
    char mb[400];
    if (!rt_bind(cuda)) {
        if (hint) snprintf(hint, hn, "%s", r->lib ? "the runtime library is too old or damaged" : rt_missing(cuda, r->refused, mb, sizeof mb));
        return 0;
    }
    if (hint) hint[0] = 0;
    return 1;
}

static int rt_list_x(int cuda, gb_info *out, int max, char *why, size_t wn)
{
    rt_api *r = &g_rt[cuda];
    int n = 0, i, e, ver = 0, dver = 0, any_r4 = 0;
    char eb[160], vr[48], vd[48];
    /* (fix round 5, I-2) a second line behind every caller's gate: the test mode never starts HIP or CUDA, not even for a list */
    if (gb_software_only(0)) { snprintf(why, wn, "%s", GB_SOFTWARE_ONLY_NO_RT); return -1; }
    /* (release check N6) the callers' own ROCm gate, once more here, so a future caller is safe by construction (as rt_open and
       cl_open are): HIP, or CUDA through ZLUDA, with an RDNA4 card (or one that cannot be told) in the PC is not started for a list
       before the user chose. /sys and dlopen only; ASK marks the question pending, as rt_open does */
    if (gb_rocm_hip_backend(cuda ? GB_CUDA : GB_HIP) && gb_rocm_choice() != GB_ROCM_ALLOW && gb_rocm_any_rdna4()) {
        gb_rocm_pending_set(gb_rocm_choice() == GB_ROCM_ASK);
        snprintf(why, wn, "%s", gb_rocm_choice() == GB_ROCM_AVOID ? "ROCm on RDNA4 was not used (your choice: skip ROCm)"
                                                                 : "not started (ROCm on RDNA4 needs your choice first); nothing was opened");
        return -1;
    }
    if (!rt_bind(cuda)) { char mb[400]; snprintf(why, wn, "%s", r->lib ? "the runtime library is too old or damaged" : rt_missing(cuda, r->refused, mb, sizeof mb)); return -1; }
    if ((e = r->Init(0))) { snprintf(why, wn, "%s could not start: %s", cuda ? "CUDA" : "HIP", err_text(r, e, eb, sizeof eb)); return -1; }
    if ((e = r->DeviceGetCount(&n))) { snprintf(why, wn, "%s", err_text(r, e, eb, sizeof eb)); return -1; }
    if (n <= 0) { snprintf(why, wn, "no %s device found", cuda ? "CUDA" : "ROCm / HIP"); return 0; }
    if (r->DriverGetVersion) r->DriverGetVersion(&dver);
    if (r->RuntimeGetVersion) r->RuntimeGetVersion(&ver);
    version_text(cuda, dver, vd, sizeof vd);
    version_text(cuda, ver ? ver : dver, vr, sizeof vr);
    /* (fix round 5, I-1: one rule for all ROCm, as ROCm's OpenCL in gpuburn_cl.c) hipInit / ZLUDA's cuInit start ROCm on EVERY AMD card,
       so with an RDNA4 card (or one that cannot be told) anywhere in the PC every HIP / ZLUDA device is marked: an allowed run then
       carries the "used by the user's choice" report line, whichever card it tested. /sys only, read once for the whole list */
    if (!cuda || r->zluda) any_r4 = gb_rocm_any_rdna4();
    for (i = 0; i < n && i < max; i++) {
        gb_info *o = &out[i];
        size_t mem = 0;
        int dev = i;
        memset(o, 0, sizeof *o);
        o->backend = cuda ? GB_CUDA : GB_HIP;
        o->index = i;
        if (cuda && r->DeviceGet) r->DeviceGet(&dev, i);
        snprintf(o->label, sizeof o->label, "%s", cuda ? (r->zluda ? "CUDA (ZLUDA)" : "CUDA") : "ROCm / HIP");
        r->DeviceGetName(o->device, (int)sizeof o->device, dev);
        if (r->DeviceTotalMem && !r->DeviceTotalMem(&mem, dev)) o->mem_bytes = (double)mem;
        if (r->DeviceGetPCIBusId) {
            char b[32] = "";
            if (!r->DeviceGetPCIBusId(b, (int)sizeof b, dev)) { size_t k; for (k = 0; b[k]; k++) if (b[k] >= 'A' && b[k] <= 'F') b[k] += 32; snprintf(o->pci, sizeof o->pci, "%s", b); }
        }
        snprintf(o->kind, sizeof o->kind, "GPU");
        o->zluda = r->zluda;
        /* 4.0 (owner 2026-12-10): ROCm's HIP hung an RDNA4 card (MES hang, MODE1 reset) as ROCm's OpenCL had. HIP is ROCm, and ZLUDA's
           CUDA runs on HIP: such a device on an RDNA4 card (or one that cannot be told from it) is never opened before the user chose */
        if (!cuda || r->zluda) o->rocm_rdna4 = any_r4 || gb_rocm_hip_rdna4(o->pci, o->device);
        o->has_lib = r->have_blas;
        o->fp16 = o->fp64 = 1;
        /* 4.1: does the FP16 vendor-library row's library have matrix-unit kernels for this card? Told from its kernel files alone
           (gpu_libscan.h: file reads, no runtime call, hipBLASLt never loaded here). HIP's hipBLAS and ZLUDA's cuBLAS both run on rocBLAS:
           its folder is the one of the rocBLAS the loaded GEMM library pulled in (under ZLUDA libcublas is in /usr/lib, rocBLAS in
           /opt/rocm/lib), found through a rocBLAS function (rocblas-auxiliary.h) */
        if ((!cuda || r->zluda) && r->have_blas) {
            void *rb = dlsym(r->blas, "rocblas_create_handle");
            char dir[PATH_MAX], gfx[32];
            if (rb && !gb_libscan_dir_of(rb, dir, sizeof dir) && !gb_libscan_gfx(gb_rocm_sysfs_root(), o->pci, gfx, sizeof gfx))
                gb_libscan_note(cuda ? "rocBLAS (under ZLUDA's cuBLAS)" : "rocBLAS", dir, dir, gfx, o->lib_note, sizeof o->lib_note);
        }
        snprintf(o->runtime, sizeof o->runtime, "%s %s (driver %s)%s%s", cuda ? "CUDA" : "HIP", vr, vd,
                 r->zluda ? ", translated to AMD by ZLUDA" : "",
                 cuda ? (r->have_rtc ? "; own kernels built in (PTX), NVRTC as fallback" : "; own kernels built in (PTX), no NVRTC")
                      : (r->have_rtc ? "" : "; no runtime compiler (libhiprtc), own kernels unavailable"));
    }
    return n < max ? n : max;
}

static int hip_available(char *h, size_t n) { return rt_available_x(0, h, n); }
/* 3.0 RTM M12: opening GPU Burnin or the GPU Compute comparison asks every back end whether it is there. For CUDA
   on a PC without an NVIDIA card that is answered by LOOKING for an allowed libcuda file (ZLUDA's), not by loading it:
   it is loaded when CUDA is used (the device list, a run). With an NVIDIA card, an SRS_CUDA_LIB the user named, or once
   CUDA was loaded, as before (dlopen + dlsym, no cuInit) */
static int cuda_available(char *h, size_t n)
{
    rt_api *r = &g_rt[1];
    const char *env = getenv("SRS_CUDA_LIB");
    int test_only = test_on() || gb_software_only(0), dirs = cu_test_lookup(), nv, ok;
    char f[PATH_MAX], refused[PATH_MAX] = "", mb[400];
    int tried;
    pthread_mutex_lock(&g_bind_mu);   /* (triage #50: read under the lock that rt_bind and cu_pick write it under) */
    tried = r->tried;
    pthread_mutex_unlock(&g_bind_mu);
    if (tried || (env && *env) || (test_only && !dirs)) return rt_available_x(1, h, n);
    if ((nv = cu_nvidia_gpu()) && !dirs) return rt_available_x(1, h, n);
    pthread_mutex_lock(&g_bind_mu);
    ok = cu_pick(cu_rt, nv, f, sizeof f, refused, sizeof refused);
    pthread_mutex_unlock(&g_bind_mu);
    if (h) snprintf(h, n, "%s", ok ? "" : rt_missing(1, refused, mb, sizeof mb));
    return ok;
}
int gb_cuda_zluda(void) { gb_cuda_state st; return gb_cuda_probe(&st, 0) && st.zluda; }   /* 4.0: dlopen only, never cuInit */
static int hip_list(gb_info *o, int m, char *w, size_t n) { return rt_list_x(0, o, m, w, n); }
static int cuda_list(gb_info *o, int m, char *w, size_t n) { return rt_list_x(1, o, m, w, n); }

/* ---------------------------------------------------------------- context */
struct gb_ctx {
    rt_api *r;
    int dev, dead, kind, prec, variant;
    void *cuctx, *mod[2], *ev0, *ev1, *blas;
    void *fn_gemm[2], *fn_fma[2], *fn_copy, *fn_cmp, *fn_tick;
    void *fn_gemmb[2];          /* GPU Burnin's register-blocked gemm_b (HIP: hipRTC, CUDA: the built-in PTX), NULL when not loaded */
    void *a, *b, *c, *ref, *cnt;
    void *ha, *hb, *host;       /* host copies (matrices / transfer buffers) */
    size_t n, es, bytes, nthreads;
    long prep_wrong, ticks;
    unsigned seed;
    int verified, ready, gx;
    int compare;                /* opened by the GPU Compute comparison (gb_ops.compare): the tuned builds, the launch wait without sleep */
    int tune[2];                /* how module [fp64] was built for the comparison (HIP): GKT_* bits (gpu_kernels.h), 0 otherwise */
    char err[240], refused[160], note[480];   /* refused: what the compiler said the first time it refused a tuned build */
    /* 4.1 */
    void *mod_h2, *fn_h2;       /* the FP16 multiply-add chain's own module (fma_h2: HIP hipRTC, CUDA the built-in sm_53 PTX); NULL until used */
    void *lt, *lt_desc, *lt_lay, *lt_pref, *lt_ws;   /* the matrix-unit row (GV_MX): the library's handle, descriptors and workspace */
    size_t lt_ws_bytes;
    union { lt_heur_hip h; lt_heur_cu c; unsigned char pad[256]; } lt_res;   /* the algorithm the library picked (its own layout) */
    double ref_s;               /* gb_ops.ref_secs: wall seconds of the last GK_GEMM prep's reference multiply, 0 = not known */
};

static void seterr(gb_ctx *c, int e, const char *what)
{
    char eb[160];
    snprintf(c->err, sizeof c->err, "%s: %s", what, err_text(c->r, e, eb, sizeof eb));
}

static int rt_open(rt_api *r, gb_ctx **cp, const gb_info *d, char *why, size_t wn)
{
    gb_ctx *c;
    int e, dev = d->index;
    char eb[160];
    /* 4.0: ROCm (HIP, or CUDA through ZLUDA) on an RDNA4 card: nothing - not a device, not an event - before the user chose */
    if (d->rocm_rdna4 && gb_rocm_choice() != GB_ROCM_ALLOW) {
        gb_rocm_pending_set(gb_rocm_choice() == GB_ROCM_ASK);
        snprintf(why, wn, "%s", gb_rocm_choice() == GB_ROCM_AVOID ? "ROCm on RDNA4 was not used (your choice: skip ROCm)"
                                                                 : "ROCm on RDNA4 needs your choice first (it has hung the GPU on the author's PC before); nothing was opened");
        return -1;
    }
    if (!rt_bind(r->cuda)) { char mb[400]; snprintf(why, wn, "%s", r->lib ? "the runtime library is too old or damaged" : rt_missing(r->cuda, r->refused, mb, sizeof mb)); return -1; }
    if ((e = r->Init(0))) { snprintf(why, wn, "%s", err_text(r, e, eb, sizeof eb)); return -1; }
    if (!(c = calloc(1, sizeof *c))) { snprintf(why, wn, "out of memory"); return -1; }
    c->r = r;
    c->dev = dev;
    if (r->cuda) {
        if ((e = r->DeviceGet(&dev, d->index)) || (e = r->CtxCreate(&c->cuctx, 0, dev))) { snprintf(why, wn, "%s", err_text(r, e, eb, sizeof eb)); free(c); return -1; }
    } else if ((e = r->SetDevice(dev))) { snprintf(why, wn, "%s", err_text(r, e, eb, sizeof eb)); free(c); return -1; }
    if ((e = r->EventCreate(&c->ev0, 0)) || (e = r->EventCreate(&c->ev1, 0))) {
        /* 3.0 RTM final fixes (p2-F23): the first event and the CUDA context go too - every retry used to leak a context */
        snprintf(why, wn, "%s", err_text(r, e, eb, sizeof eb));
        if (c->ev0) r->EventDestroy(c->ev0);
        if (r->cuda && c->cuctx) r->CtxDestroy(c->cuctx);
        free(c);
        return -1;
    }
    *cp = c;
    return 0;
}

/* software_only (tests): HIP and CUDA only drive real GPUs, so they are never started then */
static int hip_open(gb_ctx **cp, const gb_info *d, int so, char *w, size_t n)
{
    if (gb_software_only(so)) { snprintf(w, n, "test mode: ROCm / HIP drives a real GPU, refused"); return -1; }
    return rt_open(&g_rt[0], cp, d, w, n);
}
static int cuda_open(gb_ctx **cp, const gb_info *d, int so, char *w, size_t n)
{
    if (gb_software_only(so)) { snprintf(w, n, "test mode: CUDA drives a real GPU, refused"); return -1; }
    return rt_open(&g_rt[1], cp, d, w, n);
}

static void rt_release(gb_ctx *c)
{
    rt_api *r = c->r;
    if (!c->ready) return;
    if (!c->dead) {
        void **p[] = { &c->a, &c->b, &c->c, &c->ref, &c->cnt };
        size_t i;
        lt_api *l = &g_lt[r->cuda ? 1 : 0];
        for (i = 0; i < sizeof p / sizeof *p; i++) if (*p[i]) r->Free(*p[i]);
        if (c->blas) r->BlasDestroy(c->blas);
        /* 4.1: the matrix-unit library's objects (made only after it bound, so its functions are there) */
        if (c->lt_ws) r->Free(c->lt_ws);
        if (c->lt_pref) l->PrefDestroy(c->lt_pref);
        if (c->lt_lay) l->LayoutDestroy(c->lt_lay);
        if (c->lt_desc) l->DescDestroy(c->lt_desc);
        if (c->lt) l->Destroy(c->lt);
    }
    c->a = c->b = c->c = c->ref = c->cnt = NULL;
    c->blas = NULL;
    c->lt = c->lt_desc = c->lt_lay = c->lt_pref = c->lt_ws = NULL;
    c->lt_ws_bytes = 0;
    free(c->ha); free(c->hb); free(c->host);
    c->ha = c->hb = c->host = NULL;
    c->ready = 0;
}

static void rt_close(gb_ctx *c)
{
    int i;
    if (!c) return;
    rt_release(c);
    if (!c->dead) {   /* a hung GPU may still be using these: leave them */
        for (i = 0; i < 2; i++) if (c->mod[i]) c->r->ModuleUnload(c->mod[i]);
        if (c->mod_h2) c->r->ModuleUnload(c->mod_h2);
        if (c->ev0) c->r->EventDestroy(c->ev0);
        if (c->ev1) c->r->EventDestroy(c->ev1);
        if (c->cuctx) c->r->CtxDestroy(c->cuctx);
        free(c);
    }
}

static const char *rt_error(gb_ctx *c) { return c->err; }

/* ---------------------------------------------------------------- own kernels */
/* compile the kernel text with hipRTC / NVRTC and load it. plain = 1: the text without the compiler hints (gpu_kernels.h);
   wave64 = 1: ask AMD's compiler for 64-wide waves. On failure c->err says why and *mod stays NULL */
static int rtc_build(gb_ctx *c, int fp64, int plain, int wave64, void **mod, const char *ptxerr, int h2)
{
    rt_api *r = c->r;
    char *src = NULL, *code = NULL, *log = NULL;
    const char *opts[1] = { GK_WAVE64_OPT };
    void *prog = NULL;
    size_t sz = 0, ls = 0;
    int e, rc = GBP_ERROR;
    *mod = NULL;
    if (!(src = h2 ? gk_source_h2(GKD_CUDA_HIP, plain) : gk_source(GKD_CUDA_HIP, fp64, plain))) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
    if ((e = r->RtcCreate(&prog, src, "srs_kernels.cu", 0, NULL, NULL))) { seterr(c, e, "kernel compiler"); goto out; }
    if ((e = r->RtcCompile(prog, wave64 ? 1 : 0, wave64 ? opts : NULL))) {
        r->RtcLogSize(prog, &ls);
        if (ls > 1 && (log = malloc(ls + 1)) && !r->RtcLog(prog, log)) { log[ls] = 0; snprintf(c->err, sizeof c->err, "the kernel did not compile: %.180s", log); }
        else seterr(c, e, "the kernel did not compile");
        goto out;
    }
    if ((e = r->RtcSize(prog, &sz)) || !(code = malloc(sz + 1)) || (e = r->RtcCode(prog, code))) { seterr(c, e, "kernel compiler"); goto out; }
    if ((e = r->ModuleLoadData(mod, code))) {
        char what[220];
        snprintf(what, sizeof what, "%s%s%s", ptxerr[0] ? "loading the kernels (the built-in ones were refused too: " : "loading the kernels", ptxerr, ptxerr[0] ? ")" : "");
        seterr(c, e, what); *mod = NULL; goto out;
    }
    rc = GBP_OK;
out:
    if (prog) r->RtcDestroy(&prog);
    free(src); free(code); free(log);
    return rc;
}

static int build_module(gb_ctx *c, int fp64)
{
    rt_api *r = c->r;
    char ptxerr[180] = "";
    void *mod = NULL, *f[5] = { NULL, NULL, NULL, NULL, NULL };
    int e, rc = GBP_ERROR, tune = 0;
    if (c->mod[fp64]) return GBP_OK;
    if (r->cuda) {   /* CUDA: the built-in PTX first; NVRTC only when the driver refuses it */
        char eb[160];
        if (!(e = r->ModuleLoadData(&mod, fp64 ? gk_ptx_fp64 : gk_ptx_fp32))) goto loaded;
        mod = NULL;
        snprintf(ptxerr, sizeof ptxerr, "%.150s", err_text(r, e, eb, sizeof eb));
        if (!r->have_rtc) {
            /* 3.0 RTM final fixes (F3 M7): without an NVIDIA card the toolkit is not offered and NVIDIA's NVRTC never used,
               so the advice is to update ZLUDA (or the CUDA library in use), not the toolkit window */
            if (!cu_nvidia_gpu())
                snprintf(c->err, sizeof c->err, "the CUDA driver refused the built-in kernels (%.50s): update %s (NVIDIA's compiler "
                         "is used only with an NVIDIA card)", ptxerr, r->zluda ? "ZLUDA" : "the driver");
            else snprintf(c->err, sizeof c->err, "the CUDA driver refused the built-in kernels (%.50s) and libnvrtc is not installed: "
                          "see Options > NVIDIA CUDA toolkit", ptxerr);
            return GBP_UNSUPPORTED;
        }
        if (rtc_build(c, fp64, 0, 0, &mod, ptxerr, 0)) goto out;   /* no hint in the text is for NVRTC (no __AMDGCN__), no option */
    } else {
        /* HIP, for the GPU Compute comparison: the FP32 kernels are built for 64-wide waves, as the Vulkan driver builds
           its compute shaders (gpu_kernels.h, GK_WAVE64_OPT), and from the hinted text. Not FP64 (limited by the hardware's
           FP64 rate either way). The option and the hinted text are tried independently (gk_try), down to the plain text
           without the option, so a hint can never cost a column; the first refusal is kept for the "how it ran" line.
           Every other caller (GPU Burnin): the plain text, no option, one try - exactly the build before 2.6. */
        int w64 = c->compare && !fp64 && c->variant != GV_FAST && gk_want_wave64(), t, opt = 0, plain = 1;
        if (!r->have_rtc) { snprintf(c->err, sizeof c->err, "the runtime compiler (libhiprtc) is not installed, so the own kernels cannot be built"); return GBP_UNSUPPORTED; }
        if (!c->compare) { if (rtc_build(c, fp64, 1, 0, &mod, ptxerr, 0)) goto out; }
        else {
            for (t = 0; !mod && gk_try(t, w64, &opt, &plain); t++)
                if (rtc_build(c, fp64, plain, opt, &mod, ptxerr, 0) && !c->refused[0]) snprintf(c->refused, sizeof c->refused, "%.150s", c->err);
            if (!mod) goto out;
            tune = gk_tune_bits(w64, opt, plain);
            c->err[0] = 0;   /* what an earlier try said is not this context's last error */
        }
    }
loaded:
    /* all five kernels or none: a half-loaded module must never be remembered as built (a NULL function crashes the driver) */
    if ((e = r->ModuleGetFunction(&f[0], mod, "gemm_r")) || (e = r->ModuleGetFunction(&f[1], mod, "fma_r")) ||
        (e = r->ModuleGetFunction(&f[2], mod, "copy_u4")) || (e = r->ModuleGetFunction(&f[3], mod, "cmp_u32")) ||
        (e = r->ModuleGetFunction(&f[4], mod, "tick"))) { seterr(c, e, "finding a kernel"); goto out; }
    if (!f[0] || !f[1] || !f[2] || !f[3] || !f[4]) { snprintf(c->err, sizeof c->err, "the GPU runtime returned no kernel (internal error)"); goto out; }
    c->mod[fp64] = mod; mod = NULL;
    c->tune[fp64] = tune;
    c->fn_gemm[fp64] = f[0]; c->fn_fma[fp64] = f[1]; c->fn_copy = f[2]; c->fn_cmp = f[3]; c->fn_tick = f[4];
    /* optional: without it GPU Burnin uses gemm_r (bench_gpuburn.c falls back on GBP_UNSUPPORTED) */
    if (r->ModuleGetFunction(&c->fn_gemmb[fp64], c->mod[fp64], "gemm_b")) c->fn_gemmb[fp64] = NULL;
    rc = GBP_OK;
out:
    if (rc && ptxerr[0] && !strstr(c->err, "built-in")) {   /* say that the built-in kernels were tried first */
        size_t l = strlen(c->err);
        snprintf(c->err + l, sizeof c->err - l, " (after the built-in kernels were refused: %.60s)", ptxerr);
    }
    if (mod) r->ModuleUnload(mod);
    return rc;
}

/* 4.1: the FP16 multiply-add chain (fma_h2, gpu_kernels.h), a module of its own, so a compiler or driver without FP16 costs only that
   cell (GBP_UNSUPPORTED with the reason). CUDA: the built-in PTX for sm_53 only (NVRTC is never given this text), and only on a device
   of compute capability 5.3 or newer when the driver says which (cuDeviceGetAttribute, looked up here: optional). HIP: hipRTC, for the
   comparison 64 wide like the FP32 kernels (the option and the loop hint tried independently, gk_try) */
static int build_h2(gb_ctx *c)
{
    rt_api *r = c->r;
    void *mod = NULL, *f = NULL;
    char eb[160], last[160];
    int e;
    if (c->fn_h2) return GBP_OK;
    if (r->cuda) {
        int (*attr)(int *, int, int) = NULL;
        int dev = c->dev, mj = -1, mn = -1;
        *(void **)&attr = dlsym(r->lib, "cuDeviceGetAttribute");   /* 75 / 76 = CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR / _MINOR */
        if (r->DeviceGet) r->DeviceGet(&dev, c->dev);
        if (attr && !attr(&mj, 75, dev) && !attr(&mn, 76, dev) && mj >= 0 && (mj < 5 || (mj == 5 && mn < 3))) {
            snprintf(c->err, sizeof c->err, "%s (this one: %d.%d)", GB_FMA16_NA_CUDA_SM, mj, mn);
            return GBP_UNSUPPORTED;
        }
        if ((e = r->ModuleLoadData(&mod, gk_ptx_fp16))) {
            char w[60];
            snprintf(w, sizeof w, GB_FMA16_NA_REFUSED_FMT, "the CUDA driver");
            snprintf(c->err, sizeof c->err, "%s (%.150s)", w, err_text(r, e, eb, sizeof eb));
            return GBP_UNSUPPORTED;
        }
    } else {
        int w64 = c->compare && gk_want_wave64(), t, opt = 0, plain = !c->compare;
        if (!r->have_rtc) { snprintf(c->err, sizeof c->err, "the runtime compiler (libhiprtc) is not installed, so the own kernels cannot be built"); return GBP_UNSUPPORTED; }
        if (!c->compare) rtc_build(c, 0, 1, 0, &mod, "", 1);
        else for (t = 0; !mod && gk_try(t, w64, &opt, &plain); t++) rtc_build(c, 0, plain, opt, &mod, "", 1);
        if (!mod) {   /* what the compiler said to the last, plainest try (no option, no hint) */
            char w[60];
            snprintf(w, sizeof w, GB_FMA16_NA_REFUSED_FMT, "hipRTC");
            snprintf(last, sizeof last, "%.150s", c->err);
            snprintf(c->err, sizeof c->err, "%s (%.170s)", w, last);
            return GBP_UNSUPPORTED;
        }
        c->err[0] = 0;
    }
    if ((e = r->ModuleGetFunction(&f, mod, "fma_h2")) || !f) {
        if (e) seterr(c, e, "finding the FP16 kernel"); else snprintf(c->err, sizeof c->err, "the GPU runtime returned no kernel (internal error)");
        r->ModuleUnload(mod);
        return GBP_ERROR;
    }
    c->mod_h2 = mod;
    c->fn_h2 = f;
    return GBP_OK;
}

static int dmalloc(gb_ctx *c, void **p, size_t n);

/* 4.1: the matrix-unit row's library objects for the prepared n x n FP16 matrices (GV_MX): handle, an FP32-accumulate descriptor, one
   FP16 layout, a preference with LT_WORKSPACE, the library's first choice of algorithm and its workspace. GBP_UNSUPPORTED when the
   library offers nothing for this case (or says NOT_SUPPORTED) */
static int lt_setup(gb_ctx *c)
{
    rt_api *r = c->r;
    lt_api *l = &g_lt[r->cuda ? 1 : 0];
    const char *nm = r->cuda ? "cuBLASLt" : "hipBLASLt";
    uint64_t ws = LT_WORKSPACE;
    int e, got = 0, st;
    size_t need;
    if ((e = l->Create(&c->lt)) || !c->lt) { c->lt = NULL; snprintf(c->err, sizeof c->err, "starting %s failed (status %d)", nm, e); return e == LT_NOT_SUPPORTED(r->cuda) ? GBP_UNSUPPORTED : GBP_ERROR; }
    if ((e = l->DescCreate(&c->lt_desc, LT_COMPUTE_32F(r->cuda), LT_R_32F)) || (e = l->LayoutCreate(&c->lt_lay, LT_R_16F, c->n, c->n, (int64_t)c->n)) ||
        (e = l->PrefCreate(&c->lt_pref)) || (e = l->PrefSet(c->lt_pref, LT_PREF_MAX_WORKSPACE, &ws, sizeof ws))) {
        snprintf(c->err, sizeof c->err, "%s refused the FP16 matrix multiply set-up (status %d)", nm, e);
        return e == LT_NOT_SUPPORTED(r->cuda) ? GBP_UNSUPPORTED : GBP_ERROR;
    }
    memset(&c->lt_res, 0, sizeof c->lt_res);
    e = l->Heuristic(c->lt, c->lt_desc, c->lt_lay, c->lt_lay, c->lt_lay, c->lt_lay, c->lt_pref, 1, &c->lt_res, &got);
    st = r->cuda ? c->lt_res.c.state : c->lt_res.h.state;
    if (e && e != LT_NOT_SUPPORTED(r->cuda)) { snprintf(c->err, sizeof c->err, "%s could not pick an algorithm (status %d)", nm, e); return GBP_ERROR; }
    if (e || got < 1 || st) { snprintf(c->err, sizeof c->err, "%s has no algorithm for this FP16 matrix multiply on this card", nm); return GBP_UNSUPPORTED; }
    need = r->cuda ? c->lt_res.c.ws : c->lt_res.h.ws;
    if (need > LT_WORKSPACE) need = LT_WORKSPACE;
    if (need && dmalloc(c, &c->lt_ws, need)) return GBP_ERROR;
    c->lt_ws_bytes = need;
    return GBP_OK;
}

/* what the comparison shows under the column (gb_ops.note) */
static const char *rt_note(gb_ctx *c)
{
    gk_tune_note(c->note, sizeof c->note, c->tune[0], c->tune[1], c->refused);
    return c->note;
}

static void rt_compare(gb_ctx *c) { c->compare = 1; }

static int launch(gb_ctx *c, void *fn, unsigned gx, unsigned gy, unsigned bx, unsigned by, void **args)
{
    if (!fn) { snprintf(c->err, sizeof c->err, "a kernel was not loaded (internal error); the run was ended"); return GBP_ERROR; }
    int e = c->r->Launch(fn, gx, gy, 1, bx, by, 1, 0, NULL, args, NULL);
    if (e) { seterr(c, e, "starting a kernel"); return GBP_ERROR; }
    return GBP_OK;
}

/* wait for an event; the GPU gets WATCHDOG_S seconds, then the run ends and nothing is freed.
   spin = 1 (launch round trip): no sleep between the questions for the first GB_SPIN_S seconds (gpu_backend.h) */
static int wait_ev(gb_ctx *c, void *ev, int spin)
{
    double t0 = now_s(), el;
    for (;;) {
        int e = c->r->EventQuery(ev);
        struct timespec d = { 0, 100000 };
        if (!e) return GBP_OK;
        if (e != 600) { seterr(c, e, "the GPU"); return GBP_LOST; }
        el = now_s() - t0;
        if (el > WATCHDOG_S) {
            c->dead = 1;
            snprintf(c->err, sizeof c->err, "the GPU did not finish its work within %.0f s; the run was ended and the GPU left alone", WATCHDOG_S);
            return GBP_HUNG;
        }
        if (spin && el < GB_SPIN_S) gb_cpu_relax(); else nanosleep(&d, NULL);
    }
}

static int timed_end(gb_ctx *c, double *secs)
{
    float ms = 0;
    int e, rc;
    if ((e = c->r->EventRecord(c->ev1, NULL))) { seterr(c, e, "timing"); return GBP_ERROR; }
    if ((rc = wait_ev(c, c->ev1, 0))) return rc;
    if ((e = c->r->EventElapsed(&ms, c->ev0, c->ev1))) { seterr(c, e, "timing"); return GBP_ERROR; }
    *secs = (double)ms / 1000.0;
    return GBP_OK;
}

static int timed_begin(gb_ctx *c)
{
    int e = c->r->EventRecord(c->ev0, NULL);
    if (e) { seterr(c, e, "timing"); return GBP_ERROR; }
    return GBP_OK;
}

static int dmalloc(gb_ctx *c, void **p, size_t n)
{
    int e = c->r->Malloc(p, n);
    if (e) { char b[64]; snprintf(b, sizeof b, "getting %.0f MB of video memory", (double)n / 1e6); seterr(c, e, b); return GBP_ERROR; }
    return GBP_OK;
}

static double half_to_d(uint16_t h)
{
    int e = (h >> 10) & 31, m = h & 1023;
    double v = e == 0 ? m / 1024.0 / 16384.0 : e == 31 ? 65504.0 * 2 : (1.0 + m / 1024.0) * (e >= 15 ? (double)(1u << (e - 15)) : 1.0 / (double)(1u << (15 - e)));
    return (h & 0x8000) ? -v : v;
}

static double mget(const void *m, size_t i, size_t es)
{
    if (es == 8) return ((const double *)m)[i];
    if (es == 2) return half_to_d(((const uint16_t *)m)[i]);
    return (double)((const float *)m)[i];
}


/* one GEMM of the prepared matrices into dst */
static int gemm_once(gb_ctx *c, void *dst)
{
    rt_api *r = c->r;
    int n = (int)c->n, e;
    if (c->variant == GV_LIB) {
        const float f1 = 1.0f, f0 = 0.0f;
        const double d1 = 1.0, d0 = 0.0;
        const uint16_t h1 = 0x3C00, h0 = 0;
        int op = r->cuda ? 0 : 111;   /* no transpose; row-major C = A * B is column-major C' = B' * A' */
        if (c->prec == GP_FP64) e = r->Dgemm(c->blas, op, op, n, n, n, &d1, c->b, n, c->a, n, &d0, dst, n);
        else if (c->prec == GP_FP16) e = r->Hgemm(c->blas, op, op, n, n, n, &h1, c->b, n, c->a, n, &h0, dst, n);
        else e = r->Sgemm(c->blas, op, op, n, n, n, &f1, c->b, n, c->a, n, &f0, dst, n);
        /* cuBLAS 15 / hipBLAS 7 = NOT_SUPPORTED (e.g. ZLUDA's cuBLAS has no FP64 GEMM): a missing feature, not a fault */
        if (e == (r->cuda ? 15 : 7)) {
            snprintf(c->err, sizeof c->err, "%s on this driver does not support %s matrix multiply", r->cuda ? (r->zluda ? "cuBLAS (ZLUDA)" : "cuBLAS") : "hipBLAS",
                     c->prec == GP_FP64 ? "FP64" : c->prec == GP_FP16 ? "FP16" : "FP32");
            return GBP_UNSUPPORTED;
        }
        if (e) { seterr(c, e, "the GEMM library"); return GBP_ERROR; }
        return GBP_OK;
    } else if (c->variant == GV_MX) {   /* 4.1: hipBLASLt / cuBLASLt, FP16 in and out, FP32 accumulate; B first (see lt_setup) */
        lt_api *l = &g_lt[r->cuda ? 1 : 0];
        const float f1 = 1.0f, f0 = 0.0f;
        const void *algo = r->cuda ? (const void *)&c->lt_res.c.algo : (const void *)&c->lt_res.h.algo;
        e = l->Matmul(c->lt, c->lt_desc, &f1, c->b, c->lt_lay, c->a, c->lt_lay, &f0, dst, c->lt_lay, dst, c->lt_lay, algo, c->lt_ws, c->lt_ws_bytes, NULL);
        if (e == LT_NOT_SUPPORTED(r->cuda)) {
            snprintf(c->err, sizeof c->err, "%s on this driver does not support this FP16 matrix multiply", r->cuda ? (r->zluda ? "cuBLASLt (ZLUDA)" : "cuBLASLt") : "hipBLASLt");
            return GBP_UNSUPPORTED;
        }
        if (e) { snprintf(c->err, sizeof c->err, "the matrix-unit library (%s) failed (status %d)", r->cuda ? "cuBLASLt" : "hipBLASLt", e); return GBP_ERROR; }
        return GBP_OK;
    } else if (c->variant == GV_FAST) {
        void *args[4] = { &c->a, &c->b, &dst, &n };
        return launch(c, c->fn_gemmb[c->prec == GP_FP64], (unsigned)(n / 64), (unsigned)(n / 64), 16, 16, args);
    } else {
        void *args[4] = { &c->a, &c->b, &dst, &n };
        return launch(c, c->fn_gemm[c->prec == GP_FP64], (unsigned)(n / 16), (unsigned)(n / 16), 16, 16, args);
    }
}

static int cmp_once(gb_ctx *c, void *x, void *y, unsigned words)
{
    unsigned g = words / 256 + 1;
    void *args[4] = { &x, &y, &c->cnt, &words };
    if (g > 1024) g = 1024;
    return launch(c, c->fn_cmp, g, 1, 256, 1, args);
}

static int rt_prep(gb_ctx *c, int kind, int prec, int variant, size_t n, double *work, unsigned *maxreps)
{
    rt_api *r = c->r;
    int rc, e;
    rt_release(c);
    c->kind = kind; c->prec = prec; c->variant = variant; c->prep_wrong = 0; c->verified = 0; c->seed = 0; c->err[0] = 0;
    *work = 0; *maxreps = 1;
    /* 4.2: SRS's own matrix-unit kernel is Vulkan's (VK_KHR_cooperative_matrix); HIP and CUDA reach the matrix units through their
       vendor library (GV_MX). Said first: nothing is built, loaded or asked of the runtime for this row */
    if (variant == GV_OWN_MX) { snprintf(c->err, sizeof c->err, GB_OWNMX_NA_RT_FMT, r->cuda ? "cuBLASLt" : "hipBLASLt"); return GBP_UNSUPPORTED; }
    if (c->dead) { snprintf(c->err, sizeof c->err, "the GPU stopped answering earlier in this run"); return GBP_LOST; }
    c->ref_s = 0;
    c->ready = 1;
    switch (kind) {
    case GK_GEMM: {
        size_t es = prec == GP_FP64 ? 8 : prec == GP_FP16 ? 2 : 4, bytes, k;
        int t;
        if (prec == GP_INT32) { rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_OWN && prec == GP_FP16) { snprintf(c->err, sizeof c->err, "FP16 is measured through the GEMM library only"); rc = GBP_UNSUPPORTED; break; }
        /* 4.1: the matrix-unit library (hipBLASLt / cuBLASLt), FP16 only, loaded here - after open, so after the ROCm-on-RDNA4 choice */
        if (variant == GV_MX && prec != GP_FP16) { snprintf(c->err, sizeof c->err, "the matrix-unit row is FP16 only"); rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_MX && !lt_bind(r->cuda)) { snprintf(c->err, sizeof c->err, "%s", g_lt[r->cuda ? 1 : 0].why); rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_FAST && ((!r->cuda && !r->have_rtc) || (prec != GP_FP32 && prec != GP_FP64))) {
            snprintf(c->err, sizeof c->err, "the register-blocked kernel is for FP32 and FP64 only"); rc = GBP_UNSUPPORTED; break;
        }
        if (variant == GV_LIB && !r->have_blas) { snprintf(c->err, sizeof c->err, "%s is not installed", r->cuda ? "cuBLAS" : "hipBLAS"); rc = GBP_UNSUPPORTED; break; }
        /* the error check (cmp_u32) is one of our own kernels, so the library variant needs the module too
           (CUDA has it built in; HIP has to compile it) */
        if ((variant == GV_LIB || variant == GV_MX) && !r->cuda && !r->have_rtc) {
            snprintf(c->err, sizeof c->err, "%s needs the runtime compiler (%s) for the error check, and it is not installed",
                     variant == GV_MX ? (r->cuda ? "cuBLASLt" : "hipBLASLt") : r->cuda ? "cuBLAS" : "hipBLAS", r->cuda ? "libnvrtc" : "libhiprtc");
            rc = GBP_UNSUPPORTED; break;
        }
        if ((rc = build_module(c, variant != GV_LIB && variant != GV_MX && prec == GP_FP64))) break;
        if (variant == GV_FAST && !c->fn_gemmb[prec == GP_FP64]) {
            snprintf(c->err, sizeof c->err, "the register-blocked kernel did not load"); rc = GBP_UNSUPPORTED; break;
        }
        if (variant == GV_FAST) { n = n / 64 * 64; if (n < 64) n = 64; }
        n = n / 16 * 16;
        if (n < 16) n = 16;
        if (prec == GP_FP16 && n > GK_FILL_FP16_MAX) n = GK_FILL_FP16_MAX;   /* 4.1: was 2048 (gpu_fill.h: exact up to 8192) */
        bytes = n * n * es;
        c->n = n; c->es = es; c->bytes = bytes;
        if ((rc = dmalloc(c, &c->a, bytes)) || (rc = dmalloc(c, &c->b, bytes)) || (rc = dmalloc(c, &c->c, bytes)) ||
            (rc = dmalloc(c, &c->ref, bytes)) || (rc = dmalloc(c, &c->cnt, 64))) break;
        if (variant == GV_LIB && (e = r->BlasCreate(&c->blas))) { seterr(c, e, "starting the GEMM library"); rc = GBP_ERROR; break; }
        if (variant == GV_MX && (rc = lt_setup(c))) break;
        c->ha = malloc(bytes); c->hb = malloc(bytes); c->host = malloc(bytes);
        if (!c->ha || !c->hb || !c->host) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        gk_fill(c->ha, n, es, 0);   /* 4.1: gpu_fill.h (pattern A up to 4096, B above: FP16 stays exact) */
        gk_fill(c->hb, n, es, 1);
        if ((e = r->HtoD(c->a, c->ha, bytes)) || (e = r->HtoD(c->b, c->hb, bytes))) { seterr(c, e, "copying the matrices"); rc = GBP_ERROR; break; }
        {
            double s, t0 = now_s();   /* 4.1: the reference multiply's wall time, submit to finished (gb_ops.ref_secs) */
            if ((rc = gemm_once(c, c->ref)) || (rc = timed_begin(c))) break;
            if ((rc = timed_end(c, &s))) break;
            c->ref_s = now_s() - t0;
        }
        if ((e = r->DtoH(c->host, c->ref, bytes))) { seterr(c, e, "reading the first result"); rc = GBP_ERROR; break; }
        for (t = 0; t < 64; t++) {   /* the first result is the reference: check a spread of its entries on the host */
            size_t row = (size_t)t * 2654435761u % n, q = (size_t)t * 40503u % n;
            double ex = 0;
            for (k = 0; k < n; k++) ex += mget(c->ha, row * n + k, es) * mget(c->hb, k * n + q, es);
            if (mget(c->host, row * n + q, es) != ex) c->prep_wrong++;
        }
        *work = 2.0 * (double)n * (double)n * (double)n;
        *maxreps = 4096;
        rc = GBP_OK;
        break;
    }
    case GK_FMA: {
        int fp64 = prec == GP_FP64;
        if (prec != GP_FP32 && prec != GP_FP64 && prec != GP_FP16) { rc = GBP_UNSUPPORTED; break; }
        if (variant != GV_OWN) { snprintf(c->err, sizeof c->err, "no library variant for plain multiply-add"); rc = GBP_UNSUPPORTED; break; }
        if ((rc = prec == GP_FP16 ? build_h2(c) : build_module(c, fp64))) break;   /* 4.1: FP16 = packed pairs, its own module */
        c->gx = (int)(n ? n : 1024);
        c->nthreads = (size_t)c->gx * 64;
        if ((rc = dmalloc(c, &c->a, c->nthreads * (fp64 ? 8 : 4)))) break;   /* FP16: one float per thread */
        c->host = malloc(c->nthreads * (fp64 ? 8 : 4));
        if (!c->host) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        *work = (prec == GP_FP16 ? 64.0 : 32.0) * (double)c->nthreads;
        *maxreps = 1u << 22;
        rc = GBP_OK;
        break;
    }
    case GK_COPY: {
        size_t i, bytes = n / 16384 * 16384;
        uint32_t *w;
        if (bytes < 16384) bytes = 16384;
        if (variant != GV_OWN) { rc = GBP_UNSUPPORTED; break; }
        if ((rc = build_module(c, 0))) break;
        c->bytes = bytes;
        if ((rc = dmalloc(c, &c->a, bytes)) || (rc = dmalloc(c, &c->b, bytes)) || (rc = dmalloc(c, &c->cnt, 64))) break;
        c->host = malloc(bytes);
        if (!c->host) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        w = c->host;
        for (i = 0; i < bytes / 4; i++) w[i] = (uint32_t)i * 2654435761u + MEM_SEED;
        if ((e = r->HtoD(c->a, c->host, bytes))) { seterr(c, e, "filling video memory"); rc = GBP_ERROR; break; }
        *work = 2.0 * (double)bytes;
        *maxreps = 256;
        rc = GBP_OK;
        break;
    }
    case GK_UPLOAD: case GK_DOWNLOAD: {
        size_t i, bytes = n / 16384 * 16384;
        uint32_t *w;
        if (bytes < 16384) bytes = 16384;
        c->bytes = bytes;
        if ((rc = dmalloc(c, &c->a, bytes))) break;
        c->host = malloc(bytes);
        c->ha = malloc(bytes);
        if (!c->host || !c->ha) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        w = c->host;
        for (i = 0; i < bytes / 4; i++) w[i] = (uint32_t)i * 2654435761u + MEM_SEED;
        if (kind == GK_DOWNLOAD && (e = r->HtoD(c->a, c->host, bytes))) { seterr(c, e, "filling video memory"); rc = GBP_ERROR; break; }
        *work = (double)bytes;
        *maxreps = 256;
        rc = GBP_OK;
        break;
    }
    case GK_LATENCY: {
        if ((rc = build_module(c, 0)) || (rc = dmalloc(c, &c->a, 64))) break;
        if ((e = r->MemsetD32(c->a, 0, 16))) { seterr(c, e, "preparing the counter"); rc = GBP_ERROR; break; }
        c->ticks = 0;
        *maxreps = 20000;
        rc = GBP_OK;
        break;
    }
    default: rc = GBP_UNSUPPORTED;
    }
    if (rc) { if (c->dead) c->ready = 0; else rt_release(c); }
    return rc;
}

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int rt_run(gb_ctx *c, unsigned reps, double *secs, long *wrong)
{
    rt_api *r = c->r;
    unsigned i;
    int rc, e;
    *wrong = 0;
    if (!c->ready) return GBP_ERROR;
    if (c->dead) return GBP_LOST;
    switch (c->kind) {
    case GK_GEMM: {
        unsigned words = (unsigned)(c->bytes / 4);
        long cnt = 0;
        if ((e = r->MemsetD32(c->cnt, 0, 16))) { seterr(c, e, "clearing the error counter"); return GBP_ERROR; }
        if ((rc = timed_begin(c))) return rc;
        for (i = 0; i < reps; i++) if ((rc = gemm_once(c, c->c)) || (rc = cmp_once(c, c->c, c->ref, words))) return rc;
        if ((rc = timed_end(c, secs))) return rc;
        {
            uint32_t v = 0;
            if ((e = r->DtoH(&v, c->cnt, 4))) { seterr(c, e, "reading the error counter"); return GBP_ERROR; }
            cnt = v;
        }
        *wrong = cnt + c->prep_wrong;
        c->prep_wrong = 0;
        return GBP_OK;
    }
    case GK_FMA: {
        int fp64 = c->prec == GP_FP64;
        unsigned seed = ++c->seed, nn = (unsigned)c->nthreads, g, k;
        float mf[4] = { 2.0f, 1.0f, 0.5f, -0.5f };
        double md[4] = { 2.0, 1.0, 0.5, -0.5 };
        void *args[8] = { &c->a, fp64 ? (void *)&md[0] : (void *)&mf[0], fp64 ? (void *)&md[1] : (void *)&mf[1], fp64 ? (void *)&md[2] : (void *)&mf[2],
                          fp64 ? (void *)&md[3] : (void *)&mf[3], &reps, &seed, &nn };
        int h2 = c->prec == GP_FP16;   /* 4.1: fma_h2 takes the FP32 arguments (float multipliers), its own check */
        if ((rc = timed_begin(c)) || (rc = launch(c, h2 ? c->fn_h2 : c->fn_fma[fp64], (unsigned)c->gx, 1, 64, 1, args)) || (rc = timed_end(c, secs))) return rc;
        if ((e = r->DtoH(c->host, c->a, c->nthreads * (fp64 ? 8 : 4)))) { seterr(c, e, "reading the results"); return GBP_ERROR; }
        for (g = 0; g < nn; g++) {
            uint32_t sum = 0, nv = h2 ? 16 : 8, mask = h2 ? 63 : 255;
            static const uint32_t km[16] = { 1, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53 };   /* as gpuburn_vk.c's k_mul */
            double got = fp64 ? ((const double *)c->host)[g] : (double)((const float *)c->host)[g];
            for (k = 0; k < nv; k++) sum += (k ? g * km[k] + k : g + seed) & mask;
            if (got != (double)sum) (*wrong)++;
        }
        return GBP_OK;
    }
    case GK_COPY: {
        unsigned n4 = (unsigned)(c->bytes / 16), words = (unsigned)(c->bytes / 4), g = n4 / 256 + 1;
        void *args[3] = { &c->a, &c->b, &n4 };
        uint32_t v = 0;
        if (g > 4096) g = 4096;
        if ((e = r->MemsetD32(c->cnt, 0, 16))) { seterr(c, e, "clearing the error counter"); return GBP_ERROR; }
        if ((rc = timed_begin(c))) return rc;
        for (i = 0; i < reps; i++) if ((rc = launch(c, c->fn_copy, g, 1, 256, 1, args))) return rc;
        if ((rc = cmp_once(c, c->a, c->b, words)) || (rc = timed_end(c, secs))) return rc;
        if ((e = r->DtoH(&v, c->cnt, 4))) { seterr(c, e, "reading the error counter"); return GBP_ERROR; }
        *wrong = v;
        return GBP_OK;
    }
    case GK_UPLOAD: case GK_DOWNLOAD: {
        double t0 = now_s();
        for (i = 0; i < reps; i++) {
            e = c->kind == GK_UPLOAD ? r->HtoD(c->a, c->host, c->bytes) : r->DtoH(c->ha, c->a, c->bytes);
            if (e) { seterr(c, e, "copying"); return GBP_ERROR; }
        }
        *secs = now_s() - t0;
        if (!c->verified) {
            c->verified = 1;
            if (c->kind == GK_UPLOAD) { if ((e = r->DtoH(c->ha, c->a, c->bytes))) { seterr(c, e, "checking"); return GBP_ERROR; } }
            if (memcmp(c->ha, c->host, c->bytes)) *wrong = 1;
        }
        return GBP_OK;
    }
    case GK_LATENCY: {
        double *lat = malloc((reps ? reps : 1) * sizeof *lat);
        void *args[1] = { &c->a };
        uint32_t v = 0;
        if (!lat) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
        /* one round trip = start the kernel, then know on the host that it has finished: the clock starts at the launch call
           and stops when the event queued behind the kernel is done. Nothing else is in the timed part (before 2.6 a start
           event and a GPU-timer read were in it too, and the wait slept 100 us between its "finished?" questions) */
        for (i = 0; i < reps; i++) {
            double t0 = now_s();
            if ((rc = launch(c, c->fn_tick, 1, 1, 1, 1, args))) { free(lat); return rc; }
            if ((e = r->EventRecord(c->ev1, NULL))) { seterr(c, e, "timing"); free(lat); return GBP_ERROR; }
            if ((rc = wait_ev(c, c->ev1, 1))) { free(lat); return rc; }
            lat[i] = now_s() - t0;
            c->ticks++;
        }
        if (reps) { qsort(lat, reps, sizeof *lat, cmp_d); *secs = lat[reps / 2]; }
        free(lat);
        if ((e = r->DtoH(&v, c->a, 4))) { seterr(c, e, "reading the counter"); return GBP_ERROR; }
        if (v != (uint32_t)c->ticks) *wrong = 1;
        return GBP_OK;
    }
    }
    return GBP_ERROR;
}

/* 4.1: gb_ops.ref_secs / .xfer - HIP and CUDA always copy with blocking hipMemcpyHtoD / DtoH (cuMemcpy...) from malloc'd memory */
static double rt_ref_secs(gb_ctx *c) { return c->ref_s; }
static const char *rt_xfer(gb_ctx *c) { (void)c; return "plain"; }

const gb_ops gb_hip = { GB_HIP, hip_available, hip_list, hip_open, rt_close, rt_prep, rt_run, rt_release, rt_error, rt_note, rt_compare, rt_ref_secs, rt_xfer };
const gb_ops gb_cuda = { GB_CUDA, cuda_available, cuda_list, cuda_open, rt_close, rt_prep, rt_run, rt_release, rt_error, rt_note, rt_compare, rt_ref_secs, rt_xfer };

#else   /* not 64-bit Linux */
int gb_rt_bind_check(int cuda, char *d, size_t n) { (void)cuda; snprintf(d, n, "64-bit Linux only"); return -1; }
int gb_cuda_probe(gb_cuda_state *st, int recheck) { (void)recheck; memset(st, 0, sizeof *st); return 0; }
int gb_cuda_zluda(void) { return 0; }
static int na_av(char *h, size_t n) { if (h) snprintf(h, n, "64-bit Linux only"); return 0; }
static int na_list(gb_info *o, int m, char *w, size_t n) { (void)o; (void)m; if (w) snprintf(w, n, "64-bit Linux only"); return -1; }
const gb_ops gb_hip = { GB_HIP, na_av, na_list, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
const gb_ops gb_cuda = { GB_CUDA, na_av, na_list, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
#endif
