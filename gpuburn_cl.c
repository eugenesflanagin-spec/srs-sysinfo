/* gpuburn_cl.c - OpenCL back end of GPU Burnin and the GPU Compute comparison (see gpu_backend.h).
 * libOpenCL.so.1 (the ICD loader) is opened with dlopen; every platform's every device is its own entry,
 * so "AMD ROCm OpenCL" and "Rusticl" on one GPU show up as two columns. Own kernels are OpenCL C source
 * built at run time (gpu_kernels.h); the "library" variant is CLBlast (libclblast) when it is installed.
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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__) && UINTPTR_MAX > 0xffffffffu
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>

#define MEM_SEED 0x5EED1234u
#define WATCHDOG_S 5.0
#define CL_MAXDEV 32

typedef void *cl_h;
typedef struct {
    int tried, ok;
    char miss[96];
    void *lib, *blast;
    int have_blast;
    int (*GetPlatformIDs)(unsigned, cl_h *, unsigned *);
    int (*GetPlatformInfo)(cl_h, unsigned, size_t, void *, size_t *);
    int (*GetDeviceIDs)(cl_h, uint64_t, unsigned, cl_h *, unsigned *);
    int (*GetDeviceInfo)(cl_h, unsigned, size_t, void *, size_t *);
    cl_h (*CreateContext)(const void *, unsigned, const cl_h *, void *, void *, int *);
    int (*ReleaseContext)(cl_h);
    cl_h (*CreateQueue)(cl_h, cl_h, uint64_t, int *);
    int (*ReleaseQueue)(cl_h);
    cl_h (*CreateBuffer)(cl_h, uint64_t, size_t, void *, int *);
    int (*ReleaseMem)(cl_h);
    int (*WriteBuffer)(cl_h, cl_h, unsigned, size_t, size_t, const void *, unsigned, const cl_h *, cl_h *);
    int (*ReadBuffer)(cl_h, cl_h, unsigned, size_t, size_t, void *, unsigned, const cl_h *, cl_h *);
    cl_h (*CreateProgram)(cl_h, unsigned, const char **, const size_t *, int *);
    int (*BuildProgram)(cl_h, unsigned, const cl_h *, const char *, void *, void *);
    int (*GetBuildInfo)(cl_h, cl_h, unsigned, size_t, void *, size_t *);
    int (*ReleaseProgram)(cl_h);
    cl_h (*CreateKernel)(cl_h, const char *, int *);
    int (*ReleaseKernel)(cl_h);
    int (*SetKernelArg)(cl_h, unsigned, size_t, const void *);
    int (*NDRange)(cl_h, cl_h, unsigned, const size_t *, const size_t *, const size_t *, unsigned, const cl_h *, cl_h *);
    int (*GetEventInfo)(cl_h, unsigned, size_t, void *, size_t *);
    int (*GetEventProfiling)(cl_h, unsigned, size_t, void *, size_t *);
    int (*ReleaseEvent)(cl_h);
    int (*Finish)(cl_h);
    int (*Flush)(cl_h);
    int (*Marker)(cl_h, unsigned, const cl_h *, cl_h *);   /* clEnqueueMarkerWithWaitList (OpenCL 1.2), optional */
    int (*CopyBuffer)(cl_h, cl_h, cl_h, size_t, size_t, size_t, unsigned, const cl_h *, cl_h *);   /* clEnqueueCopyBuffer, optional (Rusticl transfers) */
    int (*BlastS)(int, int, int, size_t, size_t, size_t, float, cl_h, size_t, size_t, cl_h, size_t, size_t, float, cl_h, size_t, size_t, cl_h *, cl_h *);
    int (*BlastD)(int, int, int, size_t, size_t, size_t, double, cl_h, size_t, size_t, cl_h, size_t, size_t, double, cl_h, size_t, size_t, cl_h *, cl_h *);
    int (*BlastH)(int, int, int, size_t, size_t, size_t, uint16_t, cl_h, size_t, size_t, cl_h, size_t, size_t, uint16_t, cl_h, size_t, size_t, cl_h *, cl_h *);
} cl_api;

static cl_api g_cl;

typedef struct { cl_h plat, dev; } cl_slot;
static cl_slot g_slots[CL_MAXDEV];
static int g_nslots;

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

#define CSYM(lib, field, name) \
    do { if (!(*(void **)&a->field = dlsym(lib, name)) && !a->miss[0]) snprintf(a->miss, sizeof a->miss, "%s", name); } while (0)

static int cl_bind_once(void)
{
    cl_api *a = &g_cl;
    const char *env = getenv("SRS_OPENCL_LIB"), *envb = getenv("SRS_CLBLAST_LIB");
    const char *const names[] = { "libOpenCL.so.1", "libOpenCL.so", NULL };
    const char *const bl[] = { "libclblast.so.1", "libclblast.so", NULL };
    int i;
    if (a->tried) return a->ok;
    a->tried = 1;
    if (env && *env) a->lib = dlopen(env, RTLD_NOW | RTLD_LOCAL);
    else for (i = 0; names[i] && !a->lib; i++) a->lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    if (!a->lib) return 0;
    CSYM(a->lib, GetPlatformIDs, "clGetPlatformIDs");
    CSYM(a->lib, GetPlatformInfo, "clGetPlatformInfo");
    CSYM(a->lib, GetDeviceIDs, "clGetDeviceIDs");
    CSYM(a->lib, GetDeviceInfo, "clGetDeviceInfo");
    CSYM(a->lib, CreateContext, "clCreateContext");
    CSYM(a->lib, ReleaseContext, "clReleaseContext");
    CSYM(a->lib, CreateQueue, "clCreateCommandQueue");
    CSYM(a->lib, ReleaseQueue, "clReleaseCommandQueue");
    CSYM(a->lib, CreateBuffer, "clCreateBuffer");
    CSYM(a->lib, ReleaseMem, "clReleaseMemObject");
    CSYM(a->lib, WriteBuffer, "clEnqueueWriteBuffer");
    CSYM(a->lib, ReadBuffer, "clEnqueueReadBuffer");
    CSYM(a->lib, CreateProgram, "clCreateProgramWithSource");
    CSYM(a->lib, BuildProgram, "clBuildProgram");
    CSYM(a->lib, GetBuildInfo, "clGetProgramBuildInfo");
    CSYM(a->lib, ReleaseProgram, "clReleaseProgram");
    CSYM(a->lib, CreateKernel, "clCreateKernel");
    CSYM(a->lib, ReleaseKernel, "clReleaseKernel");
    CSYM(a->lib, SetKernelArg, "clSetKernelArg");
    CSYM(a->lib, NDRange, "clEnqueueNDRangeKernel");
    CSYM(a->lib, GetEventInfo, "clGetEventInfo");
    CSYM(a->lib, GetEventProfiling, "clGetEventProfilingInfo");
    CSYM(a->lib, ReleaseEvent, "clReleaseEvent");
    CSYM(a->lib, Finish, "clFinish");
    CSYM(a->lib, Flush, "clFlush");
    if (a->miss[0]) return 0;
    *(void **)&a->Marker = dlsym(a->lib, "clEnqueueMarkerWithWaitList");   /* optional: CLBlast timing */
    *(void **)&a->CopyBuffer = dlsym(a->lib, "clEnqueueCopyBuffer");        /* optional: transfers through a host-memory buffer */
    /* tests: SRS_CLBLAST_LIB opens exactly that file (a name that does not exist = "not installed") */
    if (envb && *envb) a->blast = dlopen(envb, RTLD_NOW | RTLD_LOCAL);
    else for (i = 0; bl[i] && !a->blast; i++) a->blast = dlopen(bl[i], RTLD_NOW | RTLD_LOCAL);
    if (a->blast) {
        char save[96];
        snprintf(save, sizeof save, "%.90s", a->miss);
        CSYM(a->blast, BlastS, "CLBlastSgemm");
        CSYM(a->blast, BlastD, "CLBlastDgemm");
        CSYM(a->blast, BlastH, "CLBlastHgemm");
        a->have_blast = !a->miss[0];
        snprintf(a->miss, sizeof a->miss, "%.90s", save);
    }
    a->ok = 1;
    return 1;
}

/* the GUI thread (available()) and a worker thread (open) may bind at the same time: one at a time */
static pthread_mutex_t g_bind_mu = PTHREAD_MUTEX_INITIALIZER;
static int cl_bind(void)
{
    int ok;
    pthread_mutex_lock(&g_bind_mu);
    ok = cl_bind_once();
    pthread_mutex_unlock(&g_bind_mu);
    return ok;
}

int gb_cl_bind_check(char *detail, size_t dn)
{
    if (!cl_bind()) {
        if (g_cl.lib) { snprintf(detail, dn, "libOpenCL loaded, but %s is missing", g_cl.miss); return 1; }
        snprintf(detail, dn, "not installed");
        return -1;
    }
    snprintf(detail, dn, "libOpenCL: all symbols found; CLBlast %s", g_cl.have_blast ? "found" : "not installed");
    return 0;
}

/* ---------------------------------------------------------------- listing */
/* (4.1 fix round 2) an OpenCL name or version with spaces (and tabs, line ends) cut from both ends, in place: Mesa's Rusticl gives
   its platform version with a space at the end, so the report said "OpenCL 3.1 ; driver ..." */
static void cl_trim(char *s)
{
    size_t n = strlen(s), i = 0;
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r') i++;
    if (i) memmove(s, s + i, n - i + 1);
}
static int has(const char *s, const char *w)
{
    char a[200], b[64];
    size_t i;
    for (i = 0; s[i] && i < sizeof a - 1; i++) a[i] = (char)((s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i]);
    a[i] = 0;
    for (i = 0; w[i] && i < sizeof b - 1; i++) b[i] = (char)((w[i] >= 'A' && w[i] <= 'Z') ? w[i] + 32 : w[i]);
    b[i] = 0;
    return strstr(a, b) != NULL;
}

static int cl_available(char *hint, size_t hn)
{
    if (!cl_bind()) {
        if (hint) snprintf(hint, hn, "%s", g_cl.lib ? "the OpenCL loader is too old or damaged" : gb_hint[GB_OPENCL]);
        return 0;
    }
    if (hint) hint[0] = 0;
    return 1;
}

static int cl_list(gb_info *out, int max, char *why, size_t wn)
{
    cl_api *a = &g_cl;
    cl_h plats[16];
    unsigned np = 0, p;
    int n = 0, e;
    if (!cl_bind()) { snprintf(why, wn, "%s", gb_hint[GB_OPENCL]); return -1; }
    g_nslots = 0;
    e = a->GetPlatformIDs(16, plats, &np);
    if (e == -1001 || (!e && !np)) { snprintf(why, wn, "OpenCL is installed but no OpenCL platform (driver) is registered"); return 0; }
    if (e) { snprintf(why, wn, "OpenCL could not list its platforms (error %d)", e); return -1; }
    for (p = 0; p < np; p++) {
        char pname[128] = "", pver[128] = "", pvend[128] = "";
        cl_h devs[16];
        unsigned nd = 0, d;
        a->GetPlatformInfo(plats[p], 0x0902, sizeof pname, pname, NULL);
        a->GetPlatformInfo(plats[p], 0x0901, sizeof pver, pver, NULL);
        a->GetPlatformInfo(plats[p], 0x0903, sizeof pvend, pvend, NULL);
        cl_trim(pname); cl_trim(pver); cl_trim(pvend);
        if (a->GetDeviceIDs(plats[p], 0xFFFFFFFFull, 16, devs, &nd) || !nd) continue;
        for (d = 0; d < nd && n < max && g_nslots < CL_MAXDEV; d++) {
            gb_info *o = &out[n];
            char dname[200] = "", dver[128] = "", ext[2048] = "", board[128] = "";
            uint64_t type = 0, mem = 0, fp = 0;
            unsigned pci[4] = { 0 };
            unsigned char topo[32];
            memset(o, 0, sizeof *o);
            a->GetDeviceInfo(devs[d], 0x102B, sizeof dname, dname, NULL);
            a->GetDeviceInfo(devs[d], 0x102D, sizeof dver, dver, NULL);
            cl_trim(dname); cl_trim(dver);
            a->GetDeviceInfo(devs[d], 0x1000, sizeof type, &type, NULL);
            a->GetDeviceInfo(devs[d], 0x101F, sizeof mem, &mem, NULL);
            a->GetDeviceInfo(devs[d], 0x1032, sizeof fp, &fp, NULL);
            a->GetDeviceInfo(devs[d], 0x1030, sizeof ext - 1, ext, NULL);
            o->backend = GB_OPENCL;
            o->index = g_nslots;
            g_slots[g_nslots].plat = plats[p];
            g_slots[g_nslots].dev = devs[d];
            g_nslots++;
            if (has(pname, "rusticl")) snprintf(o->label, sizeof o->label, "OpenCL (Rusticl)");
            else if (has(pname, "amd") || has(pname, "rocm")) snprintf(o->label, sizeof o->label, "OpenCL (ROCm)");
            else if (has(pname, "nvidia")) snprintf(o->label, sizeof o->label, "OpenCL (NVIDIA)");
            else if (has(pname, "portable") || has(pname, "pocl")) snprintf(o->label, sizeof o->label, "OpenCL (PoCL)");
            else if (has(pname, "intel")) snprintf(o->label, sizeof o->label, "OpenCL (Intel)");
            else snprintf(o->label, sizeof o->label, "OpenCL (%.40s)", pname[0] ? pname : pvend);
            snprintf(o->device, sizeof o->device, "%s", dname);
            snprintf(o->runtime, sizeof o->runtime, "%.60s; driver %.60s%s", pver, dver, g_cl.have_blast ? "; CLBlast found" : "");
            o->is_cpu = (type & 2) != 0;
            snprintf(o->kind, sizeof o->kind, "%s", o->is_cpu ? "CPU" : "GPU");
            o->mem_bytes = (double)mem;
            o->has_lib = g_cl.have_blast;
            o->fp64 = fp != 0;
            o->fp16 = strstr(ext, "cl_khr_fp16") != NULL;
            if (!a->GetDeviceInfo(devs[d], 0x410F, sizeof pci, pci, NULL))   /* cl_khr_pci_bus_info */
                snprintf(o->pci, sizeof o->pci, "%04x:%02x:%02x.%x", pci[0] & 0xffff, pci[1] & 0xff, pci[2] & 0x1f, pci[3] & 7);
            else if (!a->GetDeviceInfo(devs[d], 0x4037, sizeof topo, topo, NULL) && *(unsigned *)topo == 1)   /* AMD topology */
                snprintf(o->pci, sizeof o->pci, "0000:%02x:%02x.%x", topo[21], topo[22] & 0x1f, topo[23] & 7);
            if (has(pname, "amd") || has(pname, "rocm")) { a->GetDeviceInfo(devs[d], 0x4038, sizeof board - 1, board, NULL); cl_trim(board); }   /* CL_DEVICE_BOARD_NAME_AMD */
            /* 4.0: only names (and the kernel's read-only GC major for the card's PCI address) are read here - no context, queue or
               program on ROCm + RDNA4 before the user chose (see cl_open) */
            o->rocm_rdna4 = gb_rocm_rdna4_match(pname, pvend, pver, dname, board, gb_rocm_gc_major(gb_rocm_sysfs_root(), o->pci));
            /* (fix round 4, ruling: one rule for all ROCm) a ROCm context starts ROCr on every AMD card, so ROCm's OpenCL device on
               any card is asked about too when an RDNA4 card (or one that cannot be told) is in the PC; listing these names stays allowed */
            if (!o->rocm_rdna4 && gb_rocm_platform(pname, pvend, pver) && gb_rocm_any_rdna4()) o->rocm_rdna4 = 1;
            n++;
        }
    }
    if (!n) snprintf(why, wn, "OpenCL found no device");
    return n;
}

/* ---------------------------------------------------------------- context */
struct gb_ctx {
    cl_api *a;
    cl_h plat, dev, ctx, q, prog[2];
    int compare;                /* opened by the GPU Compute comparison (gb_ops.compare); 0 = everything below is off (GPU Burnin) */
    cl_h qfast;                 /* comparison: a second queue WITHOUT profiling (NULL: use q): launch round trip, Rusticl */
    cl_h tq;                    /* the queue the timed kernels go to: q (timed by the driver's event times), or qfast when host_timed */
    int host_timed;             /* Rusticl: kernels timed on the host, from the first one queued to the last one finished */
    double t0;                  /* host_timed: when the first kernel of this run was queued */
    cl_h bh;                    /* Rusticl transfers: the host-memory side (CL_MEM_ALLOC_HOST_PTR), NULL = plain read / write */
    int is_amd, is_rusticl;     /* AMD's ROCm OpenCL / Mesa's Rusticl (from the column label) */
    int tune[2];                /* how program [fp64] was built for the comparison on AMD's compiler: GKT_* bits (gpu_kernels.h) */
    int xfer_pinned;            /* an upload / download ran through bh in this column (for the note) */
    int xfer_refused;           /* the driver refused the copy through bh; read / write was used (for the note) */
    char refused[160], note[480];   /* refused: what the driver said the first time it refused a tuned build */
    cl_h k_gemm, k_fma, k_copy, k_cmp, k_tick;
    cl_h k_gemmb;               /* GPU Burnin's register-blocked gemm_b (gpu_kernels.h); NULL when the driver did not give it */
    cl_h ba, bb, bc, bref, bcnt;
    int dead, kind, prec, variant, ready, built_fp64, has_fp64;
    size_t n, es, bytes, nthreads;
    long prep_wrong, ticks;
    unsigned seed, gx;
    void *host, *ha, *hb;
    int verified;
    char err[240];
    /* 4.1 */
    int has_fp16;               /* the device lists cl_khr_fp16 */
    cl_h prog_h2, k_h2;         /* the FP16 multiply-add chain's own program (fma_h2), NULL until used */
    int xfer_n, xfer_copies;    /* uploads / downloads run in this column, and how many of them as GPU copies (gb_ops.xfer) */
    double ref_s;               /* gb_ops.ref_secs: wall seconds of the last GK_GEMM prep's reference multiply, 0 = not known */
};

static void seterr(gb_ctx *c, int e, const char *what) { snprintf(c->err, sizeof c->err, "%s failed (OpenCL error %d)", what, e); }

static int cl_open(gb_ctx **cp, const gb_info *d, int so, char *why, size_t wn)
{
    cl_api *a = &g_cl;
    gb_ctx *c;
    int e = 0;
    if (gb_software_only(so) && !d->is_cpu) { snprintf(why, wn, "test mode: %.200s is not a CPU / software device, refused", d->device); return -1; }
    /* 4.0 (owner): ROCm OpenCL on an RDNA4 card has hung the GPU. Nothing is created on it - not a context, not a queue - until the
       user chose "carry on" (every caller asks first; this is the last line, so no path can skip the question) */
    if (d->rocm_rdna4 && gb_rocm_choice() != GB_ROCM_ALLOW) {
        gb_rocm_pending_set(gb_rocm_choice() == GB_ROCM_ASK);
        snprintf(why, wn, "%s", gb_rocm_choice() == GB_ROCM_AVOID ? "ROCm OpenCL on RDNA4 was not used (your choice: skip ROCm)"
                                                                  : "ROCm OpenCL on RDNA4 needs your choice first (it has hung the GPU on the author's PC before); nothing was opened");
        return -1;
    }
    if (!cl_bind()) { snprintf(why, wn, "%s", gb_hint[GB_OPENCL]); return -1; }
    if (d->index < 0 || d->index >= g_nslots) { snprintf(why, wn, "OpenCL device list is out of date"); return -1; }
    if (!(c = calloc(1, sizeof *c))) { snprintf(why, wn, "out of memory"); return -1; }
    c->a = a;
    c->plat = g_slots[d->index].plat;
    c->dev = g_slots[d->index].dev;
    {   /* FP64 only when the driver says so: CL_DEVICE_DOUBLE_FP_CONFIG non-zero or cl_khr_fp64 listed */
        uint64_t fp = 0;
        char ext[4096] = "";
        a->GetDeviceInfo(c->dev, 0x1032, sizeof fp, &fp, NULL);
        a->GetDeviceInfo(c->dev, 0x1030, sizeof ext - 1, ext, NULL);
        c->has_fp64 = fp != 0 || strstr(ext, "cl_khr_fp64") != NULL;
        c->has_fp16 = strstr(ext, "cl_khr_fp16") != NULL;   /* 4.1: the FP16 multiply-add chain */
    }
    c->ctx = a->CreateContext(NULL, 1, &c->dev, NULL, NULL, &e);
    if (!c->ctx || e) { snprintf(why, wn, "could not open the OpenCL device (error %d)", e); free(c); return -1; }
    c->q = a->CreateQueue(c->ctx, c->dev, 2, &e);   /* profiling on */
    if (!c->q || e) { snprintf(why, wn, "could not create an OpenCL queue (error %d)", e); a->ReleaseContext(c->ctx); free(c); return -1; }
    c->is_rusticl = strstr(d->label, "Rusticl") != NULL;
    c->is_amd = strstr(d->label, "(ROCm)") != NULL;
    c->tq = c->q;
    *cp = c;
    return 0;
}

static void cl_release(gb_ctx *c)
{
    cl_api *a = c->a;
    cl_h *m[] = { &c->ba, &c->bb, &c->bc, &c->bref, &c->bcnt, &c->bh };
    size_t i;
    if (!c->ready) return;
    if (!c->dead) for (i = 0; i < sizeof m / sizeof *m; i++) if (*m[i]) a->ReleaseMem(*m[i]);
    for (i = 0; i < sizeof m / sizeof *m; i++) *m[i] = NULL;
    free(c->host); free(c->ha); free(c->hb);
    c->host = c->ha = c->hb = NULL;
    c->ready = 0;
}

static void cl_close(gb_ctx *c)
{
    int i;
    if (!c) return;
    cl_release(c);
    if (!c->dead) {   /* a hung GPU may still be using these: leave them */
        cl_h *k[] = { &c->k_gemm, &c->k_fma, &c->k_copy, &c->k_cmp, &c->k_tick, &c->k_gemmb };
        for (i = 0; i < 6; i++) if (*k[i]) c->a->ReleaseKernel(*k[i]);
        for (i = 0; i < 2; i++) if (c->prog[i]) c->a->ReleaseProgram(c->prog[i]);
        if (c->k_h2) c->a->ReleaseKernel(c->k_h2);
        if (c->prog_h2) c->a->ReleaseProgram(c->prog_h2);
        if (c->qfast) c->a->ReleaseQueue(c->qfast);
        c->a->ReleaseQueue(c->q);
        c->a->ReleaseContext(c->ctx);
        free(c);
    }
}

static const char *cl_error(gb_ctx *c) { return c->err; }

/* gb_ops.compare: the caller is the GPU Compute comparison (called once, right after open) */
static void cl_compare(gb_ctx *c)
{
    cl_api *a = c->a;
    const char *tm = getenv("SRS_CL_TIMING");
    int e = 0;
    c->compare = 1;
    /* what is timed on the host uses a queue without profiling: a profiling queue makes the driver take GPU timestamps
       around every command */
    c->qfast = a->CreateQueue(c->ctx, c->dev, 0, &e);
    if (e && c->qfast) a->ReleaseQueue(c->qfast);
    if (e) c->qfast = NULL;
    /* Rusticl reads two GPU timestamp queries back for every command of a profiling queue and waits for each, so a
       run of many short kernels (matrix multiply + its check, over and over) spent about as long waiting between
       kernels as computing. There the kernels go to the plain queue and the run is timed on the host, which can only
       make a speed look lower, never higher. Other drivers keep the driver's event times (SRS_CL_TIMING=host / events
       forces one or the other, for comparing). */
    c->host_timed = c->qfast && (tm && !strcmp(tm, "host") ? 1 : tm && !strcmp(tm, "events") ? 0 : c->is_rusticl);
    c->tq = c->host_timed ? c->qfast : c->q;
}

static int build(gb_ctx *c, int fp64)
{
    cl_api *a = c->a;
    char *src = NULL;
    const char *sp;
    int e = 0, rc = GBP_ERROR;
    cl_h *k[] = { &c->k_gemm, &c->k_fma, &c->k_copy, &c->k_cmp, &c->k_tick, &c->k_gemmb };
    static const char *const kn[] = { "gemm_r", "fma_r", "copy_u4", "cmp_u32", "tick" };
    int i;
    if (c->prog[fp64] && c->built_fp64 == fp64 + 1) return GBP_OK;
    for (i = 0; i < 6; i++) if (*k[i]) { a->ReleaseKernel(*k[i]); *k[i] = NULL; }
    c->built_fp64 = 0;   /* no kernel is loaded now: a failure below must not look like a finished build */
    if (!c->prog[fp64]) {
        /* AMD's ROCm OpenCL, for the GPU Compute comparison: the FP32 kernels are built for 64-wide waves, as the Vulkan
           driver builds its compute shaders (gpu_kernels.h, GK_WAVE64_OPT; -Wf, hands an option to ROCm's compiler front
           end), and from the hinted text. Not FP64. The option and the hinted text are tried independently (gk_try), down
           to the plain text without the option, so a hint can never cost a column; the first refusal is kept for the "how
           it ran" line. Every other driver in the comparison: one try (no hint in the text is for it). Every other caller
           (GPU Burnin): the plain text, no option, one try - exactly the build before 2.6. */
        int tuned = c->compare && c->is_amd;
        int w64 = tuned && !fp64 && c->variant != GV_FAST && gk_want_wave64(), t, opt = 0, plain = !c->compare, fails = 0;
        for (t = 0; !c->prog[fp64] && (tuned ? gk_try(t, w64, &opt, &plain) : t == 0); t++) {
            free(src);
            if (!(src = gk_source(GKD_OPENCL, fp64, plain))) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
            sp = src;
            e = 0;
            c->prog[fp64] = a->CreateProgram(c->ctx, 1, &sp, NULL, &e);
            if (!c->prog[fp64] || e) { seterr(c, e, "creating the program"); c->prog[fp64] = NULL; goto out; }
            if ((e = a->BuildProgram(c->prog[fp64], 1, &c->dev, opt ? "-Wf," GK_WAVE64_OPT : "", NULL, NULL))) {
                char log[400] = "";
                size_t ll;
                if (a->GetBuildInfo(c->prog[fp64], c->dev, 0x1183, sizeof log - 1, log, NULL)) log[0] = 0;
                log[sizeof log - 1] = 0;
                for (ll = strlen(log); ll && (log[ll - 1] == '\n' || log[ll - 1] == ' ' || log[ll - 1] == '\r'); ll--) log[ll - 1] = 0;
                if (log[0]) snprintf(c->err, sizeof c->err, "the OpenCL kernel did not build (OpenCL error %d): %.170s", e, log);
                else snprintf(c->err, sizeof c->err, "the OpenCL kernel did not build (OpenCL error %d; the driver gave no build log)", e);
                a->ReleaseProgram(c->prog[fp64]);
                c->prog[fp64] = NULL;
                fails++;
                if (tuned && !c->refused[0]) snprintf(c->refused, sizeof c->refused, "%.150s", c->err);
            }
        }
        if (!c->prog[fp64]) goto out;
        if (tuned) c->tune[fp64] = gk_tune_bits(w64, opt, plain);
        if (fails) c->err[0] = 0;   /* what an earlier try said is not this context's last error */
    }
    for (i = 0; i < 5; i++) {
        *k[i] = a->CreateKernel(c->prog[fp64], kn[i], &e);
        if (!*k[i] || e) { seterr(c, e, "finding a kernel"); goto out; }
    }
    /* optional: without it GPU Burnin uses gemm_r (bench_gpuburn.c falls back on GBP_UNSUPPORTED) */
    c->k_gemmb = a->CreateKernel(c->prog[fp64], "gemm_b", &e);
    if (e) { if (c->k_gemmb) a->ReleaseKernel(c->k_gemmb); c->k_gemmb = NULL; }
    c->built_fp64 = fp64 + 1;
    rc = GBP_OK;
out:
    free(src);
    return rc;
}

/* 4.1: the FP16 multiply-add chain (fma_h2, gpu_kernels.h), a program of its own, built only for that test: a device without
   cl_khr_fp16 or a compiler that refuses it costs only that cell (GBP_UNSUPPORTED with the reason). On AMD's ROCm OpenCL, for the
   comparison, 64 wide like the FP32 kernels (the option and the loop hint tried independently, gk_try); elsewhere one try */
static int build_h2(gb_ctx *c)
{
    cl_api *a = c->a;
    char *src = NULL, last[200] = "";
    const char *sp;
    int e = 0, t, opt = 0, plain = !c->compare, tuned = c->compare && c->is_amd, w64 = tuned && gk_want_wave64();
    if (c->k_h2) return GBP_OK;
    if (!c->has_fp16) { snprintf(c->err, sizeof c->err, "%s", GB_FMA16_NA_CL_EXT); return GBP_UNSUPPORTED; }
    for (t = 0; !c->prog_h2 && (tuned ? gk_try(t, w64, &opt, &plain) : t == 0); t++) {
        free(src);
        if (!(src = gk_source_h2(GKD_OPENCL, plain))) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
        sp = src;
        e = 0;
        c->prog_h2 = a->CreateProgram(c->ctx, 1, &sp, NULL, &e);
        if (!c->prog_h2 || e) { seterr(c, e, "creating the FP16 program"); c->prog_h2 = NULL; free(src); return GBP_ERROR; }
        if ((e = a->BuildProgram(c->prog_h2, 1, &c->dev, opt ? "-Wf," GK_WAVE64_OPT : "", NULL, NULL))) {
            char log[300] = "";
            size_t ll;
            if (a->GetBuildInfo(c->prog_h2, c->dev, 0x1183, sizeof log - 1, log, NULL)) log[0] = 0;
            log[sizeof log - 1] = 0;
            for (ll = strlen(log); ll && (log[ll - 1] == '\n' || log[ll - 1] == ' ' || log[ll - 1] == '\r'); ll--) log[ll - 1] = 0;
            snprintf(last, sizeof last, "OpenCL error %d%s%.150s", e, log[0] ? ": " : "", log);   /* the last, plainest try's */
            a->ReleaseProgram(c->prog_h2);
            c->prog_h2 = NULL;
        }
    }
    free(src);
    if (!c->prog_h2) {
        char w[60];
        snprintf(w, sizeof w, GB_FMA16_NA_REFUSED_FMT, "the OpenCL compiler");
        snprintf(c->err, sizeof c->err, "%s (%.170s)", w, last);
        return GBP_UNSUPPORTED;
    }
    c->k_h2 = a->CreateKernel(c->prog_h2, "fma_h2", &e);
    if (!c->k_h2 || e) { if (c->k_h2) a->ReleaseKernel(c->k_h2); c->k_h2 = NULL; seterr(c, e, "finding the FP16 kernel"); return GBP_ERROR; }
    return GBP_OK;
}

static int mk(gb_ctx *c, cl_h *m, size_t n)
{
    int e = 0;
    *m = c->a->CreateBuffer(c->ctx, 1, n, NULL, &e);   /* read-write */
    if (!*m || e) { char b[64]; snprintf(b, sizeof b, "getting %.0f MB of device memory", (double)n / 1e6); seterr(c, e, b); *m = NULL; return GBP_ERROR; }
    return GBP_OK;
}

static int wr(gb_ctx *c, cl_h m, const void *p, size_t n)
{
    int e = c->a->WriteBuffer(c->q, m, 1, 0, n, p, 0, NULL, NULL);
    if (e) { seterr(c, e, "copying to the device"); return GBP_ERROR; }
    return GBP_OK;
}

static int rd(gb_ctx *c, void *p, cl_h m, size_t n)
{
    int e = c->a->ReadBuffer(c->q, m, 1, 0, n, p, 0, NULL, NULL);
    if (e) { seterr(c, e, "copying from the device"); return GBP_ERROR; }
    return GBP_OK;
}

static int setarg(gb_ctx *c, cl_h k, unsigned i, size_t sz, const void *v)
{
    int e;
    if (!k) { snprintf(c->err, sizeof c->err, "a kernel was not loaded (internal error); the run was ended"); return GBP_ERROR; }
    e = c->a->SetKernelArg(k, i, sz, v);
    if (e) { seterr(c, e, "setting a kernel argument"); return GBP_ERROR; }
    return GBP_OK;
}

static int enq_q(gb_ctx *c, cl_h q, cl_h k, size_t gx, size_t gy, size_t lx, size_t ly, cl_h *ev)
{
    size_t g[2] = { gx, gy }, l[2] = { lx, ly };
    int e;
    if (!k) { snprintf(c->err, sizeof c->err, "a kernel was not loaded (internal error); the run was ended"); return GBP_ERROR; }
    e = c->a->NDRange(q, k, gy > 1 ? 2 : 1, NULL, g, lx ? l : NULL, 0, NULL, ev);
    if (e) { seterr(c, e, "starting a kernel"); return GBP_ERROR; }
    return GBP_OK;
}

static int enq(gb_ctx *c, cl_h k, size_t gx, size_t gy, size_t lx, size_t ly, cl_h *ev) { return enq_q(c, c->tq, k, gx, gy, lx, ly, ev); }

/* wait for the last event of queue q; the GPU gets WATCHDOG_S seconds, then the run ends and nothing is freed.
   spin = 1 (launch round trip, host-timed transfers): no sleep between the questions for the first GB_SPIN_S seconds */
static int wait_ev_q(gb_ctx *c, cl_h q, cl_h ev, int spin)
{
    double t0 = now_s(), el;
    c->a->Flush(q);
    for (;;) {
        int st = 1, e = c->a->GetEventInfo(ev, 0x11D3, sizeof st, &st, NULL);
        struct timespec d = { 0, 100000 };
        if (e) { seterr(c, e, "the GPU"); return GBP_LOST; }
        if (st == 0) return GBP_OK;
        if (st < 0) { seterr(c, st, "the GPU work"); return GBP_LOST; }
        el = now_s() - t0;
        if (el > WATCHDOG_S) {
            c->dead = 1;
            snprintf(c->err, sizeof c->err, "the GPU did not finish its work within %.0f s; the run was ended and the GPU left alone", WATCHDOG_S);
            return GBP_HUNG;
        }
        if (spin && el < GB_SPIN_S) gb_cpu_relax(); else nanosleep(&d, NULL);
    }
}

static int wait_ev(gb_ctx *c, cl_h ev) { return wait_ev_q(c, c->tq, ev, c->host_timed); }

/* what the comparison shows under the column (gb_ops.note) */
static const char *cl_note(gb_ctx *c)
{
    size_t l;
    gk_tune_note(c->note, sizeof c->note, c->tune[0], c->tune[1], c->refused);
    l = strlen(c->note);
    if (c->host_timed) snprintf(c->note + l, sizeof c->note - l, "%stimed on the host, on a queue without profiling", l ? "; " : "");
    l = strlen(c->note);
    if (c->xfer_pinned) snprintf(c->note + l, sizeof c->note - l, "%supload / download are GPU copies from / to a system-memory buffer, as in the Vulkan test", l ? "; " : "");
    l = strlen(c->note);
    if (c->xfer_refused) snprintf(c->note + l, sizeof c->note - l, "%sthe driver refused the GPU copy from / to a system-memory buffer; upload / download used plain read / write", l ? "; " : "");
    return c->note;
}

static int span(gb_ctx *c, cl_h first, cl_h last, double *secs)
{
    uint64_t t0 = 0, t1 = 0;
    int rc = wait_ev(c, last), e;
    if (rc) return rc;
    if (c->host_timed) { *secs = now_s() - c->t0; return GBP_OK; }   /* c->t0: set where the run queued its first kernel */
    e = c->a->GetEventProfiling(first, 0x1282, sizeof t0, &t0, NULL);
    e |= c->a->GetEventProfiling(last, 0x1283, sizeof t1, &t1, NULL);
    if (e || t1 < t0) { seterr(c, e ? e : -1, "timing"); return GBP_ERROR; }
    *secs = (double)(t1 - t0) * 1e-9;
    return GBP_OK;
}

/* release an event unless the GPU was given up (then nothing is touched again) */
static void rel_ev(gb_ctx *c, cl_h ev)
{
    if (ev && !c->dead) c->a->ReleaseEvent(ev);
}

static double half_to_d(uint16_t h)
{
    int e = (h >> 10) & 31, m = h & 1023;
    double v = e == 0 ? m / 1024.0 / 16384.0 : (1.0 + m / 1024.0) * (e >= 15 ? (double)(1u << (e - 15)) : 1.0 / (double)(1u << (15 - e)));
    return (h & 0x8000) ? -v : v;
}

static double mget(const void *m, size_t i, size_t es)
{
    if (es == 8) return ((const double *)m)[i];
    if (es == 2) return half_to_d(((const uint16_t *)m)[i]);
    return (double)((const float *)m)[i];
}


/* one GEMM into dst; ev (may be NULL) receives its event */
static int gemm_once(gb_ctx *c, cl_h dst, cl_h *ev)
{
    int nn = (int)c->n;
    if (c->variant == GV_LIB) {
        cl_api *a = c->a;
        int s;
        size_t n = c->n;
        if (c->prec == GP_FP64) s = a->BlastD(101, 111, 111, n, n, n, 1.0, c->ba, 0, n, c->bb, 0, n, 0.0, dst, 0, n, &c->tq, ev);
        else if (c->prec == GP_FP16) s = a->BlastH(101, 111, 111, n, n, n, 0x3C00, c->ba, 0, n, c->bb, 0, n, 0, dst, 0, n, &c->tq, ev);
        else s = a->BlastS(101, 111, 111, n, n, n, 1.0f, c->ba, 0, n, c->bb, 0, n, 0.0f, dst, 0, n, &c->tq, ev);
        if (s) { snprintf(c->err, sizeof c->err, "CLBlast failed (status %d)", s); return GBP_ERROR; }
        return GBP_OK;
    }
    if (c->variant == GV_FAST) {   /* n/64 x n/64 work-groups of 16 x 16 */
        if (setarg(c, c->k_gemmb, 0, sizeof(cl_h), &c->ba) || setarg(c, c->k_gemmb, 1, sizeof(cl_h), &c->bb) ||
            setarg(c, c->k_gemmb, 2, sizeof(cl_h), &dst) || setarg(c, c->k_gemmb, 3, sizeof nn, &nn)) return GBP_ERROR;
        return enq(c, c->k_gemmb, c->n / 4, c->n / 4, 16, 16, ev);
    }
    if (setarg(c, c->k_gemm, 0, sizeof(cl_h), &c->ba) || setarg(c, c->k_gemm, 1, sizeof(cl_h), &c->bb) ||
        setarg(c, c->k_gemm, 2, sizeof(cl_h), &dst) || setarg(c, c->k_gemm, 3, sizeof nn, &nn)) return GBP_ERROR;
    return enq(c, c->k_gemm, c->n, c->n, 16, 16, ev);
}

static int cmp_once(gb_ctx *c, cl_h x, cl_h y, unsigned words, cl_h *ev)
{
    size_t g = (size_t)(words / 256 + 1);
    if (g > 1024) g = 1024;
    if (setarg(c, c->k_cmp, 0, sizeof(cl_h), &x) || setarg(c, c->k_cmp, 1, sizeof(cl_h), &y) ||
        setarg(c, c->k_cmp, 2, sizeof(cl_h), &c->bcnt) || setarg(c, c->k_cmp, 3, sizeof words, &words)) return GBP_ERROR;
    return enq(c, c->k_cmp, g * 256, 1, 256, 1, ev);
}

static int cl_prep(gb_ctx *c, int kind, int prec, int variant, size_t n, double *work, unsigned *maxreps)
{
    int rc = GBP_ERROR;
    uint32_t zero[16] = { 0 };
    cl_release(c);
    c->kind = kind; c->prec = prec; c->variant = variant; c->prep_wrong = 0; c->verified = 0; c->seed = 0; c->err[0] = 0;
    *work = 0; *maxreps = 1;
    if (c->dead) { snprintf(c->err, sizeof c->err, "the GPU stopped answering earlier in this run"); return GBP_LOST; }
    if (variant == GV_MX || variant == GV_OWN_MX) { snprintf(c->err, sizeof c->err, "%s", GB_MX_NA_OPENCL); return GBP_UNSUPPORTED; }   /* 4.1: never the own kernel under that name; 4.2: both matrix-unit rows, before any build */
    c->ref_s = 0;
    c->ready = 1;
    switch (kind) {
    case GK_GEMM: {
        size_t es = prec == GP_FP64 ? 8 : prec == GP_FP16 ? 2 : 4, bytes, k;
        int t;
        double s;
        cl_h ev = NULL;
        if (prec == GP_INT32) { rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_OWN && prec == GP_FP16) { snprintf(c->err, sizeof c->err, "FP16 is measured through CLBlast only"); rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_FAST && prec != GP_FP32 && prec != GP_FP64) { snprintf(c->err, sizeof c->err, "the register-blocked kernel is for FP32 and FP64 only"); rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_LIB && !c->a->have_blast) { snprintf(c->err, sizeof c->err, "CLBlast is not installed"); rc = GBP_UNSUPPORTED; break; }
        if (prec == GP_FP64 && !c->has_fp64) { snprintf(c->err, sizeof c->err, "this OpenCL driver has no FP64 (double precision)"); rc = GBP_UNSUPPORTED; break; }
        if ((rc = build(c, prec == GP_FP64))) break;
        if (variant == GV_FAST && !c->k_gemmb) { snprintf(c->err, sizeof c->err, "the register-blocked kernel did not load"); rc = GBP_UNSUPPORTED; break; }
        if (variant == GV_FAST) { n = n / 64 * 64; if (n < 64) n = 64; }
        n = n / 16 * 16;
        if (n < 16) n = 16;
        if (prec == GP_FP16 && n > GK_FILL_FP16_MAX) n = GK_FILL_FP16_MAX;   /* 4.1: was 2048 (gpu_fill.h: exact up to 8192) */
        bytes = n * n * es;
        c->n = n; c->es = es; c->bytes = bytes;
        if ((rc = mk(c, &c->ba, bytes)) || (rc = mk(c, &c->bb, bytes)) || (rc = mk(c, &c->bc, bytes)) || (rc = mk(c, &c->bref, bytes)) || (rc = mk(c, &c->bcnt, 64))) break;
        c->ha = malloc(bytes); c->hb = malloc(bytes); c->host = malloc(bytes);
        if (!c->ha || !c->hb || !c->host) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        gk_fill(c->ha, n, es, 0);   /* 4.1: gpu_fill.h (pattern A up to 4096, B above: FP16 stays exact) */
        gk_fill(c->hb, n, es, 1);
        if ((rc = wr(c, c->ba, c->ha, bytes)) || (rc = wr(c, c->bb, c->hb, bytes))) break;
        {
            double t0 = now_s();   /* 4.1: the reference multiply's wall time, submit to finished (gb_ops.ref_secs) */
            if ((rc = gemm_once(c, c->bref, &ev))) break;
            rc = span(c, ev, ev, &s);
            rel_ev(c, ev);
            if (rc) break;
            c->ref_s = now_s() - t0;
        }
        if ((rc = rd(c, c->host, c->bref, bytes))) break;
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
        if (variant != GV_OWN) { rc = GBP_UNSUPPORTED; break; }
        if (fp64 && !c->has_fp64) { snprintf(c->err, sizeof c->err, "this OpenCL driver has no FP64 (double precision)"); rc = GBP_UNSUPPORTED; break; }
        if ((rc = prec == GP_FP16 ? build_h2(c) : build(c, fp64))) break;   /* 4.1: FP16 = packed pairs, its own program */
        c->gx = (unsigned)(n ? n : 1024);
        c->nthreads = (size_t)c->gx * 64;
        if ((rc = mk(c, &c->ba, c->nthreads * (fp64 ? 8 : 4)))) break;
        c->host = malloc(c->nthreads * (fp64 ? 8 : 4));   /* FP16: one float per thread */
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
        if ((rc = build(c, 0))) break;
        c->bytes = bytes;
        if ((rc = mk(c, &c->ba, bytes)) || (rc = mk(c, &c->bb, bytes)) || (rc = mk(c, &c->bcnt, 64))) break;
        c->host = malloc(bytes);
        if (!c->host) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        w = c->host;
        for (i = 0; i < bytes / 4; i++) w[i] = (uint32_t)i * 2654435761u + MEM_SEED;
        if ((rc = wr(c, c->ba, c->host, bytes))) break;
        *work = 2.0 * (double)bytes;
        *maxreps = 256;
        rc = GBP_OK;
        break;
    }
    case GK_UPLOAD: case GK_DOWNLOAD: {
        size_t i, bytes = n / 16384 * 16384;
        uint32_t *w;
        const char *xe;
        if (bytes < 16384) bytes = 16384;
        c->bytes = bytes;
        if ((rc = mk(c, &c->ba, bytes))) break;
        /* Rusticl: clEnqueueWriteBuffer / ReadBuffer copy on the CPU into and out of mapped video memory (reading it back is
           very slow), where the Vulkan test and the other runtimes let the GPU copy between host memory and video memory.
           So on Rusticl the transfer is that same GPU copy: a host-memory buffer (CL_MEM_ALLOC_HOST_PTR: Rusticl keeps it in
           system memory) and clEnqueueCopyBuffer. Only there: on a driver that put such a buffer in video memory this would
           time a copy inside the card. SRS_CL_XFER=plain keeps read / write. */
        if (c->compare && c->is_rusticl && c->a->CopyBuffer && !((xe = getenv("SRS_CL_XFER")) && !strcmp(xe, "plain"))) {
            int e = 0;
            c->bh = c->a->CreateBuffer(c->ctx, 1 | (1 << 4), bytes, NULL, &e);   /* read-write | CL_MEM_ALLOC_HOST_PTR */
            if (!c->bh || e) { if (c->bh) c->a->ReleaseMem(c->bh); c->bh = NULL; }
        }
        c->host = malloc(bytes);
        c->ha = calloc(1, bytes);   /* zeros: the check reads into it, so it cannot pass on what was there before */
        if (!c->host || !c->ha) { snprintf(c->err, sizeof c->err, "out of memory"); rc = GBP_ERROR; break; }
        w = c->host;
        for (i = 0; i < bytes / 4; i++) w[i] = (uint32_t)i * 2654435761u + MEM_SEED;
        if (kind == GK_DOWNLOAD && (rc = wr(c, c->ba, c->host, bytes))) break;
        /* the host-memory side: the pattern to send (upload), or zeros to be overwritten by what comes back (download) */
        if (c->bh && (rc = wr(c, c->bh, kind == GK_UPLOAD ? c->host : c->ha, bytes))) break;
        *work = (double)bytes;
        *maxreps = 256;
        rc = GBP_OK;
        break;
    }
    case GK_LATENCY:
        if ((rc = build(c, 0)) || (rc = mk(c, &c->ba, 64)) || (rc = wr(c, c->ba, zero, 64))) break;
        c->ticks = 0;
        *maxreps = 20000;
        rc = GBP_OK;
        break;
    default: rc = GBP_UNSUPPORTED;
    }
    if (rc) { if (c->dead) c->ready = 0; else cl_release(c); }
    return rc;
}

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int cl_run(gb_ctx *c, unsigned reps, double *secs, long *wrong)
{
    cl_api *a = c->a;
    unsigned i;
    int rc;
    uint32_t zero[16] = { 0 };
    *wrong = 0;
    if (!c->ready) return GBP_ERROR;
    if (c->dead) return GBP_LOST;
    switch (c->kind) {
    case GK_GEMM: {
        unsigned words = (unsigned)(c->bytes / 4);
        cl_h first = NULL, last = NULL, mark = NULL;
        uint32_t v = 0;
        if ((rc = wr(c, c->bcnt, zero, 64))) return rc;
        if (!reps) return GBP_OK;
        /* CLBlast hands back the event of its LAST internal kernel, so its GEMM is timed from a marker put in the
           queue before it (the queue runs in order) */
        c->t0 = now_s();
        if (c->variant == GV_LIB && !c->host_timed && a->Marker && a->Marker(c->q, 0, NULL, &mark)) mark = NULL;
        for (i = 0; i < reps && !rc; i++) {
            rc = gemm_once(c, c->bc, i == 0 && !mark ? &first : NULL);
            if (!rc) rc = cmp_once(c, c->bc, c->bref, words, i + 1 == reps ? &last : NULL);
        }
        if (!rc) rc = span(c, mark ? mark : first, last, secs);   /* first: the GEMM; last: the compare */
        rel_ev(c, mark); rel_ev(c, first); rel_ev(c, last);
        if (rc) return rc;
        if ((rc = rd(c, &v, c->bcnt, 4))) return rc;
        *wrong = (long)v + c->prep_wrong;
        c->prep_wrong = 0;
        return GBP_OK;
    }
    case GK_FMA: {
        int fp64 = c->prec == GP_FP64;
        unsigned seed = ++c->seed, nn = (unsigned)c->nthreads, g, k;
        float mf[4] = { 2.0f, 1.0f, 0.5f, -0.5f };
        double md[4] = { 2.0, 1.0, 0.5, -0.5 };
        cl_h ev = NULL, kf = c->prec == GP_FP16 ? c->k_h2 : c->k_fma;   /* 4.1: fma_h2 takes the FP32 arguments, its own check */
        size_t as = fp64 ? 8 : 4;
        uint32_t nv = c->prec == GP_FP16 ? 16 : 8, mask = c->prec == GP_FP16 ? 63 : 255;
        int e = 0;
        e |= setarg(c, kf, 0, sizeof(cl_h), &c->ba);
        for (i = 0; i < 4; i++) e |= setarg(c, kf, 1 + i, as, fp64 ? (const void *)&md[i] : (const void *)&mf[i]);
        e |= setarg(c, kf, 5, sizeof reps, &reps) | setarg(c, kf, 6, sizeof seed, &seed) | setarg(c, kf, 7, sizeof nn, &nn);
        if (e) return GBP_ERROR;
        c->t0 = now_s();
        if ((rc = enq(c, kf, (size_t)c->gx * 64, 1, 64, 1, &ev)) || (rc = span(c, ev, ev, secs))) { rel_ev(c, ev); return rc; }
        rel_ev(c, ev);
        if ((rc = rd(c, c->host, c->ba, c->nthreads * as))) return rc;
        for (g = 0; g < nn; g++) {
            uint32_t sum = 0;
            static const uint32_t km[16] = { 1, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53 };   /* as gpuburn_vk.c's k_mul */
            double got = fp64 ? ((const double *)c->host)[g] : (double)((const float *)c->host)[g];
            for (k = 0; k < nv; k++) sum += (k ? g * km[k] + k : g + seed) & mask;
            if (got != (double)sum) (*wrong)++;
        }
        return GBP_OK;
    }
    case GK_COPY: {
        unsigned n4 = (unsigned)(c->bytes / 16), words = (unsigned)(c->bytes / 4);
        size_t g = n4 / 256 + 1;
        cl_h first = NULL, last = NULL;
        uint32_t v = 0;
        if (g > 4096) g = 4096;
        if ((rc = wr(c, c->bcnt, zero, 64))) return rc;
        if (setarg(c, c->k_copy, 0, sizeof(cl_h), &c->ba) || setarg(c, c->k_copy, 1, sizeof(cl_h), &c->bb) || setarg(c, c->k_copy, 2, sizeof n4, &n4)) return GBP_ERROR;
        c->t0 = now_s();
        for (i = 0; i < reps && !rc; i++) rc = enq(c, c->k_copy, g * 256, 1, 256, 1, i == 0 ? &first : NULL);
        if (!rc) rc = cmp_once(c, c->ba, c->bb, words, &last);
        if (!rc) rc = span(c, first ? first : last, last, secs);
        rel_ev(c, first); rel_ev(c, last);
        if (rc) return rc;
        if ((rc = rd(c, &v, c->bcnt, 4))) return rc;
        *wrong = (long)v;
        return GBP_OK;
    }
    case GK_UPLOAD: case GK_DOWNLOAD: {
        double t0;
        if (c->bh) {   /* Rusticl: GPU copies between the host-memory buffer and video memory, timed on the host to the end of the last one */
            cl_h q = c->qfast ? c->qfast : c->q, ev = NULL, src = c->kind == GK_UPLOAD ? c->bh : c->ba, dst = c->kind == GK_UPLOAD ? c->ba : c->bh;
            int e = 0;
            if (!reps) return GBP_OK;
            t0 = now_s();
            for (i = 0; i < reps && !e; i++) e = a->CopyBuffer(q, src, dst, 0, 0, c->bytes, 0, NULL, i + 1 == reps ? &ev : NULL);
            if (e && i == 1 && !c->verified) {
                /* the driver refused the very first copy of this workload (nothing is queued, nothing was timed): the
                   plain read / write below instead, so the row is not lost. Both buffers still hold what prep put there */
                a->ReleaseMem(c->bh); c->bh = NULL;
                c->xfer_refused = 1;
                goto plain_xfer;
            }
            if (e || !ev) { rel_ev(c, ev); seterr(c, e, "copying"); return GBP_ERROR; }
            rc = wait_ev_q(c, q, ev, 1);
            *secs = now_s() - t0;
            rel_ev(c, ev);
            if (rc) return rc;
            c->xfer_pinned = 1;
            c->xfer_n++; c->xfer_copies++;
            if (!c->verified) {   /* once per workload, through the other path (a blocking read): what arrived is what was sent */
                c->verified = 1;
                if ((rc = rd(c, c->ha, c->kind == GK_UPLOAD ? c->ba : c->bh, c->bytes))) return rc;
                if (memcmp(c->ha, c->host, c->bytes)) *wrong = 1;
            }
            return GBP_OK;
        }
plain_xfer:
        t0 = now_s();
        for (i = 0; i < reps; i++) if ((rc = c->kind == GK_UPLOAD ? wr(c, c->ba, c->host, c->bytes) : rd(c, c->ha, c->ba, c->bytes))) return rc;
        *secs = now_s() - t0;
        c->xfer_n++;
        if (!c->verified) {
            c->verified = 1;
            if (c->kind == GK_UPLOAD && (rc = rd(c, c->ha, c->ba, c->bytes))) return rc;
            if (memcmp(c->ha, c->host, c->bytes)) *wrong = 1;
        }
        return GBP_OK;
    }
    case GK_LATENCY: {
        double *lat = malloc((reps ? reps : 1) * sizeof *lat);
        uint32_t v = 0;
        cl_h ev = NULL, ql;
        if (!lat) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
        if (setarg(c, c->k_tick, 0, sizeof(cl_h), &c->ba)) { free(lat); return GBP_ERROR; }
        /* one round trip = start the kernel, then know on the host that it has finished. On the queue without profiling, and
           without sleeping between the "finished?" questions (wait_ev_q, spin). What prep put in the counter went through a
           blocking write, so it is in place */
        ql = c->qfast ? c->qfast : c->q;
        for (i = 0; i < reps; i++) {
            double t0 = now_s();
            ev = NULL;
            if ((rc = enq_q(c, ql, c->k_tick, 1, 1, 0, 0, &ev)) || (rc = wait_ev_q(c, ql, ev, 1))) { rel_ev(c, ev); free(lat); return rc; }
            rel_ev(c, ev);
            lat[i] = now_s() - t0;
            c->ticks++;
        }
        if (reps) { qsort(lat, reps, sizeof *lat, cmp_d); *secs = lat[reps / 2]; }
        free(lat);
        if ((rc = rd(c, &v, c->ba, 4))) return rc;
        if (v != (uint32_t)c->ticks) *wrong = 1;
        return GBP_OK;
    }
    }
    return GBP_ERROR;
}

/* 4.1: gb_ops.ref_secs / .xfer. Transfers: "copy" when every upload / download of this column was a GPU copy through the system-memory
   buffer (Rusticl, see cl_prep), "plain" when they were blocking read / write from malloc'd memory (every other driver - ROCm's too:
   its 4.0 way, unchanged, since the 2026-12-11 quiet-PC run measured it at 98-99 % of Vulkan), "" before any ran. A column where the
   driver refused the copy part of the time counts as "plain" (it was not all copies) */
static double cl_ref_secs(gb_ctx *c) { return c->ref_s; }
static const char *cl_xfer(gb_ctx *c) { return !c->xfer_n ? "" : c->xfer_copies == c->xfer_n ? "copy" : "plain"; }

const gb_ops gb_opencl = { GB_OPENCL, cl_available, cl_list, cl_open, cl_close, cl_prep, cl_run, cl_release, cl_error, cl_note, cl_compare, cl_ref_secs, cl_xfer };

#else   /* not 64-bit Linux */
int gb_cl_bind_check(char *d, size_t n) { snprintf(d, n, "64-bit Linux only"); return -1; }
static int na_av(char *h, size_t n) { if (h) snprintf(h, n, "64-bit Linux only"); return 0; }
static int na_list(gb_info *o, int m, char *w, size_t n) { (void)o; (void)m; if (w) snprintf(w, n, "64-bit Linux only"); return -1; }
const gb_ops gb_opencl = { GB_OPENCL, na_av, na_list, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
#endif
