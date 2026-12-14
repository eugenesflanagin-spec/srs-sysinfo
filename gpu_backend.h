/* gpu_backend.h - the compute back ends behind GPU Burnin and "GPU Compute: Vulkan vs HIP vs CUDA vs
 * OpenCL" (bench_gpuburn.c, bench_gpucompare.c). Internal to SRS.
 *
 * Four back ends, each opened at run time with dlopen (no build or package dependency):
 *   gpuburn_vk.c   Vulkan compute (gpu_vk.c)               own kernels only
 *   gpuburn_rt.c   ROCm / HIP and NVIDIA CUDA              own kernels (hipRTC / NVRTC) + hipBLAS / cuBLAS
 *   gpuburn_cl.c   OpenCL (every platform is its own entry) own kernels + CLBlast when installed
 * One contract for all: a back end prepares one workload (prep), runs it any number of times (run),
 * and every run says how many results were WRONG; a wrong result is never turned into a speed.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_BACKEND_H
#define GPU_BACKEND_H

#include <stddef.h>
#include <string.h>

enum { GB_VULKAN, GB_HIP, GB_CUDA, GB_OPENCL, GB_N };
#define GB_LISTMAX 32               /* most devices one list() call returns */
extern const char *const gb_id[GB_N];      /* "vulkan", "hip", "cuda", "opencl" (CLI --backend words) */
extern const char *const gb_name[GB_N];    /* "Vulkan", "ROCm / HIP", "CUDA", "OpenCL" */

enum { GK_GEMM, GK_FMA, GK_COPY, GK_UPLOAD, GK_DOWNLOAD, GK_LATENCY,
       GK_VRAM,                     /* 3.0: GPU Burnin's VRAM pattern load (Vulkan only; the others answer GBP_UNSUPPORTED) */
       GK_PROBE,                    /* 3.0: its bandwidth probe - GK_COPY, but each run's compare of the last copy with its
                                       source is a submission of its own, outside the timed copies (Vulkan only) */
       GK_N };
/* GK_VRAM: run(c, reps | GB_VRAM_CHECK_ONLY, ...) compares reps parts with the pattern they hold and writes nothing (the
   closing check of the load: the last pattern of every part is read back too) */
#define GB_VRAM_CHECK_ONLY 0x40000000u
enum { GP_FP32, GP_FP16, GP_FP64, GP_INT32 };
/* GK_FMA takes GP_FP32, GP_FP64 and (4.1) GP_FP16: FP16 is PACKED PAIRS on every back end - 8 half2 chains per thread, values kept
   below 64 ("& 63") so every step is exact in half precision, the sum widened to float; 64 flops per thread per step, the host
   check of shaders/gpu/fma16.comp (16 values, mask 63). Vulkan: shaders/gpu/fma16.comp; HIP / CUDA / OpenCL: kernel fma_h2, a third
   program built only for this test (a compiler or driver without FP16 costs only this cell: GBP_UNSUPPORTED with a reason) */
enum { GV_OWN, GV_LIB, GV_FAST,             /* own kernel / vendor library (hipBLAS, cuBLAS, CLBlast) / GPU Burnin's register-blocked kernel (HIP, OpenCL) */
       GV_MX,                               /* 4.1: vendor library through its matrix-unit path - hipBLASLt (HIP), cuBLASLt (CUDA; under ZLUDA it
                                               runs on hipBLASLt): GK_GEMM, GP_FP16 only, FP16 in and out, FP32 accumulate. Loaded in prep
                                               (after open, i.e. after the ROCm-on-RDNA4 choice), never in available() / list(). Vulkan and
                                               OpenCL answer GBP_UNSUPPORTED with GB_MX_NA_VULKAN / GB_MX_NA_OPENCL */
       GV_OWN_MX };                         /* 4.2: SRS's own kernel on the matrix units: Vulkan through VK_KHR_cooperative_matrix
                                               (shaders/gpu/gemm16mx.comp); GK_GEMM + GP_FP16 only; HIP / CUDA / OpenCL answer
                                               GBP_UNSUPPORTED (see GB_OWNMX_NA_RT_FMT / GB_MX_NA_OPENCL) */

/* what prep returns */
enum { GBP_OK = 0, GBP_UNSUPPORTED = 1, GBP_ERROR = -1, GBP_HUNG = -2, GBP_LOST = -3 };

typedef struct {
    int backend;               /* GB_* */
    int index;                 /* position in this back end's own device list */
    char label[80];            /* column title: "Vulkan", "ROCm / HIP", "CUDA", "CUDA (ZLUDA)", "OpenCL (ROCm)", "OpenCL (Rusticl)" */
    char device[256];          /* device name */
    char runtime[200];         /* driver / runtime version text, recorded in results */
    char pci[16];              /* "0000:03:00.0" when known, else "" */
    char kind[24];             /* "GPU", "CPU", "software renderer" */
    double mem_bytes;          /* device memory, 0 = unknown */
    int is_cpu;                /* a CPU / software device: tests allowed, but marked CPU */
    int discrete;              /* a graphics card of its own (Vulkan's device type; 0 = integrated, other or unknown) */
    int has_lib;               /* a vendor GEMM library was found (hipBLAS / cuBLAS / CLBlast) */
    int fp16, fp64;            /* the device can do them (1) / does not say (0) */
    int zluda;                 /* CUDA call translated to AMD by ZLUDA */
    int rocm_rdna4;            /* 4.0: ROCm on an RDNA4 (gfx12xx) card - ROCm's OpenCL platform, a HIP device, or CUDA through ZLUDA (which runs on
                                  HIP): no context or queue before the user chose (gb_rocm_*) */
    char lib_note[320];        /* 4.1: what the library file scan (gpu_libscan.h) found about the FP16 vendor library, one plain-English line
                                  shown under the column as "FP16 library" (GB_LIBSCAN_NO_MX_FMT ...). Filled by list() (HIP, CUDA through ZLUDA):
                                  file reads only, no runtime call, no gate needed. "" = nothing to say: the library has matrix-unit kernels
                                  for the card, or the scan could not tell (never a guess) */
    int want_mx;               /* 4.2: set by the GPU Compute comparison on the copy it opens; only Vulkan reads it (GVK_OPEN_COOPMAT). GPU Burnin
                                  and GPU Benchmark never set it */
} gb_info;

/* 4.1: the longest one piece of GPU work may take in the comparison's large rows (one tenth of the 5 s watchdog): the front end's
   doubling rule (bench_gpucompare.c) and Vulkan's per-multiply check (gpuburn_vk.c) both use it */
#define GPUCMP_PIECE_MAX_S 0.5

typedef struct gb_ctx gb_ctx;

typedef struct {
    int backend;
    /* how the back end looks on this machine, without starting any GPU runtime where avoidable.
       Returns 1 when its libraries load; hint says what to install when not. */
    int  (*available)(char *hint, size_t hn);
    /* list the devices (this DOES start the runtime: hipInit / cuInit / clGetPlatformIDs / vkCreateInstance) */
    int  (*list)(gb_info *out, int max, char *why, size_t wn);
    int  (*open)(gb_ctx **c, const gb_info *d, int software_only, char *why, size_t wn);
    void (*close)(gb_ctx *c);
    /* prepare a workload. n: GEMM matrix side / FMA grid scale / bytes for COPY, UPLOAD, DOWNLOAD / rounds for LATENCY.
       work_per_run: floating-point operations (GEMM, FMA) or bytes (memory) of ONE run; max_reps: most reps it can take.
       GK_VRAM (3.0): n = the most bytes of video memory to fill (0 = 70 % of what the driver reports free, or half of the
       video memory when it reports nothing); the fill is cut into parts, and ONE rep reads back one part (every word is
       compared with the pattern written there the pass before) and writes it again with a new pattern. work_per_run =
       the bytes of one rep (read + write), max_reps = the number of parts (that many reps check the whole fill once;
       any number of reps can be run; reps | GB_VRAM_CHECK_ONLY only compares). GK_PROBE (3.0): as GK_COPY, but the copies
       alone are timed. */
    int  (*prep)(gb_ctx *c, int kind, int prec, int variant, size_t n, double *work_per_run, unsigned *max_reps);
    /* run reps repetitions inside one short submission. secs = device time (host time when no timer).
       wrong = results that did not match (0 = all right). Returns GBP_* (0 ok). */
    int  (*run)(gb_ctx *c, unsigned reps, double *secs, long *wrong);
    void (*release)(gb_ctx *c);          /* free what prep made */
    const char *(*error)(gb_ctx *c);     /* plain-English last error */
    /* optional (may be NULL): how this back end's own kernels were built and its transfers made, when that differs from the
       plain way ("" = nothing to say). Valid until close; shown under the column in the GPU Compute comparison */
    const char *(*note)(gb_ctx *c);
    /* optional (may be NULL): the caller is the GPU Compute comparison. Called once, right after open. Only then does a back
       end build its own kernels the tuned way (64-wide waves, the hinted text), time on the host or make its transfers as GPU
       copies. Without the call (GPU Burnin) everything is built, timed and queued exactly as before 2.6 */
    void (*compare)(gb_ctx *c);
    /* 4.1, optional (may be NULL): the wall seconds that the reference multiply of the last successful GK_GEMM prep took - the one
       multiply prep runs to get the result every run is checked against, from submit until it finished (host clock; its upload and its
       check are not included). 0 = not known. The comparison's large-matrix pass reads it to decide whether the next doubling of the
       size may be tried (bench_gpucompare.c: 8 x t x 1.5 <= GPUCMP_PIECE_MAX_S) */
    double (*ref_secs)(gb_ctx *c);
    /* 4.1, optional (may be NULL): how this back end made its GK_UPLOAD / GK_DOWNLOAD transfers in the comparison, one word: "plain"
       (blocking read / write from malloc'd memory, 4.0's way) or "copy" (a GPU copy from a system-memory buffer); NULL or "" = not said.
       NOT CALLED by anything at present: it was meant for a history-line key ("xfer=") that was dropped before 4.1 was released, so the
       history line has no such key. HIP / CUDA (gpuburn_rt.c) and OpenCL (gpuburn_cl.c) still fill it; kept, unused, for a later use */
    const char *(*xfer)(gb_ctx *c);
} gb_ops;

/* Waiting for a kernel launch (HIP, CUDA, OpenCL): these have no wait with a time limit, so SRS asks "finished?" in a
   loop, with the watchdog. For the launch round trip the loop does not sleep for the first GB_SPIN_S seconds (a 100 us
   sleep per question would be measured instead of the launch); after that, and in every other test, it sleeps between
   questions. */
#define GB_SPIN_S 0.002
static inline void gb_cpu_relax(void)
{
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}

extern const gb_ops *const gb_table[GB_N];
extern const gb_ops gb_vulkan, gb_hip, gb_cuda, gb_opencl;

/* "library missing" hints, one line each */
extern const char *const gb_hint[GB_N];

/* binding self-test: dlopen + dlsym only, no runtime start. Returns the number of symbols that did not
   resolve (0 = all), -1 when the library is not installed. */
int gb_bind_check(int backend, char *detail, size_t dn);

int gb_rt_bind_check(int cuda, char *detail, size_t dn);     /* gpuburn_rt.c: HIP (0) or CUDA (1) */
int gb_cl_bind_check(char *detail, size_t dn);             /* gpuburn_cl.c */

/* CUDA as the NVIDIA CUDA toolkit question sees it (gpuburn_rt.c; dlopen only, no runtime start). recheck = 1 looks
   for libnvrtc again (after an install). Returns libcuda != 0. Always 0 / empty off 64-bit Linux. */
typedef struct {
    int libcuda;               /* a libcuda loaded (NVIDIA's or ZLUDA's) */
    int runtime_ok;            /* ... and has every symbol SRS uses */
    int zluda;                 /* that libcuda is ZLUDA (CUDA translated to an AMD GPU) */
    int nvrtc;                 /* the runtime compiler libnvrtc loaded */
    int nvrtc_major, nvrtc_minor;
    char cuda_lib[256], nvrtc_lib[256];
} gb_cuda_state;
int gb_cuda_probe(gb_cuda_state *st, int recheck);

/* the test mode is on: the caller asked for it (so) or SRS_GPU_SOFTWARE_ONLY=1 is set. Every open() checks this,
   so a test run can never start a real GPU runtime. The rule before the user's Yes: available() and gb_cuda_probe may
   dlopen / dlsym a library (no hipInit / cuInit / OpenCL platform query); gb_cuda_probe also loads nothing in the test
   mode unless SRS_CUDA_LIB names the library. 3.0 RTM M12: on a PC without an NVIDIA graphics card CUDA's available()
   only looks for the file (nothing is loaded), and only ZLUDA's libcuda / libnvrtc / libcublas are ever loaded
   (gpuburn_rt.c) */
int gb_software_only(int so);
/* 4.0 (fix round 5, I-2): in the test mode HIP and CUDA are never listed, picked or started - by GPU Burnin (gpuburn_list,
   Auto, the run) and GPU Compute alike: no software renderer exists for them, and listing them would start hipInit / cuInit
   (ZLUDA's cuInit is a hipInit) without the ROCm-on-RDNA4 choice. The reason the device list and the run give */
#define GB_SOFTWARE_ONLY_NO_RT "left out - software renderers only (no software renderer exists for HIP / CUDA)"

/* ---- 4.0: ROCm (HIP and OpenCL) on an RDNA4 card (owner, 2026-12-09; HIP since 2026-12-10) ----
   ROCm compute has hung the GPU on this kind of card (MES hang, MODE1 reset: the screen goes black for a moment, video memory is lost):
   first through ROCm's OpenCL platform, then through HIP while the OpenCL column had been skipped. SRS warns and lets the user choose,
   one choice for every ROCm path (HIP, ROCm's OpenCL, CUDA through ZLUDA); it never skips by itself. One rule for all ROCm (fix rounds
   3-5): ROCm starts on EVERY AMD card, so the question is asked whenever an RDNA4 card (or one that cannot be told) is anywhere in the
   PC (gb_rocm_any_rdna4, /sys only), whichever card is tested. The choice comes before hipInit / ZLUDA's cuInit and before any ROCm
   OpenCL context; ROCm's OpenCL platform and device names are still listed (the OpenCL loader's query, clGetPlatformIDs) before it,
   by the owner's ruling of 2026-12-09. Every open() refuses a gb_info with rocm_rdna4 unless the choice is ALLOW. */
enum { GB_ROCM_ASK = 0,    /* nobody chose yet: nothing is opened on that pair */
       GB_ROCM_ALLOW,      /* "Carry on anyway" / --allow-rocm-rdna4 (--allow-rocm-opencl-rdna4 still accepted) */
       GB_ROCM_AVOID };    /* "Skip ROCm on this card" / --skip-rocm-rdna4 (--skip-rocm-opencl-rdna4 still accepted) */
/* 1 = this OpenCL platform + device is ROCm on RDNA4, or cannot be told from it. No OpenCL call: the platform's name / vendor / version,
   the device's name and board name, and gc_major (gb_rocm_gc_major, -1 = unknown). The kernel's word wins; without it the name decides
   (gfx12xx, RX 9070 / 9060 ...). FAIL SAFE: on the ROCm platform a device that is not clearly another generation (a gfx id that is not
   gfx12, or a kernel GC major other than 12) counts as RDNA4 - a missed card would mean no warning */
int  gb_rocm_rdna4_match(const char *plat_name, const char *plat_vendor, const char *plat_version, const char *dev_name, const char *board_name, int gc_major);
/* 1 = the CUDA library SRS would use is ZLUDA's (CUDA translated to ROCm's HIP), known after dlopen alone - no cuInit (gpuburn_rt.c,
   gb_cuda_probe) */
int  gb_cuda_zluda(void);
/* 1 = back end b runs on ROCm's HIP runtime: HIP itself, or CUDA through ZLUDA. Such a back end is classified from /sys before it is
   listed (its list starts the runtime: hipInit / ZLUDA's cuInit) */
static inline int gb_rocm_hip_backend(int b) { return b == GB_HIP || (b == GB_CUDA && gb_cuda_zluda()); }
/* 1 = this OpenCL platform is ROCm's (AMD's own runtime; never Rusticl, Clover, PoCL or another maker's). No OpenCL call: names only */
int  gb_rocm_platform(const char *plat_name, const char *plat_vendor, const char *plat_version);
/* a HIP device (or ZLUDA's CUDA device, which runs on HIP): the same rule, ROCm by definition; pci = what the runtime said ("" = unknown) */
int  gb_rocm_hip_rdna4(const char *pci, const char *dev_name);
/* from /sys alone (no GPU runtime): 1 = the card at pci is RDNA4 (GC major 12), or an AMD card / a PCI address whose generation cannot
   be read (fail safe); pci "" or NULL = any AMD display controller in the PC is (or the folder cannot be read). No gate uses it since
   fix round 3 (they all use gb_rocm_any_rdna4); kept for the unit test of the per-card reading */
int  gb_rocm_card_rdna4(const char *pci);
/* (fix round 3, F-1) the whole PC, whatever card is tested: 1 = some AMD card is RDNA4 or cannot be told. hipInit and ZLUDA's cuInit
   start ROCm on EVERY AMD card, so HIP and ZLUDA's CUDA are gated on this, not on the tested card */
int  gb_rocm_any_rdna4(void);
/* the kernel's own word for the card's graphics generation, read only: <root>/sys/bus/pci/devices/<pci>/ip_discovery/die/0/GC/0/major
   (12 = RDNA4). -1 = no PCI address or no such file. root "" = the real /sys; a test passes a made-up tree */
int  gb_rocm_gc_major(const char *root, const char *pci);
const char *gb_rocm_sysfs_root(void);                /* "" = the real /sys; the made-up root of a test (SRS_TESTING=1 + absolute SRS_TEST_SYSFS_ROOT) */
/* 1 = a start was refused only because the user has not chosen yet (the command line then may ask on a terminal) */
int  gb_rocm_pending(void);
void gb_rocm_pending_set(int v);
void gb_rocm_choice_set(int choice);
int  gb_rocm_choice(void);
const char *gb_rocm_warning(void);                   /* the plain-English question, one text for window and command line */
const char *gb_rocm_flag_allow(void);                /* "--allow-rocm-rdna4" */
const char *gb_rocm_flag_skip(void);                 /* "--skip-rocm-rdna4" */
int  gb_rocm_flag(const char *arg);                  /* GB_ROCM_ALLOW / GB_ROCM_AVOID for the flags (new and 4.0 pre-release names), else -1 */
const char *gb_rocm_report_line(int choice);         /* the line the saved report carries ("" for GB_ROCM_ASK) */
/* the command line's refusal: warning + how to answer (what a program prints to stderr before exit 2) */
const char *gb_rocm_refusal(void);

/* which device of back end b is the one at PCI address pci (any back end), else -1 */
int gb_find_by_pci(const gb_info *l, int n, const char *pci);

/* ---- 4.1: texts every back end and both GPU pages share (so the window, the command line and the guide say the same) ---- */
/* the reason in the GV_MX cell of a back end without a matrix-unit path. 4.2: Vulkan has one, but not through a vendor library (GV_OWN_MX) */
#define GB_MX_NA_VULKAN   "Vulkan has no vendor library; its matrix-unit row is SRS's own kernel (\"FP16 matrix multiply, own kernel, matrix units\")"
#define GB_MX_NA_OPENCL "OpenCL has no access to the matrix units"
#define GB_MX_NA_LIB_FMT "%s is not installed"                       /* "hipBLASLt", "cuBLASLt" */
/* 4.2: the reason in the GV_OWN_MX cell of HIP and CUDA (rt_prep, before any runtime call, build or library load) */
#define GB_OWNMX_NA_RT_FMT "SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through %s (the vendor-library matrix-unit row)"   /* "hipBLASLt", "cuBLASLt" */
/* OpenCL answers GB_MX_NA_OPENCL ("OpenCL has no access to the matrix units") for both matrix-unit rows */
/* 4.2: the reason in the Vulkan matrix-unit cell (GV_OWN_MX) when the device cannot run SRS's own matrix-unit kernel (gpu_vk.c, gvk_open_ex
   with GVK_OPEN_COOPMAT: the first check that fails gives it). Exact copy: the guide quotes them */
#define GB_OWNMX_NA_NO_EXT    "this Vulkan driver has no VK_KHR_cooperative_matrix, Vulkan's way to the matrix units"
#define GB_OWNMX_NA_OFF       "this Vulkan driver lists VK_KHR_cooperative_matrix but does not offer it for compute shaders"
#define GB_OWNMX_NA_NEEDS_FMT "this Vulkan driver lacks %s, which SRS's matrix-unit kernel needs"   /* "16-bit storage", "the Vulkan memory model", "full subgroups (subgroup size control)", "FP16 shader arithmetic" */
#define GB_OWNMX_NA_NO_SHAPE  "the driver offers no FP16 matrix-unit shape (FP16 inputs, FP32 sums, 8 or 16 wide)"
#define GB_OWNMX_NA_LAYOUT    "the driver's subgroup sizes do not fit SRS's matrix-unit kernel"
#define GB_OWNMX_NA_NOT_ASKED "SRS's matrix-unit kernel runs only in GPU Compute"
#define GB_OWNMX_NA_CREATE "the Vulkan driver refused to switch on its cooperative matrices (creating the device with them failed)"
/* 4.2: the reason when GV_OWN_MX is asked for in another precision than FP16 */
#define GB_OWNMX_FP16_ONLY "the matrix-unit rows are FP16 only"
/* 4.2: Vulkan's note under its column (gb_ops.note) once a GV_OWN_MX prep succeeded on the context: the shape M x N x K, the workgroup
   size and the subgroup size the kernel runs at (shaders/gpu/gemm16mx.comp) */
#define GB_OWNMX_NOTE_FMT "FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of %u x %u x %u (FP16 in, FP32 sums), %u threads per workgroup in subgroups of %u"
/* appended to GB_OWNMX_NOTE_FMT when the Vulkan device is a software renderer (lavapipe): its "matrix units" run on the CPU */
#define GB_OWNMX_NOTE_SW " (a software renderer: the matrix units are emulated on the CPU)"
/* appended to GB_OWNMX_NOTE_FMT on every other (hardware) device: what SRS knows about the driver's choice and what it does not
   (the same words as the User Guide and the release notes) */
#define GB_OWNMX_NOTE_HW " (the Vulkan driver decides how it runs them; SRS checked the machine code only of RADV for a Radeon RX " \
                         "9070 XT, gfx1201, where it uses the matrix units. On other drivers and cards SRS cannot tell whether the " \
                         "driver uses the matrix units or ordinary vector instructions)"
/* the reason in a FP16 multiply-add cell that cannot run */
#define GB_FMA16_NA_CL_EXT "this OpenCL driver has no FP16 (cl_khr_fp16)"
#define GB_FMA16_NA_REFUSED_FMT "%s refused the FP16 kernel"          /* "hipRTC", "NVRTC", "the OpenCL compiler", "the CUDA driver" */
#define GB_FMA16_NA_CUDA_SM "FP16 arithmetic needs compute capability 5.3 or newer"
/* the note under an FP16 multiply-add row (shown only when an FP16 row ran). GPU Benchmark: GB_FP16_NOTE_SAME_RATE when gb_fp16_same_rate()
   says so, else GB_FP16_NOTE_PACKED. GPU Compute (4.1 fix round 3, review I-3): GB_FP16_NOTE_CMP_SAME_RATE when gb_fp16_same_rate() says
   so for a column whose FP16 chain ran, else GB_FP16_NOTE_PACKED. The comparison has a note of its own because the GPU Benchmark's 1.04x
   is Vulkan's: in GPU Compute the FP32 chain of the other back ends is slower than Vulkan's, so their FP16 chain comes out well above
   their own FP32 row. Measured on a Radeon RX 9070 XT, three runs of 2026-12-12 (FP16 chain / the same column's FP32 chain): Vulkan
   1.06-1.07x, ROCm / HIP 0.92-1.42x, CUDA (ZLUDA) 2.39-2.77x, OpenCL (ROCm) 1.32-1.41x, OpenCL (Rusticl) 1.49-1.53x */
#define GB_FP16_NOTE_PACKED "FP16 multiply-add here works on packed pairs (two FP16 values per instruction)."
#define GB_FP16_NOTE_SAME_RATE "FP16 multiply-add here works on packed pairs (two FP16 values per instruction). On Radeon RX 7000 and 9000 cards " \
                               "packed FP16 at about the FP32 speed is expected, not a fault (measured on a Radeon RX 9070 XT: about 1.04x); on " \
                               "these cards FP16 is faster mainly through the card's matrix units (GPU Compute's matrix-unit rows)."
#define GB_FP16_NOTE_CMP_SAME_RATE "FP16 multiply-add here works on packed pairs (two FP16 values per instruction). On Radeon RX 7000 and 9000 " \
                                   "cards packed FP16 is not expected to be twice as fast as FP32. How the FP16 chain compares with a column's " \
                                   "own FP32 chain depends on the back end and its compiler: a column whose FP32 chain is slower than Vulkan's " \
                                   "can show its FP16 chain well above it, and that is no fault (measured on a Radeon RX 9070 XT: 1.06x on " \
                                   "Vulkan, 0.9x to 2.8x on the other back ends). On these cards FP16 is faster mainly through the matrix " \
                                   "units (the matrix-unit rows: SRS's own kernel on Vulkan, hipBLASLt / cuBLASLt on ROCm and CUDA)."
/* 1 = an AMD GPU of the RDNA3 / RDNA4 generations, where packed FP16 at about the FP32 speed is expected: the Radeon RX 7000 / 9000
   cards, and also the Radeon graphics built into processors with the same graphics core (GC 11.x / 12.x, e.g. the Radeon 780M /
   890M). Measured only on a Radeon RX 9070 XT (GPU Benchmark, Vulkan: packed FP16 about 1.04x FP32 in five 60 s runs, 1.037 to
   1.048); the wording in the note is SRS's own measurement, not a maker's rating. gc_major from gb_rocm_gc_major() (11 or 12; -1 = unknown), else the device name
   ("Radeon RX 7..." / "Radeon RX 9...", "gfx11..." / "gfx12...") */
static inline int gb_fp16_same_rate(int gc_major, const char *dev_name)
{
    const char *p;
    if (gc_major >= 0) return gc_major == 11 || gc_major == 12;
    if (!dev_name) return 0;
    if ((p = strstr(dev_name, "gfx")) && p[3] == '1' && (p[4] == '1' || p[4] == '2') && p[5] >= '0' && p[5] <= '9') return 1;
    if ((p = strstr(dev_name, "Radeon RX ")) && (p[10] == '7' || p[10] == '9') && p[11] >= '0' && p[11] <= '9') return 1;
    return 0;
}

/* ---- kernels that HIP, CUDA and OpenCL share (gpu_kernels.h) ---- */
#endif
