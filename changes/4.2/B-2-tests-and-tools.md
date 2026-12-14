GPU Compute, Vulkan matrix-unit row (part B): tests, shader and developer tools.

### Added

- **Tests: coopmat-probe-test (the toolchain gate).** `tests/coopmat-probe-test.sh` builds a small cooperative-matrix shader
  (`tests/coopmat_probe.comp`) and a stand-alone program (`tests/coopmat_probe.c`) and runs the multiply on lavapipe
  only. The shader follows SRS's own rules: the Vulkan 1.1 target, the tile shape and workgroup size as specialization
  constants, the full-subgroups flag, a 2-D dispatch, FP32 sums turned into FP16 outside the cooperative matrix (no FP16
  accumulator type is used anywhere: FP32 sums by choice, exact and the same as the vendor-library row, and a driver need
  not offer FP16 sums), and the 0 / 1 input pattern of `gpu_fill.h`. Every element of the result is checked against a
  host sum; a deliberately spoiled value must be caught. The test also checks that lavapipe lists the 8 x 8 x 8 FP16
  shape, runs at 64 x 64 and 128 x 128, and, when the Khronos validation layer is installed, that the run has no
  validation errors. If a Mesa update ever drops the extension from lavapipe, this test fails with a clear message
  instead of the later tests failing in confusing ways. Added to `BENCHTESTS`.
- The probe prints a `PIN|0 or 1|sg=N` line: whether the subgroup size was pinned (with the required-subgroup-size
  structure, which needs the subgroup-size-control feature switched on) and the size it ran at. The Vulkan layer uses the
  same rule.
- **Developer tool: `tools/vk-isa-dump` learns cooperative matrices.** New options: `--spv FILE NAME` dumps a SPIR-V
  file under a name, `--spec M,N,K,L` passes specialization constants 0..3 (tile shape and workgroup size), and
  `--coopmat` creates the device the way the probe does (cooperative matrix, memory model, 16-bit storage, FP16,
  subgroup-size control with both of its switches on), prints the driver's shape list as `SHAPE|...` lines, builds
  with the full-subgroups flag and pins the subgroup size by the probe's rule. It prints
  `SUBGROUP|property=..|min=..|max=..|pinned=..|executable=..` for every build; `--spec`'s L must be 4 x the pinned
  size, otherwise it prints that line with `executable=none` and builds nothing. The summary line always ends with
  `wmma=N`, the number of `v_wmma_*` instructions in the final assembly (a `wmma in ...` line shows any other place the
  word appears). It still never runs a shader and still refuses to start without the drm-shim unless `--real-device`.
- **RADV gate, checked without the card** (Mesa's AMDGPU noop drm-shim, `AMDGPU_GPU_ID=gfx1201`, inside the no-GPU
  sandbox; the dump is not part of the repository). The probe shader was built at 16 x 16 x 16 with a workgroup of 128:
  - device: AMD Radeon RX 9070 XT (RADV GFX1201), Vulkan 1.4.370;
  - RADV offers 20 shapes, all 16 x 16 x 16 at subgroup scope (`SHAPE|M|N|K|A|B|C|R|scope|sat`):
    `16|16|16|1000491002|1000491002|1|1|3|0`, `16|16|16|1000491002|1000491003|1|1|3|0`,
    `16|16|16|1000491003|1000491002|1|1|3|0`, `16|16|16|1000491003|1000491003|1|1|3|0`, `16|16|16|7|7|9|9|3|0`,
    `16|16|16|7|7|5|5|3|0`, `16|16|16|7|7|5|5|3|1`, `16|16|16|7|3|9|9|3|0`, `16|16|16|7|3|5|5|3|0`,
    `16|16|16|7|3|5|5|3|1`, `16|16|16|3|7|9|9|3|0`, `16|16|16|3|7|5|5|3|0`, `16|16|16|3|7|5|5|3|1`,
    `16|16|16|3|3|9|9|3|0`, `16|16|16|3|3|5|5|3|0`, `16|16|16|3|3|5|5|3|1`, `16|16|16|0|0|0|0|3|0`,
    `16|16|16|1000141000|1000141000|1000141000|1000141000|3|0`, **`16|16|16|0|0|1|1|3|0`** (FP16 x FP16 -> FP32, the
    one SRS uses) and `16|16|16|1000141000|1000141000|1|1|3|0`;
  - `SUBGROUP|property=64|min=32|max=64|pinned=32|executable=32`: the driver built the probe at the subgroup size
    SRS's layout assumes;
  - `SUMMARY probe: wmma=1`: one `v_wmma_f32_16x16x16_f16` in the final assembly, inside the k loop, so each step of
    the multiply runs on the matrix units. 48 VGPRs, no spills, 4096 bytes of LDS.
- **`gpu_coopmat.h` (shape choice and block layout) and its unit test.** Plain functions with no Vulkan types, used by the
  Vulkan layer and the new row: `gk_cm_pick` chooses the shape (FP16 inputs, FP32 sums, subgroup scope, not saturating, tiles
  of 8 or 16, K of 8, 16 or 32; 16 x 16 x 16 first, otherwise the biggest), `gk_mx_layout_for` gives the block (2 x 2 subgroups
  with 2 x 2 tiles each, 64 x 64 at 16 x 16 x 16), the side that runs (rounded down to a multiple of 64, at least 64), the grid
  and the workgroup size, `gk_mx_check_pos` lists the host check's sample positions (every position of a block once, in many
  different blocks spread over the matrix) and `gk_half_to_d` converts FP16 bits exactly. `tests/gpu_coopmat_unit.c` (62 checks) covers RADV's real
  shape list, lavapipe's, an NVIDIA-style list, six "no shape" cases, the layouts at 16 x 16 x 16 (subgroup 32 and 64), 8 x 8 x 8
  and 16 x 8 x 16, the size rounding, the refusals, the sample positions and the conversion. It runs first in
  `tests/bench-gpu-test.sh` and in `make test-rocm`, built with the address and undefined-behaviour checkers. This is the only
  automated cover of the 16 x 16 x 16 path, which lavapipe cannot run. `tests/coopmat_probe.c` now uses `gk_cm_pick`,
  `gk_mx_layout_for` (for the workgroup size) and `gk_half_to_d` instead of its own copies; its output is unchanged.
- **Vulkan layer: cooperative matrices only when GPU Compute asks.** `gpu_vk.c` gets `gvk_open_ex`, which is the old
  `gvk_open_pci` with a `flags` argument (`gvk_open_pci` now calls it with 0). Only with `GVK_OPEN_COOPMAT` does it look at
  cooperative matrices, and it switches them on only when every check passes, in this order: the extension
  `VK_KHR_cooperative_matrix` is listed; it is offered for compute shaders; the device has FP16 arithmetic, 16-bit storage,
  the Vulkan memory model and full subgroups; the driver's shape list has a shape `gk_cm_pick` takes; and the block layout
  fits the subgroup size SRS runs at (pinned to the smallest size when the driver can pin compute shaders, as the probe
  does). The first check that fails is the reason (`GB_OWNMX_NA_*` in `gpu_backend.h`, kept in `gvk_dev.cm_why`), and the
  device is then opened exactly as in 4.1. When all pass, the extensions are switched on whenever the device lists them
  (whatever its Vulkan version), with exactly the features the kernel needs, including subgroup-size control when the
  size is pinned. Without the flag nothing new is asked for or switched on: the reason is "SRS's matrix-unit kernel runs
  only in GPU Compute". The Vulkan back end passes the flag only when `gb_info.want_mx` is set, which only the GPU Compute
  comparison does; GPU Burnin and GPU Benchmark never set it. `vkGetInstanceProcAddr` is now looked up as
  well, outside the table of required functions: without it there are no cooperative matrices (the reason is then the
  "no VK_KHR_cooperative_matrix" one), and Vulkan still works for everything else.
- **Spec-constant pipelines.** `gvk_pipeline_spec` builds a compute pipeline with specialization constants (ids 0, 1,
  2 ... , 4 bytes each), stage flags (`GVK_STAGE_FULL_SUBGROUPS`) and, when asked, a required subgroup size.
  `gvk_pipeline` is now `gvk_pipeline_spec` with none of them.
- New Vulkan types in `gpu_vk.h` (cooperative-matrix features, properties and shapes, specialization map and info,
  16-bit storage, memory model, subgroup-size-control features, required subgroup size), each checked against the real
  Vulkan header in 64-bit and 32-bit builds, with their structure-type numbers and the full-subgroups flag.
- `gpu_backend.h`: the new variant `GV_OWN_MX` (SRS's own kernel on the matrix units), `gb_info.want_mx` and the reason
  texts `GB_OWNMX_NA_*`. Whenever the device cannot run the kernel, the Vulkan back end answers a `GV_OWN_MX` request
  with "not available" and the reason, never with the ordinary kernel.
- **Test switch** `SRS_TEST_VK_COOPMAT=noext|off|noshape|no16bit|create`: honoured only with `SRS_TESTING=1` and on a software
  renderer; it makes the matching check fail (`noshape` gives the shape choice a made-up list with FP16 sums only; `create`
  makes the first device creation with cooperative matrices count as refused).
- `Makefile`: `gpu_coopmat.h` is a prerequisite of the builds (`gpu_vk.h` includes it), on a line of its own.
- Follow-up after the review: SRS's Vulkan instance is version 1.1, so the memory model and subgroup-size control now count
  only when the device lists their extensions (a newer device's built-in versions are out of reach); with a pinned
  subgroup size the device must also allow at least 4 subgroups in a workgroup, otherwise the "subgroup sizes do not fit"
  reason; and if the driver refuses to create the device with cooperative matrices switched on, SRS creates it once
  more exactly as in 4.1 and the matrix-unit cell says "the Vulkan driver refused to switch on its cooperative matrices
  (creating the device with them failed)" (`GB_OWNMX_NA_CREATE`; test switch value `create`).
- **The kernel: `shaders/gpu/gemm16mx.comp`, FP16 matrix multiply on the matrix units** through `VK_KHR_cooperative_matrix`.
  One workgroup is 4 subgroups in 2 x 2, and each subgroup computes 2 x 2 tiles of C, so a workgroup owns a block of 4 x M
  rows by 4 x N columns (64 x 64 at 16 x 16 x 16, 32 x 32 at lavapipe's 8 x 8 x 8): exactly the layout `gk_mx_layout_for`
  assumes. Each pass of the k loop copies 32 values of k into shared memory (the block's rows of A and the block's columns
  of B, 16 bytes per load, rows padded by 16 bytes), then runs 32 / K steps of four multiply-adds per subgroup. The sums are
  FP32; each finished tile goes through shared memory and every lane turns its share into FP16, so no FP16 accumulator is
  needed (FP32 sums by choice: exact, the same as the vendor-library row; a driver need not offer FP16 sums, though RADV
  does: `16|16|16|0|0|0|0|3|0` in the list above). The tile shape and the workgroup size are specialization constants
  0..3; the shared arrays have fixed maximum sizes (13,824 bytes). `shaders/gpu/build.sh` builds it as the 17th shader.
- **Vulkan back end: `GV_OWN_MX`.** `gpuburn_vk.c` prepares SRS's own kernel for an FP16 matrix multiply: FP16 buffers,
  the shape and block layout from `gpu_coopmat.h`, the full-subgroups flag and the pinned subgroup size, and a 2-D grid
  from the layout (the other GEMM kernels now keep their grid in the same place). The side is rounded down to a multiple
  of 64 and the work that ran is reported (asked 100, ran 64); above 1024 the same free-video-memory check and
  half-second piece cap as the other large multiplies apply. FP32 is refused with "the matrix-unit rows are FP16 only",
  and a device without cooperative matrices answers with its reason: nothing ever runs on the vector units under the
  matrix-unit name. The host check of the first result covers, besides the 64 samples and two whole rows, every position
  of a tile block once (`gk_mx_check_pos`; a tile block is the part of C one workgroup works out, 4 x 4 tiles: 64 x 64 at
  16 x 16 x 16), so a fault tied to one place in the tile block shows as a wrong result. The vendor-library matrix-unit cell on Vulkan now says "Vulkan has no vendor library; its matrix-unit row is
  SRS's own kernel ("FP16 matrix multiply, own kernel, matrix units")".
- **Vulkan's note under its column** (`gb_vulkan.note`, was empty): once a matrix-unit prep succeeded, "FP16 matrix units:
  SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in
  subgroups of 8 (a software renderer: the matrix units are emulated on the CPU)" (lavapipe's numbers; the part in brackets
  is `GB_OWNMX_NOTE_SW` on a software renderer and `GB_OWNMX_NOTE_HW` on a graphics card: the driver decides, SRS cannot
  tell on drivers other than RADV for gfx1201), kept until the device is closed.
- **Test switch** `SRS_TEST_VK_MX_WRONG=1` (only with `SRS_TESTING=1`, on a software renderer, for the matrix-unit kernel):
  after the reference is read back it writes two FP16 infinities into the reference on the device, so every later
  comparison counts a difference. A wrong value must come out as wrong, never as a speed. `SRS_TEST_VK_MX_WRONG=ref`
  (same conditions) spoils the first result itself instead: one FP16 infinity goes into the host's copy of the reference
  before the host check (at the last position of the block check; the reference on the device stays right), so the host
  check alone must catch it.
- **`tools/vk-isa-dump`**: `gemm16mx` is a built-in shader now, and with `--coopmat` and no `--spec` the tool picks what
  SRS itself would (the shape `gk_cm_pick` takes and a workgroup of 4 x the subgroup size) and prints it as
  `SPEC|auto|M,N,K,L`. A `--spec` with the wrong L still stops before building anything.
- **RADV gate for the real kernel, checked without the card** (the same drm-shim set-up as above; a control run of the
  probe first gave the same `wmma=1` as before). `./vk-isa-dump --coopmat gemm16mx` built it at `SPEC|auto|16,16,16,128`:
  - `SUBGROUP|property=64|min=32|max=64|pinned=32|executable=32`: built at the pinned subgroup size;
  - `SUMMARY gemm16mx: wmma=8`: eight `v_wmma_f32_16x16x16_f16` in the final assembly, all inside the k loop (two
    steps of k per pass, four multiply-adds each);
  - 120 VGPRs, 108 SGPRs, no spilled VGPRs or SGPRs, no scratch, 14,336 bytes of LDS (the shader declares 13,824, NIR's
    `shared_size`; the driver rounds it up), 504 instructions (500 before the
    subgroup-count guard below; the other numbers are unchanged).

### Tests

- `tests/coopmat-probe-test.sh`: ten checks on lavapipe, all ok; skipped (exit 0) when lavapipe, glslangValidator or the
  Vulkan headers are missing.
- `tools/vk-isa-dump.c`: builds without warnings; under the drm-shim the old dump (`fma16 fma16s fma32`) gives the same
  counts as in 4.1, a missing or wrong `--spec` L stops before building, and the tool still refuses to start without the
  drm-shim.
- `tests/gpu_coopmat_unit.c`: 62 checks, all ok (also run by `tests/bench-gpu-test.sh`, and by `make test-rocm`).
- `tests/bench-gpu-test.sh`, new mode `vkcoopmat`, nine checks, all ok: on lavapipe the layer switches cooperative
  matrices on with the 8 x 8 x 8 shape and subgroups of 8; opened without `want_mx`, the matrix-unit request says "SRS's
  matrix-unit kernel runs only in GPU Compute"; each of the five test switches turns them off with its own reason (with
  `create` the device still opens, without them); and the switch does nothing without `SRS_TESTING=1`. The layout check (64-bit and 32-bit) covers the new types. The
  existing burn, benchmark and comparison checks still pass (100 ok, 0 failed), and `make native` builds with no warnings.
- The kernel: `tests/bench-gpu-test.sh`, mode `vkgemm` (now opened the way GPU Compute opens the device), ten new
  checks on lavapipe, all ok: the matrix-unit kernel is exact at 64 and 128 (both input patterns), 100 is run at 64,
  1088 runs within the half-second piece cap (or says why not), FP32 is refused, the note names the shape and the
  workgroup, the spoiled reference counts as wrong, the 1 s test switch stops 1088, and with no shape nothing runs; the
  vendor-library matrix-unit check has the new text; mode `vkcoopmat` has one new check, that with `want_mx` the kernel is
  prepared. In all 111 ok, 0 failed. Before the kernel, 11 of these 12 checks failed as they should ("not built yet",
  and the old Vulkan text); the no-shape check already passed, since that reason comes from the Vulkan layer. `tests/coopmat-probe-test.sh`
  all ok, `make native` builds with no warnings, `shaders/gpu/build.sh --check` says up to date.
- The kernel, `tools/vk-isa-dump.c`: builds without warnings; under the drm-shim the old dump (`fma16 fma16s fma32`) gives
  the same counts as the tool before this change, `--coopmat gemm16mx --spec 16,16,16,64` stops with `executable=none`
  and exit 2 before building, and the tool still refuses to start without the drm-shim.
- The kernel, after the review: with cooperative matrices on, the Vulkan layer now also needs and switches on the memory
  model's device scope (the checker's atomics use it; without it the Khronos layer reported
  VUID-RuntimeSpirv-vulkanMemoryModel-06265 at every multiply; a driver without it gets "lacks the Vulkan memory model").
  `tests/bench-gpu-test.sh` runs `vkgemm` under the Khronos validation layer and fails on any "Validation Error" (skipped
  without the layer); 112 ok, 0 failed. Small safety fixes: `gemm16mx.comp` writes nothing unless the workgroup has
  exactly 4 subgroups (a wrong result, never a write out of bounds), a matrix-unit request for anything but a matrix
  multiply says why, and `vk-isa-dump` refuses `gemm16mx` without `--coopmat`.

### Final review of the whole branch

- **The host check's sample blocks are independent now.** `gk_mx_check_pos` moved the block row by 7 i and the block
  column by 13 i, both modulo side / 64, so the two repeated together and the 4096 samples visited only side / 64 blocks
  (16 at 1024). The block column is now (13 i + i / S) modulo S (S = side / bn): at 16 x 16 x 16 the samples fall in all
  256 blocks at 1024 and in 4096 different blocks at 8192 (each sample its own block), at 8 x 8 x 8 in all 16 blocks at
  128. Each position of a block is still checked exactly once. This ruling replaces the formula written in the plan's
  task brief. `tests/gpu_coopmat_unit.c` has three new cases that count the blocks (62 checks, all ok).
- **SRS's own checks ran against RADV, offline.** The RADV gates above used `vk-isa-dump`'s own device set-up, so the
  code that decides whether the row runs (`gpu_vk.c` `cm_check` inside `gvk_open_ex(..., GVK_OPEN_COOPMAT, ...)`) had
  never seen RADV. `tools/vk-isa-dump` has a new mode for that, `--srs-gate` (now built with `gpu_vk.c`): it opens the
  device exactly as GPU Compute does, prints SRS's decision and closes it again; no pipeline, no GPU memory, nothing
  recorded or submitted. It still refuses to start without the drm-shim. Under the drm-shim (`AMDGPU_GPU_ID=gfx1201`,
  inside the no-GPU sandbox; the output is not part of the repository) it printed:
  - `GVK|coopmat=1|16x16x16|sg=32|why=`
  - `GVKDEV|AMD Radeon RX 9070 XT (RADV GFX1201)|pin=32|sg_max=32|max_local=1024|local=128`

  That is cooperative matrices on, the 16 x 16 x 16 FP16 -> FP32 shape, the subgroup size pinned to 32 and 128 threads
  per workgroup, the same numbers the kernel dump was built with. Under the Khronos validation layer (the loader's log
  shows it inserted for the instance and the device) the same two lines, and no validation message at device creation.
- **The workgroup limit counts the x size too.** The largest workgroup the layout may use is now the smaller of
  `maxComputeWorkGroupInvocations` and `maxComputeWorkGroupSize[0]` (the kernel's workgroup is one-dimensional). On
  RADV (the line above, `max_local=1024`) and on lavapipe (1024 and 1024) nothing changes. The layout check of
  `gpu_vk.c` covers both fields.
- **A spoiled first result is caught by the host check itself.** The test switch `SRS_TEST_VK_MX_WRONG=ref` (see above)
  spoils one value of the host's copy of the reference, at the last position of the block check, while the reference on
  the device stays right; `tests/bench-gpu-test.sh` checks that `vkgemm` then reports the 64 x 64 matrix-unit multiply
  with a wrong count above 0.
- **The comments on FP16 sums are right now.** RADV does offer FP16 sums (`16|16|16|0|0|0|0|3|0` in its list); the
  comments in `gemm16mx.comp`, `gpu_coopmat.h` and `tests/coopmat_probe.comp` now say that FP32 sums are a choice (exact,
  the same as the vendor-library row) and that a driver need not offer FP16 sums. `bench_gpu_spv.inc` is regenerated
  (unchanged: comments do not reach the SPIR-V).
- **An output the kernel never writes shows as wrong.** With the matrix-unit kernel, both output buffers (the reference
  and the result) are filled with FP16 NaNs (0xFFFF) in the upload submission, outside the timed reference. A place the
  kernel never writes (the subgroup-count guard in `gemm16mx.comp`, a wrong grid) stays NaN, which never equals a host
  sum, so it is a wrong result, as the comments in `gemm16mx.comp` and `gpu_coopmat.h` say; before, it held whatever the
  new buffer happened to contain. Tried once on a throw-away copy with the guard forced to stop every workgroup: the
  64 x 64 and 128 x 128 matrix-unit multiplies reported 1216 and 1344 wrong values, every position the host check reads.
- **The how-it-ran line says when the matrix units are the CPU.** On a software renderer (lavapipe) Vulkan's note now ends
  " (a software renderer: the matrix units are emulated on the CPU)" (`GB_OWNMX_NOTE_SW` in `gpu_backend.h`;
  `GB_OWNMX_NOTE_FMT` is unchanged). `tests/bench-gpu-test.sh` checks the whole note (anchored at its end) and the whole
  how-it-ran line of the comparison.
