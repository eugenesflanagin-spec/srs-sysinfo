/* tests/gpu_stub.c - a FAKE GPU runtime for tests/gpu-stub-test.sh. It stands in for libcuda / libamdhip64, libnvrtc /
 * libhiprtc, libcublas / libhipblas, libOpenCL and libclblast all at once (one file, every symbol), so the HIP, CUDA and
 * OpenCL back ends of GPU Burnin and the GPU Compute comparison (gpuburn_rt.c, gpuburn_cl.c) can be driven end to end
 * WITHOUT a GPU, a driver or a compiler.
 *
 * "Device memory" is ordinary host memory. The kernels the back end asks for (gemm_r, fma_r, copy_u4, cmp_u32, tick) are
 * carried out on the host, so every result checks out and the run ends with exit 0. What matters for the test:
 *   - a kernel launch with a NULL function handle prints a message and ABORTS (what a real driver does: SIGSEGV),
 *   - every launch and library call is counted; the totals go to the file named by STUB_LOG when the program ends.
 * Time is fake and constant (STUB_MS, default 30 ms per timed piece), so the run lengths do not depend on the PC.
 *
 * cuModuleLoadData also takes PTX text (SRS's built-in kernels): it checks that all five .entry names are there, counts it
 * as "ptxload" and remembers whether it was the FP64 module.
 *
 * Switches (environment): STUB_RTC_FAIL=1   the "compiler" rejects the kernels (the own kernels cannot be built)
 *                         STUB_PTX_FAIL=1   cuModuleLoadData refuses PTX text (error 218, CUDA_ERROR_INVALID_PTX)
 *                         STUB_NO_FN=name   cuModuleGetFunction says OK but returns a NULL function for that kernel
 *                         STUB_CL_FP64=1    the fake OpenCL device has FP64 (default: it has none, like Rusticl often)
 *                         STUB_CL_BUILD_FAIL=1  clBuildProgram fails (error -11) and gives an EMPTY build log
 *                         STUB_MS=n         fake milliseconds per timed piece
 *                         STUB_CMP_WRONG_AFTER=n   from the n-th result check (cmp_u32) on, every check counts one wrong
 *                                           result, as a GPU that computes wrongly (GPU Burnin must say FAIL)
 *                         STUB_LAUNCH_ERR_AFTER=n  from the n-th kernel launch on, the launch is refused (error 719), as a
 *                                           GPU runtime that breaks in the middle of a run
 *                         STUB_EVENT_FAIL_AFTER=n  the event creations after the n-th fail (error 2, out of memory), as a
 *                                           driver out of resources (3.0 RTM final fixes p2-F23: contexts counted)
 *                         STUB_LOG=file     write the launch counts here at exit (also hipinit / cuinit: the runtime starts)
 * 4.1: the FP16 multiply-add chain fma_h2 (hipRTC text "STUBCODE FP16", the built-in sm_53 PTX, OpenCL), counted apart from the other
 * builds (rtc16, ptxload16, clbuild16) so the 2.6 build counts stay what they were; cuDeviceGetAttribute (STUB_CUDA_CC=5.0: an old card);
 * the matrix-unit libraries hipBLASLt / cuBLASLt (hipblasLt* / cublasLt*: computed on the host, counted as ltcreate / ltheur / ltmatmul);
 * rocblas_create_handle (only so a test can point gpu_libscan at this file's folder). Switches: STUB_RTC_FP16_FAIL=1, STUB_PTX16_FAIL=1,
 * STUB_CL_FP16_BUILD_FAIL=1 (the FP16 program alone is refused), STUB_CL_NO_FP16=1 (the OpenCL device lists no cl_khr_fp16),
 * STUB_LT_NO_ALGO=1 (the heuristic offers nothing), STUB_LT_UNSUP=1 (the multiply answers NOT_SUPPORTED).
 * Built with -DSTUB_LT it writes its counts to STUB_LT_LOG when that is set (the test loads such a copy as the Lt library, so its counts
 * never mix with the runtime's and "never loaded" shows as no file).
 * Built with -DSTUB_ZLUDA it carries ZLUDA's marker string, so SRS takes it for ZLUDA's libcuda (CUDA on ROCm's HIP), and it writes
 * its counts to STUB_ZLUDA_LOG when that is set (so they never mix with the plain stub's).
 * Built by the test as a shared object; nothing here is part of SRS itself. Written for SRS. */
#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EXPORT __attribute__((visibility("default")))

typedef struct { const char *name; int fp64; } stub_fn;
typedef struct { int fp64, h2; } stub_mod;
typedef struct { int fp64, plain, h2; } stub_prog;

static long n_launch[8], n_blas, n_null, n_ptx, n_rtc, n_clbuild[2];
static long n_cl_ctx;   /* 4.0: OpenCL contexts created (clCreateContext): none may exist before the user chose ROCm on RDNA4 */
static long n_hip_init; /* 4.0 (2026-12-10): hipInit calls: HIP is never started when /sys already says the card is RDNA4 and nobody allowed ROCm */
static long n_cu_init;  /* 4.0 (fix round 2, R-1): cuInit calls - with STUB_ZLUDA built in, ZLUDA's cuInit is a hipInit and is counted the same way */
#ifdef STUB_ZLUDA
/* built with -DSTUB_ZLUDA: the file carries ZLUDA's marker, so SRS takes this libcuda for ZLUDA's (gpuburn_rt.c is_zluda_file) */
__attribute__((used)) static const char zluda_marker[] = "ZLUDA_stub_for_SRS_tests";
#endif
static long n_ctx_new, n_ctx_del, n_ev_new, n_ev_del;   /* contexts and events made / destroyed (a leak shows as a difference) */
static long n_rtc_w64, n_rtc_plain, n_cl_w64, n_cl_plain, n_cl_copy, n_cl_rw, n_evrec, n_evq, n_cl_profq;   /* 2.6: builds asked for 64-wide waves / of the plain text, clEnqueueCopyBuffer, read + write, event records / queries, kernels queued on the profiling queue */
static long n_rtc16, n_rtc16_w64, n_ptx16, n_clbuild16, n_cl16_w64;   /* 4.1: the FP16 multiply-add program's builds (hipRTC, PTX, OpenCL) */
static long n_lt_create, n_lt_heur, n_lt_matmul;                         /* 4.1: hipBLASLt / cuBLASLt */
/* gemm_b: GPU Burnin's register-blocked kernel (hipRTC and OpenCL source, and the built-in PTX since 2.4); fma_h2 (4.1): the FP16 chain */
#define NK 7
static const char *const kname[NK] = { "gemm_r", "fma_r", "copy_u4", "cmp_u32", "tick", "gemm_b", "fma_h2" };
static stub_fn g_fn[2][NK];

static double fake_ms(void)
{
    const char *e = getenv("STUB_MS");
    return e && *e ? atof(e) : 30.0;
}

__attribute__((destructor)) static void stub_report(void)
{
    const char *f = getenv("STUB_LOG");
#ifdef STUB_ZLUDA
    /* (fix round 3, F-3) the ZLUDA build keeps its own counts, so a run with both stubs loaded reads ZLUDA's cuInit, not HIP's */
    if (getenv("STUB_ZLUDA_LOG") && *getenv("STUB_ZLUDA_LOG")) f = getenv("STUB_ZLUDA_LOG");
#endif
#ifdef STUB_LT
    /* 4.1: the copy loaded as hipBLASLt / cuBLASLt keeps its own counts; with no STUB_LT_LOG it writes nothing */
    f = getenv("STUB_LT_LOG");
#endif
    FILE *o;
    int i;
    if (!f || !*f || !(o = fopen(f, "a"))) return;
    for (i = 0; i < NK; i++) fprintf(o, "launch %s %ld\n", kname[i], n_launch[i]);
    fprintf(o, "rtc16 %ld\nrtc16wave64 %ld\nptxload16 %ld\nclbuild16 %ld\nclwave64_16 %ld\nltcreate %ld\nltheur %ld\nltmatmul %ld\n",
            n_rtc16, n_rtc16_w64, n_ptx16, n_clbuild16, n_cl16_w64, n_lt_create, n_lt_heur, n_lt_matmul);
    fprintf(o, "blas %ld\nclctx %ld\nhipinit %ld\ncuinit %ld\n", n_blas, n_cl_ctx, n_hip_init, n_cu_init);
    fprintf(o, "ctxcreate %ld\nctxdestroy %ld\nevcreate %ld\nevdestroy %ld\n", n_ctx_new, n_ctx_del, n_ev_new, n_ev_del);
    fprintf(o, "ptxload %ld\nrtccompile %ld\nclbuild32 %ld\nclbuild64 %ld\n", n_ptx, n_rtc, n_clbuild[0], n_clbuild[1]);
    fprintf(o, "rtcwave64 %ld\nrtcplain %ld\nclwave64 %ld\nclplain %ld\nclcopy %ld\nclrw %ld\nevrecord %ld\nevquery %ld\nprofq %ld\n", n_rtc_w64, n_rtc_plain, n_cl_w64, n_cl_plain, n_cl_copy, n_cl_rw, n_evrec, n_evq, n_cl_profq);
    fclose(o);
}

/* ---------------------------------------------------------------- half precision (whole numbers only) */
static float h2f(uint16_t h)
{
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? m / 1024.0f / 16384.0f : ldexpf(1.0f + m / 1024.0f, e - 15);
    return (h & 0x8000) ? -v : v;
}

static uint16_t f2h(float f)
{
    int e;
    float m;
    if (f == 0) return 0;
    m = frexpf(f < 0 ? -f : f, &e);   /* f = m * 2^e, m in [0.5, 1) */
    return (uint16_t)((f < 0 ? 0x8000 : 0) | ((e - 1 + 15) << 10) | ((int)((m * 2 - 1) * 1024.0f + 0.5f) & 1023));
}

/* ---------------------------------------------------------------- matrix product, remembered per element size */
static float *rd_f(const void *p, size_t n2, int es)
{
    float *f = malloc(n2 * sizeof *f);
    size_t i;
    for (i = 0; i < n2; i++) f[i] = es == 8 ? (float)((const double *)p)[i] : es == 2 ? h2f(((const uint16_t *)p)[i]) : ((const float *)p)[i];
    return f;
}

static void wr_f(void *p, const float *f, size_t n2, int es)
{
    size_t i;
    for (i = 0; i < n2; i++) {
        if (es == 8) ((double *)p)[i] = f[i];
        else if (es == 2) ((uint16_t *)p)[i] = f2h(f[i]);
        else ((float *)p)[i] = f[i];
    }
}

/* dst(row-major n x n) = a * b for 0/1-ish whole numbers. The same inputs come back all the time, so the last product
   of each element size is remembered and copied: the back end launches thousands of identical multiplications. */
static struct { int n; void *a, *b, *res; size_t bytes; } g_memo[9];

static void mat_mul(const void *a, const void *b, void *dst, int n, int es)
{
    size_t n2 = (size_t)n * n, bytes = n2 * es;
    int slot = es;   /* 2, 4 or 8 */
    if (g_memo[slot].n == n && !memcmp(g_memo[slot].a, a, bytes) && !memcmp(g_memo[slot].b, b, bytes)) { memcpy(dst, g_memo[slot].res, bytes); return; }
    {
        float *fa = rd_f(a, n2, es), *fb = rd_f(b, n2, es), *fc = calloc(n2, sizeof *fc);
        int i, k, j;
        for (i = 0; i < n; i++)
            for (k = 0; k < n; k++) {
                float x = fa[(size_t)i * n + k];
                const float *rb = fb + (size_t)k * n;
                float *rc = fc + (size_t)i * n;
                if (x != 0) for (j = 0; j < n; j++) rc[j] += x * rb[j];
            }
        wr_f(dst, fc, n2, es);
        free(g_memo[slot].a); free(g_memo[slot].b); free(g_memo[slot].res);
        g_memo[slot].n = n; g_memo[slot].bytes = bytes;
        g_memo[slot].a = malloc(bytes); memcpy(g_memo[slot].a, a, bytes);
        g_memo[slot].b = malloc(bytes); memcpy(g_memo[slot].b, b, bytes);
        g_memo[slot].res = malloc(bytes); memcpy(g_memo[slot].res, dst, bytes);
        free(fa); free(fb); free(fc);
    }
}

/* ---------------------------------------------------------------- the runtime (CUDA driver + HIP) */
EXPORT int cuInit(unsigned f) { (void)f; n_cu_init++; return 0; }
EXPORT int hipInit(unsigned f) { (void)f; n_hip_init++; return 0; }
EXPORT int cuDeviceGetCount(int *n) { *n = 1; return 0; }
EXPORT int hipGetDeviceCount(int *n) { *n = 1; return 0; }
EXPORT int cuDeviceGet(int *d, int i) { *d = i; return 0; }
EXPORT int cuDeviceGetName(char *b, int n, int d) { (void)d; snprintf(b, (size_t)n, "SRS test stub GPU"); return 0; }
EXPORT int hipDeviceGetName(char *b, int n, int d) { (void)d; snprintf(b, (size_t)n, "SRS test stub GPU"); return 0; }
EXPORT int cuDeviceTotalMem_v2(size_t *m, int d) { (void)d; *m = (size_t)512 << 20; return 0; }
EXPORT int hipDeviceTotalMem(size_t *m, int d) { (void)d; *m = (size_t)512 << 20; return 0; }
EXPORT int cuDeviceGetPCIBusId(char *b, int n, int d) { (void)d; snprintf(b, (size_t)n, "ffff:ff:1f.7"); return 0; }
EXPORT int hipDeviceGetPCIBusId(char *b, int n, int d) { (void)d; snprintf(b, (size_t)n, "ffff:ff:1f.7"); return 0; }
EXPORT int cuDriverGetVersion(int *v) { *v = 12040; return 0; }
EXPORT int hipDriverGetVersion(int *v) { *v = 60300000; return 0; }
EXPORT int hipRuntimeGetVersion(int *v) { *v = 60300000; return 0; }
EXPORT int hipSetDevice(int d) { (void)d; return 0; }
EXPORT int cuCtxCreate_v2(void **c, unsigned f, int d) { (void)f; (void)d; *c = malloc(8); n_ctx_new++; return 0; }
EXPORT int cuCtxDestroy_v2(void *c) { free(c); n_ctx_del++; return 0; }

static int dmalloc(void **p, size_t n) { *p = calloc(1, n ? n : 1); return *p ? 0 : 2; }
EXPORT int cuMemAlloc_v2(void **p, size_t n) { return dmalloc(p, n); }
EXPORT int hipMalloc(void **p, size_t n) { return dmalloc(p, n); }
EXPORT int cuMemFree_v2(void *p) { free(p); return 0; }
EXPORT int hipFree(void *p) { free(p); return 0; }
EXPORT int cuMemcpyHtoD_v2(void *d, const void *s, size_t n) { memcpy(d, s, n); return 0; }
EXPORT int hipMemcpyHtoD(void *d, const void *s, size_t n) { memcpy(d, s, n); return 0; }
EXPORT int cuMemcpyDtoH_v2(void *d, void *s, size_t n) { memcpy(d, s, n); return 0; }
EXPORT int hipMemcpyDtoH(void *d, void *s, size_t n) { memcpy(d, s, n); return 0; }
static int memset32(void *p, unsigned v, size_t n) { size_t i; for (i = 0; i < n; i++) ((unsigned *)p)[i] = v; return 0; }
EXPORT int cuMemsetD32_v2(void *p, unsigned v, size_t n) { return memset32(p, v, n); }
EXPORT int hipMemsetD32(void *p, unsigned v, size_t n) { return memset32(p, v, n); }

EXPORT int cuModuleLoadData(void **m, const void *code)
{
    const char *t = code;
    stub_mod *s;
    if (strstr(t, ".entry fma_h2(")) {   /* 4.1: the FP16 chain's own PTX module: sm_53 and the packed instruction */
        if (getenv("STUB_PTX_FAIL") || getenv("STUB_PTX16_FAIL")) return 218;
        if (strncmp(t, "//", 2) || !strstr(t, "\n.target sm_53\n") || !strstr(t, "fma.rn.f16x2") || strstr(t, ".entry gemm_r(")) return 218;
        n_ptx16++;
        s = calloc(1, sizeof *s);
        s->h2 = 1;
        *m = s;
        return 0;
    }
    if (strstr(t, "STUBCODE FP16")) { s = calloc(1, sizeof *s); s->h2 = 1; *m = s; return 0; }   /* hipRTC's FP16 program */
    if (strstr(t, ".entry")) {   /* PTX text */
        static const char *const want[5] = { ".entry gemm_r(", ".entry fma_r(", ".entry copy_u4(", ".entry cmp_u32(", ".entry tick(" };
        int i;
        if (getenv("STUB_PTX_FAIL")) return 218;
        if (strncmp(t, "//", 2) || !strstr(t, "\n.version ") || !strstr(t, "\n.target ") || !strstr(t, "\n.address_size 64")) return 218;
        for (i = 0; i < 5; i++) if (!strstr(t, want[i])) return 218;
        n_ptx++;
    }
    s = calloc(1, sizeof *s);
    s->fp64 = strstr(t, "FP64") != NULL;
    *m = s;
    return 0;
}
EXPORT int hipModuleLoadData(void **m, const void *code) { return cuModuleLoadData(m, code); }
EXPORT int cuModuleUnload(void *m) { free(m); return 0; }
EXPORT int hipModuleUnload(void *m) { return cuModuleUnload(m); }

EXPORT int cuModuleGetFunction(void **f, void *m, const char *name)
{
    int fp = ((stub_mod *)m)->fp64, i;
    const char *no = getenv("STUB_NO_FN");
    if (((stub_mod *)m)->h2 != !strcmp(name, "fma_h2")) return 500;   /* fma_h2 only in the FP16 module, and only it there */
    for (i = 0; i < NK; i++)
        if (!strcmp(name, kname[i])) {
            g_fn[fp][i].name = kname[i];
            g_fn[fp][i].fp64 = fp;
            *f = no && !strcmp(no, name) ? NULL : &g_fn[fp][i];
            return 0;
        }
    return 500;   /* not found */
}
EXPORT int hipModuleGetFunction(void **f, void *m, const char *name) { return cuModuleGetFunction(f, m, name); }

/* gemm_b carried out the way the GPU does it: every 16 x 16 block, both __syncthreads() phases, every thread's 4 x 4
   accumulators and the same shared-memory index arithmetic as gk_body_hip_fast in gpuburn_rt.c (keep the two in step),
   so a wrong index there gives wrong results here. n must be a multiple of 64 (anything else = the back end's fault). */
static void gemm_b_exec(const void *A, const void *B, void *C, int n, int fp64)
{
    static double sa[16][65], sb[16][64], acc[256][4][4];
    int bx, by, t, k, i, j, l, tid;
    if (n <= 0 || n % 64) { fprintf(stderr, "gpu_stub: gemm_b with n = %d (not a multiple of 64)\n", n); abort(); }
#define LD(M, x) (fp64 ? ((const double *)(M))[x] : (double)((const float *)(M))[x])
    for (by = 0; by < n / 64; by++)
        for (bx = 0; bx < n / 64; bx++) {
            int row0 = by * 64, col0 = bx * 64;
            memset(acc, 0, sizeof acc);
            for (t = 0; t < n; t += 16) {
                for (tid = 0; tid < 256; tid++)
                    for (l = 0; l < 4; l++) {
                        int x = tid + 256 * l;
                        sa[x & 15][x >> 4] = LD(A, (long)(row0 + (x >> 4)) * n + t + (x & 15));
                        sb[x >> 6][x & 63] = LD(B, (long)(t + (x >> 6)) * n + col0 + (x & 63));
                    }
                for (tid = 0; tid < 256; tid++) {
                    int tx = tid % 16, ty = tid / 16;
                    for (k = 0; k < 16; k++)
                        for (i = 0; i < 4; i++)
                            for (j = 0; j < 4; j++) acc[tid][i][j] = fma(sa[k][ty + 16 * i], sb[k][tx + 16 * j], acc[tid][i][j]);
                }
            }
            for (tid = 0; tid < 256; tid++) {
                int tx = tid % 16, ty = tid / 16;
                for (i = 0; i < 4; i++)
                    for (j = 0; j < 4; j++) {
                        long o = (long)(row0 + ty + 16 * i) * n + col0 + tx + 16 * j;
                        if (fp64) ((double *)C)[o] = acc[tid][i][j]; else ((float *)C)[o] = (float)acc[tid][i][j];
                    }
            }
        }
#undef LD
}

/* carry out one kernel on the host; a[i] points to argument i (a buffer argument = a pointer to the data pointer) */
static void stub_exec(const stub_fn *f, void **a)
{
    int i;
    for (i = 0; i < NK; i++) if (!strcmp(f->name, kname[i])) n_launch[i]++;
    if (!strcmp(f->name, "gemm_r")) {
        mat_mul(*(void **)a[0], *(void **)a[1], *(void **)a[2], *(int *)a[3], f->fp64 ? 8 : 4);
    } else if (!strcmp(f->name, "gemm_b")) {
        /* checked in full against the plain multiply: SRS's own spot check (64 entries of very regular matrices) can miss
           a wrong index, and the stub's cmp_u32 counts nothing */
        int nn = *(int *)a[3], es = f->fp64 ? 8 : 4;
        void *ref = malloc((size_t)nn * nn * es);
        gemm_b_exec(*(void **)a[0], *(void **)a[1], *(void **)a[2], nn, f->fp64);
        if (ref) {
            mat_mul(*(void **)a[0], *(void **)a[1], ref, nn, es);
            if (memcmp(ref, *(void **)a[2], (size_t)nn * nn * es)) { fprintf(stderr, "gpu_stub: gemm_b RESULT DIFFERS from the plain multiply (n = %d)\n", nn); abort(); }
            free(ref);
        }
    } else if (!strcmp(f->name, "fma_r")) {
        static const unsigned km[8] = { 1, 3, 5, 7, 11, 13, 17, 19 };
        unsigned seed = *(unsigned *)a[6], nn = *(unsigned *)a[7], g, k;
        void *o = *(void **)a[0];
        for (g = 0; g < nn; g++) {
            unsigned sum = 0;
            for (k = 0; k < 8; k++) sum += (k ? g * km[k] + k : g + seed) & 255u;
            if (f->fp64) ((double *)o)[g] = sum; else ((float *)o)[g] = (float)sum;
        }
    } else if (!strcmp(f->name, "fma_h2")) {   /* 4.1: 16 FP16 values per thread, each below 64, the chain gives them back */
        static const unsigned km[16] = { 1, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53 };
        unsigned seed = *(unsigned *)a[6], nn = *(unsigned *)a[7], g, k;
        float *o = *(float **)a[0];
        for (g = 0; g < nn; g++) {
            unsigned sum = 0;
            for (k = 0; k < 16; k++) sum += (k ? g * km[k] + k : g + seed) & 63u;
            o[g] = (float)sum;
        }
    } else if (!strcmp(f->name, "copy_u4")) {
        memcpy(*(void **)a[1], *(void **)a[0], (size_t)*(unsigned *)a[2] * 16);
    } else if (!strcmp(f->name, "tick")) {
        (*(unsigned **)a[0])[0] += 1;
    } else if (!strcmp(f->name, "cmp_u32")) {   /* the data is equal, the error counter stays 0 - unless a test asks */
        const char *w = getenv("STUB_CMP_WRONG_AFTER");
        if (w && *w && n_launch[3] >= atol(w)) (*(unsigned **)a[2])[0] += 1;
    }
}

static int stub_launch(void *fn, unsigned gx, unsigned gy, void **a)
{
    const stub_fn *f = fn;
    if (!f) {
        n_null++;
        fprintf(stderr, "gpu_stub: LAUNCH WITH A NULL FUNCTION HANDLE (grid %ux%u) - a real driver crashes here\n", gx, gy);
        fflush(stderr);
        abort();
    }
    {
        static long total;
        const char *e = getenv("STUB_LAUNCH_ERR_AFTER");
        if (e && *e && ++total >= atol(e)) return 719;   /* hipErrorLaunchFailure / CUDA_ERROR_LAUNCH_FAILED */
    }
    stub_exec(f, a);
    return 0;
}
/* HIP / CUDA count blocks: gemm_b needs n/64 x n/64 blocks of 16 x 16 */
static int shape_ok(void *fn, unsigned gx, unsigned gy, unsigned bx, unsigned by, void **a)
{
    const stub_fn *f = fn;
    int nn;
    if (!f || strcmp(f->name, "gemm_b")) return 1;
    nn = *(int *)a[3];
    return gx == (unsigned)nn / 64 && gy == (unsigned)nn / 64 && bx == 16 && by == 16;
}
EXPORT int cuLaunchKernel(void *f, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned sh, void *st, void **args, void **extra)
{
    (void)gz; (void)bz; (void)sh; (void)st; (void)extra;
    if (!shape_ok(f, gx, gy, bx, by, args)) { fprintf(stderr, "gpu_stub: gemm_b launched with the wrong shape\n"); abort(); }
    return stub_launch(f, gx, gy, args);
}
EXPORT int hipModuleLaunchKernel(void *f, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned sh, void *st, void **args, void **extra)
{
    return cuLaunchKernel(f, gx, gy, gz, bx, by, bz, sh, st, args, extra);
}

EXPORT int cuEventCreate(void **e, unsigned f)
{
    const char *a = getenv("STUB_EVENT_FAIL_AFTER");
    (void)f;
    if (a && *a && n_ev_new >= atol(a)) { *e = NULL; return 2; }
    *e = malloc(8);
    n_ev_new++;
    return 0;
}
EXPORT int hipEventCreateWithFlags(void **e, unsigned f) { return cuEventCreate(e, f); }
/* STUB_EV_BUSY=N: every event answers "not ready" (600) N times after it was recorded, as a GPU that is still working.
   4.1: STUB_EV_SLEEP_MS=N: the first question after a record waits N real milliseconds (wall time, e.g. for gb_ops.ref_secs, which
   times prep's reference multiply on the host clock; off by default, so no other test gets slower) */
static int g_ev_busy, g_ev_sleep;
static int ev_record(void) { const char *b = getenv("STUB_EV_BUSY"); n_evrec++; g_ev_busy = b && *b ? atoi(b) : 0; g_ev_sleep = 1; return 0; }
static int ev_query(void)
{
    const char *sl = getenv("STUB_EV_SLEEP_MS");
    n_evq++;
    if (g_ev_sleep && sl && atoi(sl) > 0) { struct timespec d = { atoi(sl) / 1000, (long)(atoi(sl) % 1000) * 1000000L }; nanosleep(&d, NULL); }
    g_ev_sleep = 0;
    if (g_ev_busy > 0) { g_ev_busy--; return 600; }
    return 0;
}
EXPORT int cuEventRecord(void *e, void *s) { (void)e; (void)s; return ev_record(); }
EXPORT int hipEventRecord(void *e, void *s) { (void)e; (void)s; return ev_record(); }
EXPORT int cuEventQuery(void *e) { (void)e; return ev_query(); }
EXPORT int hipEventQuery(void *e) { (void)e; return ev_query(); }
EXPORT int cuEventElapsedTime(float *ms, void *a, void *b) { (void)a; (void)b; *ms = (float)fake_ms(); return 0; }
EXPORT int hipEventElapsedTime(float *ms, void *a, void *b) { return cuEventElapsedTime(ms, a, b); }
EXPORT int cuEventDestroy_v2(void *e) { free(e); n_ev_del++; return 0; }
EXPORT int hipEventDestroy(void *e) { free(e); return 0; }
EXPORT const char *hipGetErrorString(int e) { (void)e; return "stub error"; }
/* 4.1: the compute capability (75 = major, 76 = minor); STUB_CUDA_CC=5.0 is a card without FP16 arithmetic */
EXPORT int cuDeviceGetAttribute(int *v, int attr, int d)
{
    const char *cc = getenv("STUB_CUDA_CC");
    int mj = 8, mn = 6;
    (void)d;
    if (cc && *cc) { mj = atoi(cc); mn = strchr(cc, '.') ? atoi(strchr(cc, '.') + 1) : 0; }
    if (attr == 75) { *v = mj; return 0; }
    if (attr == 76) { *v = mn; return 0; }
    return 1;   /* CUDA_ERROR_INVALID_VALUE */
}
EXPORT int cuGetErrorString(int e, const char **s) { (void)e; *s = "stub error"; return 0; }

/* ---------------------------------------------------------------- the runtime compiler (NVRTC / hipRTC) */
static int rtc_create(void **p, const char *src)
{
    stub_prog *s = malloc(sizeof *s);
    s->fp64 = strstr(src, "#define REAL double") != NULL;
    s->plain = strstr(src, "#define GK_PLAIN 1") != NULL;
    s->h2 = strstr(src, "KERNEL void fma_h2(") != NULL;
    *p = s;
    return 0;
}
/* STUB_RTC_NO_WAVE64: the compiler refuses the option for 64-wide waves; STUB_RTC_NO_HINTS: it refuses everything but the plain text */
static int rtc_compile(void *p, int n, const char **o)
{
    int w64 = n > 0 && o && o[0] && strstr(o[0], "wavefrontsize64");
    if (((stub_prog *)p)->h2) {   /* 4.1: counted apart */
        n_rtc16++;
        if (w64) n_rtc16_w64++;
        if (getenv("STUB_RTC_FAIL") || getenv("STUB_RTC_FP16_FAIL")) return 6;
        if (w64 && getenv("STUB_RTC_NO_WAVE64")) return 6;
        if (!((stub_prog *)p)->plain && getenv("STUB_RTC_NO_HINTS")) return 6;
        return 0;
    }
    n_rtc++;
    if (w64) n_rtc_w64++;
    if (((stub_prog *)p)->plain) n_rtc_plain++;
    if (getenv("STUB_RTC_FAIL")) return 6;
    if (w64 && getenv("STUB_RTC_NO_WAVE64")) return 6;
    if (!((stub_prog *)p)->plain && getenv("STUB_RTC_NO_HINTS")) return 6;
    return 0;
}
static int rtc_size(void *p, size_t *n) { (void)p; *n = 16; return 0; }
static int rtc_code(void *p, char *b) { strcpy(b, ((stub_prog *)p)->h2 ? "STUBCODE FP16" : ((stub_prog *)p)->fp64 ? "STUBCODE FP64" : "STUBCODE FP32"); return 0; }
static int rtc_logsize(void *p, size_t *n) { (void)p; *n = 40; return 0; }
static int rtc_log(void *p, char *b) { (void)p; strcpy(b, "stub: the test compiler said no"); return 0; }
static int rtc_destroy(void **p) { free(*p); *p = NULL; return 0; }
EXPORT int nvrtcCreateProgram(void **p, const char *src, const char *n, int nh, const char **h, const char **i) { (void)n; (void)nh; (void)h; (void)i; return rtc_create(p, src); }
EXPORT int hiprtcCreateProgram(void **p, const char *src, const char *n, int nh, const char **h, const char **i) { (void)n; (void)nh; (void)h; (void)i; return rtc_create(p, src); }
EXPORT int nvrtcCompileProgram(void *p, int n, const char **o) { return rtc_compile(p, n, o); }
EXPORT int hiprtcCompileProgram(void *p, int n, const char **o) { return rtc_compile(p, n, o); }
EXPORT int nvrtcGetPTXSize(void *p, size_t *n) { return rtc_size(p, n); }
EXPORT int hiprtcGetCodeSize(void *p, size_t *n) { return rtc_size(p, n); }
EXPORT int nvrtcGetPTX(void *p, char *b) { return rtc_code(p, b); }
EXPORT int hiprtcGetCode(void *p, char *b) { return rtc_code(p, b); }
EXPORT int nvrtcGetProgramLogSize(void *p, size_t *n) { return rtc_logsize(p, n); }
EXPORT int hiprtcGetProgramLogSize(void *p, size_t *n) { return rtc_logsize(p, n); }
EXPORT int nvrtcGetProgramLog(void *p, char *b) { return rtc_log(p, b); }
EXPORT int hiprtcGetProgramLog(void *p, char *b) { return rtc_log(p, b); }
EXPORT int nvrtcDestroyProgram(void **p) { return rtc_destroy(p); }
EXPORT int hiprtcDestroyProgram(void **p) { return rtc_destroy(p); }

/* ---------------------------------------------------------------- the GEMM library (cuBLAS / hipBLAS) */
static int blas_create(void **h) { *h = malloc(8); return 0; }
static int blas_destroy(void *h) { free(h); return 0; }
/* column-major C = F * S (F = first matrix argument, S = second) on buffers that hold row-major matrices: the row-major
   result in memory is S * F, which is how the back end gets C = A * B by passing B first */
static int blas_gemm(int n, const void *f, const void *s, void *c, int es) { n_blas++; mat_mul(s, f, c, n, es); return 0; }
EXPORT int cublasCreate_v2(void **h) { return blas_create(h); }
EXPORT int hipblasCreate(void **h) { return blas_create(h); }
EXPORT int cublasDestroy_v2(void *h) { return blas_destroy(h); }
EXPORT int hipblasDestroy(void *h) { return blas_destroy(h); }
#define GEMM_SIG(name, T) \
    EXPORT int name(void *h, int oa, int ob, int m, int n, int k, const T *al, const void *a, int lda, const void *b, int ldb, const T *be, void *c, int ldc)
#define GEMM_BODY(es) { (void)h; (void)oa; (void)ob; (void)m; (void)k; (void)al; (void)lda; (void)ldb; (void)be; (void)ldc; return blas_gemm(n, a, b, c, es); }
GEMM_SIG(cublasSgemm_v2, float) GEMM_BODY(4)
GEMM_SIG(hipblasSgemm, float) GEMM_BODY(4)
/* STUB_DGEMM_UNSUP: the library has no FP64 GEMM, as ZLUDA's cuBLAS (cuBLAS 15 / hipBLAS 7 = NOT_SUPPORTED) */
/* STUB_DGEMM_UNSUP_AFTER=N: the first N FP64 calls work, then NOT_SUPPORTED (a library that takes prep's size, not the run's) */
static int dgemm_unsup(void)
{
    static int calls;
    const char *a = getenv("STUB_DGEMM_UNSUP_AFTER");
    if (getenv("STUB_DGEMM_UNSUP")) return 1;
    return a && *a && calls++ >= atoi(a);
}
GEMM_SIG(cublasDgemm_v2, double) { if (dgemm_unsup()) return 15; GEMM_BODY(8) }
GEMM_SIG(hipblasDgemm, double) { if (dgemm_unsup()) return 7; GEMM_BODY(8) }
GEMM_SIG(cublasHgemm, uint16_t) GEMM_BODY(2)
GEMM_SIG(hipblasHgemm, uint16_t) GEMM_BODY(2)

/* ---------------------------------------------------------------- 4.1: hipBLASLt / cuBLASLt (the matrix-unit row) */
typedef struct { uint64_t rows, cols; int64_t ld; int type; } lt_layout;
static int lt_create(void **h) { n_lt_create++; *h = malloc(8); return 0; }
static int lt_destroy(void *h) { free(h); return 0; }
static int lt_desc_create(void **d, int ct, int st) { int *x = malloc(2 * sizeof *x); x[0] = ct; x[1] = st; *d = x; return 0; }
static int lt_layout_create(void **l, int type, uint64_t r, uint64_t c, int64_t ld) { lt_layout *x = malloc(sizeof *x); x->rows = r; x->cols = c; x->ld = ld; x->type = type; *l = x; return 0; }
static int lt_pref_create(void **p) { *p = malloc(8); return 0; }
static int lt_pref_set(void *p, int a, const void *b, size_t n) { (void)p; (void)b; return a == 1 && n == 8 ? 0 : 3; }
/* the result array in the library's own layout: hipBLASLt's algo is 24 bytes, cuBLASLt's 64; workspaceSize follows, then the status */
static int lt_heur(int cu, int *desc, int want, void *res, int *got)
{
    size_t algo = cu ? 64 : 24;
    uint64_t ws = (uint64_t)1 << 20;
    n_lt_heur++;
    *got = 0;
    if (desc[0] != (cu ? 68 : 2) || desc[1] != 0) return cu ? 15 : 7;   /* FP32 compute, FP32 scale, or nothing */
    if (getenv("STUB_LT_NO_ALGO") || want < 1) return 0;
    memset(res, 0, algo + 32);
    ((unsigned char *)res)[0] = 0x5a;
    memcpy((char *)res + algo, &ws, sizeof ws);
    *got = 1;
    return 0;
}
static int lt_matmul(int cu, const void *alpha, const void *a, lt_layout *la, const void *b, const void *beta, void *d, const void *algo, void *ws, size_t wsz)
{
    n_lt_matmul++;
    if (getenv("STUB_LT_UNSUP")) return cu ? 15 : 7;
    if (*(const float *)alpha != 1.0f || *(const float *)beta != 0.0f || !algo || ((const unsigned char *)algo)[0] != 0x5a || (wsz && !ws) || la->type != 2) return 3;
    return blas_gemm((int)la->rows, a, b, d, 2) ? 13 : 0;
}
EXPORT int hipblasLtCreate(void **h) { return lt_create(h); }
EXPORT int cublasLtCreate(void **h) { return lt_create(h); }
EXPORT int hipblasLtDestroy(void *h) { return lt_destroy(h); }
EXPORT int cublasLtDestroy(void *h) { return lt_destroy(h); }
EXPORT int hipblasLtMatmulDescCreate(void **d, int ct, int st) { return lt_desc_create(d, ct, st); }
EXPORT int cublasLtMatmulDescCreate(void **d, int ct, int st) { return lt_desc_create(d, ct, st); }
EXPORT int hipblasLtMatmulDescDestroy(void *d) { free(d); return 0; }
EXPORT int cublasLtMatmulDescDestroy(void *d) { free(d); return 0; }
EXPORT int hipblasLtMatrixLayoutCreate(void **l, int t, uint64_t r, uint64_t c, int64_t ld) { return lt_layout_create(l, t, r, c, ld); }
EXPORT int cublasLtMatrixLayoutCreate(void **l, int t, uint64_t r, uint64_t c, int64_t ld) { return lt_layout_create(l, t, r, c, ld); }
EXPORT int hipblasLtMatrixLayoutDestroy(void *l) { free(l); return 0; }
EXPORT int cublasLtMatrixLayoutDestroy(void *l) { free(l); return 0; }
EXPORT int hipblasLtMatmulPreferenceCreate(void **p) { return lt_pref_create(p); }
EXPORT int cublasLtMatmulPreferenceCreate(void **p) { return lt_pref_create(p); }
EXPORT int hipblasLtMatmulPreferenceDestroy(void *p) { free(p); return 0; }
EXPORT int cublasLtMatmulPreferenceDestroy(void *p) { free(p); return 0; }
EXPORT int hipblasLtMatmulPreferenceSetAttribute(void *p, int a, const void *b, size_t n) { return lt_pref_set(p, a, b, n); }
EXPORT int cublasLtMatmulPreferenceSetAttribute(void *p, int a, const void *b, size_t n) { return lt_pref_set(p, a, b, n); }
#define HEUR_SIG(name) EXPORT int name(void *h, void *d, void *A, void *B, void *C, void *D, void *p, int want, void *res, int *got)
HEUR_SIG(hipblasLtMatmulAlgoGetHeuristic) { (void)h; (void)A; (void)B; (void)C; (void)D; (void)p; return lt_heur(0, d, want, res, got); }
HEUR_SIG(cublasLtMatmulAlgoGetHeuristic) { (void)h; (void)A; (void)B; (void)C; (void)D; (void)p; return lt_heur(1, d, want, res, got); }
#define LTMM_SIG(name) EXPORT int name(void *h, void *dsc, const void *al, const void *A, void *Ad, const void *B, void *Bd, const void *be, \
                                       const void *C, void *Cd, void *D, void *Dd, const void *algo, void *ws, size_t wsz, void *st)
LTMM_SIG(hipblasLtMatmul) { (void)h; (void)dsc; (void)Bd; (void)C; (void)Cd; (void)Dd; (void)st; return lt_matmul(0, al, A, Ad, B, be, D, algo, ws, wsz); }
LTMM_SIG(cublasLtMatmul) { (void)h; (void)dsc; (void)Bd; (void)C; (void)Cd; (void)Dd; (void)st; return lt_matmul(1, al, A, Ad, B, be, D, algo, ws, wsz); }
/* 4.1: only its address matters (gpuburn_rt.c finds rocBLAS's folder through it for the library file scan) */
EXPORT int rocblas_create_handle(void **h) { *h = NULL; return 0; }

/* ---------------------------------------------------------------- OpenCL (one platform, one GPU device) + CLBlast */
typedef struct { int magic; void *p; size_t n; } cl_buf;
typedef struct { int fp64, plain, h2; } cl_prog;
typedef struct { stub_fn fn; unsigned char val[8][16]; } cl_kern;
typedef struct { uint64_t t0, t1; } cl_ev;
#define BUF_MAGIC 0x5742
static cl_buf *g_bufs[64];
static uint64_t g_clock = 1000000;
static int g_plat, g_dev, g_ctx, g_q, g_qplain, g_cl_busy;   /* g_q: a queue with profiling, g_qplain: one without */

static int is_buf(const void *h) { int i; for (i = 0; i < 64; i++) if (g_bufs[i] && g_bufs[i] == h) return 1; return 0; }
static void new_ev(void **ev)
{
    cl_ev *e;
    uint64_t d = (uint64_t)(fake_ms() * 1e6);
    if (!ev) return;
    e = malloc(sizeof *e);
    e->t0 = g_clock; g_clock += d; e->t1 = g_clock;
    *ev = e;
    { const char *b = getenv("STUB_EV_BUSY"); g_cl_busy = b && *b ? atoi(b) : 0; }
}
static int put_str(const char *s, size_t n, void *v, size_t *r)
{
    size_t l = strlen(s) + 1;
    if (r) *r = l;
    if (v) { if (n < l) return -30; memcpy(v, s, l); }
    return 0;
}
static int put_u64(uint64_t x, size_t n, void *v, size_t *r) { if (r) *r = 8; if (v) { if (n < 8) return -30; memcpy(v, &x, 8); } return 0; }

/* STUB_CL_STALL=SECONDS (4.0): the platform enumeration hangs that long (a stalled OpenCL runtime), STUB_CL_CRASH=1 crashes it (SIGSEGV); to check that the GUI's ROCm pre-check is bounded */
EXPORT int clGetPlatformIDs(unsigned n, void **p, unsigned *np)
{
    const char *st = getenv("STUB_CL_STALL");
    if (st && atoi(st) > 0) {
        const char *pf = getenv("STUB_CL_PIDFILE");   /* the stalled process's PID, so a test can check that it was killed */
        FILE *f = pf && *pf ? fopen(pf, "w") : NULL;
        if (f) { fprintf(f, "%d\n", (int)getpid()); fclose(f); }
        sleep((unsigned)atoi(st));
    }
    if (getenv("STUB_CL_CRASH")) { signal(SIGSEGV, SIG_DFL); raise(SIGSEGV); }   /* STUB_CL_CRASH (4.0): the runtime crashes in the enumeration */
    if (np) *np = 1;
    if (p && n) p[0] = &g_plat;
    return 0;
}
EXPORT int clGetPlatformInfo(void *p, unsigned w, size_t n, void *v, size_t *r)
{
    (void)p;
    {   /* STUB_CL_PLATFORM: the platform name (e.g. "rusticl", "AMD Accelerated Parallel Processing") - it decides the column label;
           STUB_CL_PLATFORM_VERSION (3.1.1): its version text, e.g. "OpenCL 2.1 AMD-APP.dbg (3686.0)" as Arch's ROCm OpenCL says */
        const char *pn = getenv("STUB_CL_PLATFORM"), *pv = getenv("STUB_CL_PLATFORM_VERSION");
        return put_str(w == 0x0902 ? (pn && *pn ? pn : "SRS stub OpenCL") : w == 0x0901 ? (pv && *pv ? pv : "OpenCL 3.0 stub") : "SRS test", n, v, r);
    }
}
EXPORT int clGetDeviceIDs(void *p, uint64_t t, unsigned n, void **d, unsigned *nd) { (void)p; (void)t; if (nd) *nd = 1; if (d && n) d[0] = &g_dev; return 0; }
EXPORT int clGetDeviceInfo(void *d, unsigned w, size_t n, void *v, size_t *r)
{
    int fp64 = getenv("STUB_CL_FP64") && atoi(getenv("STUB_CL_FP64"));
    (void)d;
    switch (w) {
    case 0x102B: { const char *dn = getenv("STUB_CL_DEVICE"); return put_str(dn && *dn ? dn : "SRS test stub OpenCL GPU", n, v, r); }   /* STUB_CL_DEVICE (4.0): the device name, e.g. gfx1201 */
    case 0x102D: { const char *dv = getenv("STUB_CL_DEVICE_VERSION"); return put_str(dv && *dv ? dv : "stub 1.0", n, v, r); }   /* STUB_CL_DEVICE_VERSION (4.1): the driver version text */
    case 0x1000: return put_u64(4, n, v, r);   /* CL_DEVICE_TYPE_GPU */
    case 0x101F: return put_u64((uint64_t)512 << 20, n, v, r);
    case 0x1032: return put_u64(fp64 ? 0x3f : 0, n, v, r);   /* CL_DEVICE_DOUBLE_FP_CONFIG */
    case 0x1030: {   /* 4.1: cl_khr_fp16 unless STUB_CL_NO_FP16=1 */
        char ext[128];
        snprintf(ext, sizeof ext, "cl_khr_byte_addressable_store%s%s", fp64 ? " cl_khr_fp64" : "", getenv("STUB_CL_NO_FP16") ? "" : " cl_khr_fp16");
        return put_str(ext, n, v, r);
    }
    default: return -30;   /* CL_INVALID_VALUE: no PCI address etc. */
    }
}
EXPORT void *clCreateContext(const void *pr, unsigned n, void *const *d, void *cb, void *u, int *e) { (void)pr; (void)n; (void)d; (void)cb; (void)u; n_cl_ctx++; if (e) *e = 0; return &g_ctx; }
EXPORT int clReleaseContext(void *c) { (void)c; return 0; }
EXPORT void *clCreateCommandQueue(void *c, void *d, uint64_t p, int *e) { (void)c; (void)d; if (e) *e = 0; return (p & 2) ? &g_q : &g_qplain; }
EXPORT int clReleaseCommandQueue(void *q) { (void)q; return 0; }
EXPORT void *clCreateBuffer(void *c, uint64_t f, size_t n, void *h, int *e)
{
    cl_buf *b = calloc(1, sizeof *b);
    int i;
    (void)c; (void)f; (void)h;
    b->magic = BUF_MAGIC; b->n = n; b->p = calloc(1, n ? n : 1);
    for (i = 0; i < 64 && g_bufs[i]; i++) {}
    if (i == 64 || !b->p) { if (e) *e = -4; free(b->p); free(b); return NULL; }
    g_bufs[i] = b;
    if (e) *e = 0;
    return b;
}
EXPORT int clReleaseMemObject(void *m)
{
    int i;
    for (i = 0; i < 64; i++) if (g_bufs[i] == m) { g_bufs[i] = NULL; free(((cl_buf *)m)->p); free(m); return 0; }
    return -38;
}
EXPORT int clEnqueueWriteBuffer(void *q, void *m, unsigned bl, size_t off, size_t n, const void *p, unsigned ne, void *const *wl, void **ev)
{
    (void)q; (void)bl; (void)ne; (void)wl;
    n_cl_rw++;
    memcpy((char *)((cl_buf *)m)->p + off, p, n); new_ev(ev); return 0;
}
EXPORT int clEnqueueReadBuffer(void *q, void *m, unsigned bl, size_t off, size_t n, void *p, unsigned ne, void *const *wl, void **ev)
{
    (void)q; (void)bl; (void)ne; (void)wl;
    n_cl_rw++;
    memcpy(p, (char *)((cl_buf *)m)->p + off, n); new_ev(ev); return 0;
}
/* STUB_CL_COPY_BAD: the copy delivers one wrong byte (the transfer check must see it); STUB_CL_COPY_FAIL: it is refused */
EXPORT int clEnqueueCopyBuffer(void *q, void *s, void *d, size_t so, size_t dof, size_t n, unsigned ne, void *const *wl, void **ev)
{
    (void)q; (void)ne; (void)wl;
    if (!is_buf(s) || !is_buf(d) || so + n > ((cl_buf *)s)->n || dof + n > ((cl_buf *)d)->n) return -30;
    if (getenv("STUB_CL_COPY_FAIL")) return -5;   /* the driver refuses the copy: SRS must fall back to read / write */
    n_cl_copy++;
    memcpy((char *)((cl_buf *)d)->p + dof, (char *)((cl_buf *)s)->p + so, n);
    if (getenv("STUB_CL_COPY_BAD") && n) ((char *)((cl_buf *)d)->p)[dof + n / 2] ^= 1;
    new_ev(ev); return 0;
}
EXPORT void *clCreateProgramWithSource(void *c, unsigned n, const char **src, const size_t *l, int *e)
{
    cl_prog *p = malloc(sizeof *p);
    (void)c; (void)n; (void)l;
    p->fp64 = strstr(src[0], "#define REAL double") != NULL;
    p->plain = strstr(src[0], "#define GK_PLAIN 1") != NULL;
    p->h2 = strstr(src[0], "KERNEL void fma_h2(") != NULL && strstr(src[0], "cl_khr_fp16") != NULL;
    if (e) *e = 0;
    return p;
}
EXPORT int clBuildProgram(void *p, unsigned n, void *const *d, const char *o, void *cb, void *u)
{
    int w64 = o && strstr(o, "wavefrontsize64");
    (void)n; (void)d; (void)cb; (void)u;
    if (((cl_prog *)p)->h2) {   /* 4.1: the FP16 program, counted apart */
        n_clbuild16++;
        if (w64) n_cl16_w64++;
        if (getenv("STUB_CL_BUILD_FAIL") || getenv("STUB_CL_FP16_BUILD_FAIL")) return -11;
        if (w64 && getenv("STUB_CL_NO_WAVE64")) return -43;
        if (!((cl_prog *)p)->plain && getenv("STUB_CL_NO_HINTS")) return -11;
        return 0;
    }
    n_clbuild[((cl_prog *)p)->fp64]++;
    if (w64) n_cl_w64++;
    if (((cl_prog *)p)->plain) n_cl_plain++;
    if (getenv("STUB_CL_BUILD_FAIL")) return -11;
    /* STUB_CL_NO_WAVE64: the driver refuses the option for 64-wide waves; STUB_CL_NO_HINTS: everything but the plain text */
    if (w64 && getenv("STUB_CL_NO_WAVE64")) return -43;
    if (!((cl_prog *)p)->plain && getenv("STUB_CL_NO_HINTS")) return -11;
    return 0;
}
EXPORT int clGetProgramBuildInfo(void *p, void *d, unsigned w, size_t n, void *v, size_t *r) { (void)p; (void)d; (void)w; return put_str("", n, v, r); }
EXPORT int clReleaseProgram(void *p) { free(p); return 0; }
EXPORT void *clCreateKernel(void *p, const char *name, int *e)
{
    int i;
    if (((cl_prog *)p)->h2 != !strcmp(name, "fma_h2")) { if (e) *e = -46; return NULL; }   /* 4.1: fma_h2 only in the FP16 program */
    for (i = 0; i < NK; i++)
        if (!strcmp(name, kname[i])) {
            cl_kern *k = calloc(1, sizeof *k);
            k->fn.name = kname[i];
            k->fn.fp64 = ((cl_prog *)p)->fp64;
            if (e) *e = 0;
            return k;
        }
    if (e) *e = -46;
    return NULL;
}
EXPORT int clReleaseKernel(void *k) { free(k); return 0; }
EXPORT int clSetKernelArg(void *k, unsigned i, size_t sz, const void *v)
{
    cl_kern *kk = k;
    if (i >= 8 || sz > 16) return -51;
    if (sz == sizeof(void *) && is_buf(*(void *const *)v)) { void *data = (*(cl_buf *const *)v)->p; memcpy(kk->val[i], &data, sizeof data); }
    else memcpy(kk->val[i], v, sz);
    return 0;
}
EXPORT int clEnqueueNDRangeKernel(void *q, void *k, unsigned dim, const size_t *off, const size_t *g, const size_t *l, unsigned ne, void *const *wl, void **ev)
{
    cl_kern *kk = k;
    void *a[8];
    int i;
    (void)dim; (void)off; (void)ne; (void)wl;
    if (q == &g_q) n_cl_profq++;
    for (i = 0; i < 8; i++) a[i] = kk->val[i];
    if (!strcmp(kk->fn.name, "gemm_b")) {   /* OpenCL counts work-items: n/4 x n/4 in groups of 16 x 16 */
        int nn = *(int *)a[3];
        if (dim != 2 || !l || g[0] != (size_t)nn / 4 || g[1] != (size_t)nn / 4 || l[0] != 16 || l[1] != 16) {
            fprintf(stderr, "gpu_stub: gemm_b launched with the wrong shape (n = %d)\n", nn); abort();
        }
    }
    stub_exec(&kk->fn, a);
    new_ev(ev);
    return 0;
}
EXPORT int clEnqueueMarkerWithWaitList(void *q, unsigned ne, void *const *wl, void **ev) { (void)q; (void)ne; (void)wl; new_ev(ev); return 0; }
EXPORT int clGetEventInfo(void *ev, unsigned w, size_t n, void *v, size_t *r)
{
    int st = 0;   /* CL_COMPLETE; with STUB_EV_BUSY=N an event is "running" (1) for its first N questions */
    (void)ev; (void)w;
    n_evq++;
    if (g_cl_busy > 0) { g_cl_busy--; st = 1; }
    if (r) *r = 4;
    if (v && n >= 4) *(int *)v = st;
    return 0;
}
EXPORT int clGetEventProfilingInfo(void *ev, unsigned w, size_t n, void *v, size_t *r) { const cl_ev *e = ev; return put_u64(w == 0x1282 ? e->t0 : e->t1, n, v, r); }
EXPORT int clReleaseEvent(void *ev) { free(ev); return 0; }
EXPORT int clFinish(void *q) { (void)q; return 0; }
EXPORT int clFlush(void *q) { (void)q; return 0; }

/* CLBlast, row-major, no transpose: C = A * B */
#define BLAST_SIG(name, T) \
    EXPORT int name(int lay, int ta, int tb, size_t m, size_t n, size_t k, T al, void *a, size_t ao, size_t lda, void *b, size_t bo, size_t ldb, T be, void *c, size_t co, size_t ldc, void **q, void **ev)
#define BLAST_BODY(es) { (void)lay; (void)ta; (void)tb; (void)m; (void)k; (void)al; (void)ao; (void)lda; (void)bo; (void)ldb; (void)be; (void)co; (void)ldc; (void)q; \
    n_blas++; mat_mul(((cl_buf *)a)->p, ((cl_buf *)b)->p, ((cl_buf *)c)->p, (int)n, es); new_ev(ev); return 0; }
BLAST_SIG(CLBlastSgemm, float) BLAST_BODY(4)
BLAST_SIG(CLBlastDgemm, double) BLAST_BODY(8)
BLAST_SIG(CLBlastHgemm, uint16_t) BLAST_BODY(2)
