/* bench_gpuburn.h - GPU Burnin: keep a GPU fully busy with repeated large matrix multiplications and COUNT
 * COMPUTE ERRORS (bench_gpuburn.c), new in SRS 2.2. Inspired by gpu-burn (Ville Timonen, BSD-2-Clause,
 * github.com/wilicc/gpu-burn) and its ROCm port: the first result of the multiplication is the reference,
 * every later result is compared with it on the GPU, and any difference is an error. 0 errors = PASS.
 *
 * Back ends (gpu_backend.h): Vulkan, ROCm / HIP, CUDA, OpenCL (each platform on its own), chosen by the user;
 * "Auto" means Vulkan when it is there. All are opened with dlopen: no build dependency, no extra app.
 *
 * Safety: nothing starts by itself (the caller asks first); the work is cut into short pieces (about 20 ms of
 * GPU time each) so the desktop stays responsive; the run ends by itself on any driver error, device lost,
 * a piece that takes far too long, or a GPU temperature at the limit (junction/hotspot when the card reports
 * one, else the edge temperature). Clocks, voltages and fans are never touched. Stop works at any time.
 *
 * 3.0: a second load, "VRAM pattern (checked)" (gpuburn_cfg.load = GPUBURN_LOAD_VRAM, Vulkan only): most of the free
 * video memory is filled with changing patterns (an address hash, its inverse, a checkerboard, a walking one), part by
 * part, and every value is read back and compared with what was written there the pass before - one wrong value is an
 * error and the run FAILS at once, like the matrix load's wrong results. Before the end every part is read back once more
 * without a new pattern (the closing check), and a run that could not read every part back at least once and do the
 * closing check ends early (GBE_INCOMPLETE). The temperature limit also watches the memory's own sensor when the card
 * has one. At the end of the run a bandwidth probe follows: GPU_BURN_PROBE_RUNS timed runs of short copies inside video
 * memory (the GPU benchmark's own copy, the last copy of each run compared with its source outside the timed part), the
 * median reported as the run's bandwidth (gpuburn_dev.bw). Graphics memory re-sends data that arrived wrong without an error, so memory
 * clocked too fast can show no wrong values and only get slower: SRS Burner's "Find best VRAM speed" judges both.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BENCH_GPUBURN_H
#define BENCH_GPUBURN_H

#include "gpu_backend.h"
#include "sec.h"

#define GPUBURN_MAXDEV 16
#define GPUBURN_ALL (-2)            /* gpuburn_cfg.device: every device of the chosen back end */
#define GPUBURN_AUTO (-1)           /* gpuburn_cfg.backend: Vulkan if it has a device, else the first back end that has one */
enum { GPUBURN_LOAD_COMPUTE, GPUBURN_LOAD_VRAM };   /* gpuburn_cfg.load (3.0) */
#define GPU_BURN_PROBE_RUNS 7       /* the VRAM load's bandwidth probe: this many short copies, the median */
#define GPU_BURN_PROBE_MB 256       /* ... of this many MiB each (more than any GPU's last-level cache); 4 on a software renderer */
#define GPU_BURN_SOFT_FILL_MB 32    /* the VRAM load on a software renderer (tests: its "video memory" is the PC's RAM) */
#define GPU_BURN_PROBE_REPS_MAX 256 /* the most copies in one timed run of the probe (gpu-burn --probe-reps 1 .. this) */

/* GPU sensors read from hwmon (amdgpu; best effort for i915, xe, nouveau); -1 = not available */
typedef struct {
    double edge_c, junction_c, mem_c, power_w, clock_mhz, fan_rpm;
    double vddgfx_mv;                /* 4.2.1: the GPU core voltage (hwmon in0_input, "vddgfx" on amdgpu), -1 = none */
} gpu_sensors;

enum { GBS_RUNNING, GBS_DONE, GBS_STOPPED, GBS_ABORTED, GBS_FAILED };   /* per GPU: failed = compute errors found */

typedef struct {
    char label[80], device[256], runtime[200];
    int state;                       /* GBS_* */
    long iterations;                 /* matrix multiplications done */
    long errors;                     /* wrong results found (0 = pass) */
    int n;                           /* matrix side in use */
    int variant;                     /* GV_* kernel in use: own (gemm_r), library, or HIP's register-blocked gemm_b */
    double elapsed, gflops, gflops_avg, iter_per_s;
    gpu_sensors now, max;
    int pulse_idle;                  /* 4.2.1, a pulsed load: 1 while this GPU waits in an idle part of the pulse */
    char note[240];                  /* why it ended early ("" = ran to the end) */
    int not_started;                 /* All GPUs: this one could not start (the others went on); not an early end of the run */
    int no_temp;                     /* a GPU that reports no temperature to SRS: the temperature limit is NOT active for it */
    /* 3.0, the VRAM pattern load (gflops / gflops_avg are then GB/s of the pattern passes, iterations the parts checked) */
    double fill_mb;                  /* video memory filled (MiB), in fill_parts parts */
    int fill_parts;
    double bw;                       /* the bandwidth probe: the median of its timed runs (GB/s; -1 = none: stopped, or it failed) */
    int probe_mb, probe_runs;        /* its buffer (MiB) and how many timed runs were measured */
    int probe_reps;                  /* copies in each timed run (the same in every step of a search: gpuburn_cfg.probe_reps) */
    int partial;                     /* 3.0 RTM L57: a graphics card with less than 1 GiB filled: only part of its video memory
                                        (fill_mb of vram_mb MiB; vram_mb 0 = unknown) was tested - said in the result */
    double vram_mb;
    int probe_small;                 /* 3.0 RTM L57: the probe's buffer had to shrink below GPU_BURN_PROBE_MB (probe_mb MiB): small
                                        enough to fit in a GPU's cache, so no bandwidth was measured */
    long passes;                     /* whole pattern passes over the fill (every part read back and written anew) */
    int closing;                     /* 1 = the closing check ran: every part's last pattern was read back too. A VRAM run
                                        passes only with passes >= 1 and closing = 1 (3.0 phase 9 triple check) */
} gpuburn_dev;

typedef struct {
    int ndev;
    gpuburn_dev dev[GPUBURN_MAXDEV];
    double elapsed, total;           /* seconds so far / planned */
    int running;
} gpuburn_snap;

/* why a run ended (2.6.0, for gpu-burn --json): the engine's own reason, so callers need not read the message text */
enum { GBE_NONE,          /* ran to the end */
       GBE_USER,          /* stopped by the user */
       GBE_ERRORS,        /* compute errors found */
       GBE_NOTSTARTED,    /* no device, back end missing, the GPU could not be opened or prepared */
       GBE_TEMP,          /* the temperature limit */
       GBE_HUNG,          /* the GPU did not answer in time */
       GBE_LOST,          /* device lost */
       GBE_RUNTIME,       /* the GPU runtime reported an error */
       GBE_INCOMPLETE };  /* 3.0, no verdict: the VRAM load was too short to read every part of the fill back (and the closing
                             check; no bandwidth then); 3.0 RTM final fixes: the compute load's set-up took more than half of
                             the run (F15), or c.verdict said kernel-log lines were lost (F8) */

typedef struct {
    int rc;                          /* what bench_gpuburn returned */
    int end;                         /* GBE_* */
    int backend;                     /* the GB_* back end that ran, -1 = none */
    char pci[16];                    /* the first device's PCI address, "" when the back end does not tell */
    char pcis[GPUBURN_MAXDEV * 17];  /* every device of the run, separated by commas (All GPUs; 3.0 Codex review run 3 F16: the
                                        kernel-log verdict and the JSON's kernel events cover each of them) */
    char reason[300];                /* why it ended early or could not start ("" = ran to the end) */
    gpuburn_snap snap;               /* the final numbers of every device */
} gpuburn_result;

typedef void (*gpuburn_cb)(const gpuburn_snap *s, void *ud);   /* ~2 times a second, from the thread that called bench_gpuburn */

typedef struct {
    int backend;                     /* GB_*, or GPUBURN_AUTO */
    int device;                      /* index in the back end's list (gpuburn_list), GPUBURN_ALL, or -1 = default (first) */
    char device_pci[16];             /* when set (and device is -1): the GPU at this PCI address, looked up in the back end's
                                        own list only after the user said yes (the GUI names GPUs from the Vulkan list) */
    int prec;                        /* GP_FP32 (default) or GP_FP64 */
    double seconds;                  /* default 60; 1 .. 86400 */
    double limit_c;                  /* stop at this GPU temperature; default 100 */
    double mem_limit_c;              /* 3.1: --load vram stops at this memory temperature (0 = limit_c; SRS Burner's VRAM search
                                        caps it at the memory's own critical temperature minus 5 C) */
    int software_only;               /* tests: refuse anything that is not a software renderer. Without it a CPU / software
                                        device (llvmpipe, PoCL) is never burned: "All GPUs" and the default skip it */
    int n_max;                       /* largest matrix side (default 4096; tests use 64) */
    double pulse_on_s, pulse_off_s;  /* 4.2.1 (--pulse ON:OFF, the compute load only): full load for pulse_on_s, then idle for
                                        pulse_off_s, again and again (burner_pulse.h); 0 = a steady load. seconds stays wall
                                        time, idle parts included, and every check and stop of the run goes on in the idle
                                        parts (the temperature, the user's stop, the caller's kernel-log watch) */
    int load;                        /* GPUBURN_LOAD_COMPUTE (default) or GPUBURN_LOAD_VRAM (3.0; Vulkan only) */
    double vram_mb;                  /* the VRAM load: the most video memory to fill (MiB; 0 = 70 % of what the driver reports
                                        free; an integrated GPU at most GB_VRAM_SMALL_MB). On a software renderer at most
                                        GPU_BURN_SOFT_FILL_MB */
    int probe_reps;                  /* the VRAM load's bandwidth probe: copies in each timed run (0 = worked out from the first
                                        copy; gpu-burn --probe-reps, which SRS Burner's VRAM search passes from its second step
                                        on, so every step's probe is the same) */
    gpuburn_cb cb;
    void *ud;
    gpuburn_result *res;             /* optional: filled when the run is over (also when it could not start) */
    /* optional (2.6.0, gpu-burn --watch-kernel): asked once, when the load has ended and BEFORE the report file and the
       history line are written (ud as for cb; rc is what bench_gpuburn is about to return, pci the first device's
       address). A return of 1 with a sentence in msg means something outside the test's own numbers (a GPU reset in
       the kernel log) makes the run a failure: the saved report and the history line then say FAIL with that
       sentence, never PASS. bench_gpuburn's return value and *res are not changed by it. Not asked when nothing ran.
       3.0 RTM final fixes (F8): a return of 2 with a sentence, for a run that would have passed (rc 0), means the run has
       NO verdict (kernel-log lines were lost): bench_gpuburn then returns -2 with that sentence (res->end GBE_INCOMPLETE) and
       the report and history line say NO VERDICT. */
    int (*verdict)(void *ud, int rc, const char *pci, char *msg, size_t n);
} gpuburn_cfg;

void gpuburn_cfg_default(gpuburn_cfg *c);
/* the devices of one back end for the pick list (starts that back end's runtime). Returns the count, 0 = none
   (why says why / what to install), -1 = back end missing */
int  gpuburn_list(int backend, gb_info *out, int max, char *why, size_t wn);
const char *gpuburn_stage(void);       /* "GPU Burnin: 12 s of 60 s, 0 errors" while running, "" when idle */
/* run, render into o (may be NULL) and ~/.cache/srs/bench-gpuburn.txt, add a history line (both say FAIL when
   c->verdict says so, whatever the test's own numbers were).
   0 PASS, 1 stopped by the user (no errors so far), 2 FAIL (compute errors found), -1 not started (why says why),
   -2 ended early by a safety rule (why says which; results so far are shown). When a GPU driver call does not
   come back at all, the run ends after a bounded wait, that worker thread is left behind and the GPU stays
   claimed (gpu_busy) until SRS is restarted. */
int  bench_gpuburn(const gpuburn_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn);

/* sensors, also usable on their own */
typedef struct gpu_hw gpu_hw;
gpu_hw *gpu_hw_open(const char *pci);                   /* NULL when the card has no hwmon; tests: SRS_TEST_SYSFS_ROOT
                                                           is put in front of /sys (a made-up card) */
void gpu_hw_read(gpu_hw *h, gpu_sensors *s);
void gpu_hw_close(gpu_hw *h);

#endif
