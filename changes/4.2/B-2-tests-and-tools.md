GPU Compute, Vulkan matrix-unit row (part B): tests, shader and developer tools.

### Added

- **Tests: coopmat-probe-test (the toolchain gate).** `tests/coopmat-probe-test.sh` builds a small cooperative-matrix shader
  (`tests/coopmat_probe.comp`) and a stand-alone program (`tests/coopmat_probe.c`) and runs the multiply on lavapipe
  only. The shader follows SRS's own rules: the Vulkan 1.1 target, the tile shape and workgroup size as specialization
  constants, the full-subgroups flag, a 2-D dispatch, FP32 sums turned into FP16 outside the cooperative matrix (no FP16
  accumulator type is used anywhere, because RADV may not offer one), and the 0 / 1 input pattern of `gpu_fill.h`. Every
  element of the result is checked against a host sum; a deliberately spoiled value must be caught. The test also checks
  that lavapipe lists the 8 x 8 x 8 FP16 shape, runs at 64 x 64 and 128 x 128, and, when the Khronos validation layer is
  installed, that the run has no validation errors. If a Mesa update ever drops the extension from lavapipe, this test
  fails with a clear message instead of the later tests failing in confusing ways. Added to `BENCHTESTS`.
- The probe prints a `PIN|0 or 1|sg=N` line: whether the subgroup size was pinned (with the required-subgroup-size
  structure, which needs the subgroup-size-control feature switched on) and the size it ran at. The same rule goes into
  the Vulkan layer later.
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
- **`gpu_coopmat.h` (shape choice and block layout) and its unit test.** Plain functions with no Vulkan types, used later by the
  Vulkan layer and the new row: `gk_cm_pick` chooses the shape (FP16 inputs, FP32 sums, subgroup scope, not saturating, tiles
  of 8 or 16, K of 8, 16 or 32; 16 x 16 x 16 first, otherwise the biggest), `gk_mx_layout_for` gives the block (2 x 2 subgroups
  with 2 x 2 tiles each, 64 x 64 at 16 x 16 x 16), the side that runs (rounded down to a multiple of 64, at least 64), the grid
  and the workgroup size, `gk_mx_check_pos` lists the host check's sample positions (every position of a block once, blocks
  spread over the matrix) and `gk_half_to_d` converts FP16 bits exactly. `tests/gpu_coopmat_unit.c` (59 checks) covers RADV's real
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
  comparison will do (Task 6); GPU Burnin and GPU Benchmark never set it. `vkGetInstanceProcAddr` is now looked up as
  well, outside the table of required functions: without it there are no cooperative matrices (the reason is then the
  "no VK_KHR_cooperative_matrix" one), and Vulkan still works for everything else.
- **Spec-constant pipelines.** `gvk_pipeline_spec` builds a compute pipeline with specialization constants (ids 0, 1,
  2 ... , 4 bytes each), stage flags (`GVK_STAGE_FULL_SUBGROUPS`) and, when asked, a required subgroup size.
  `gvk_pipeline` is now `gvk_pipeline_spec` with none of them.
- New Vulkan types in `gpu_vk.h` (cooperative-matrix features, properties and shapes, specialization map and info,
  16-bit storage, memory model, subgroup-size-control features, required subgroup size), each checked against the real
  Vulkan header in 64-bit and 32-bit builds, with their structure-type numbers and the full-subgroups flag.
- `gpu_backend.h`: the new variant `GV_OWN_MX` (SRS's own kernel on the matrix units), `gb_info.want_mx` and the reason
  texts `GB_OWNMX_NA_*`. Until the kernel exists (Task 5) the Vulkan back end answers a `GV_OWN_MX` request with "not
  available" and the reason, never with the ordinary kernel.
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

### Tests

- `tests/coopmat-probe-test.sh`: ten checks on lavapipe, all ok; skipped (exit 0) when lavapipe, glslangValidator or the
  Vulkan headers are missing.
- `tools/vk-isa-dump.c`: builds without warnings; under the drm-shim the old dump (`fma16 fma16s fma32`) gives the same
  counts as in 4.1, a missing or wrong `--spec` L stops before building, and the tool still refuses to start without the
  drm-shim.
- `tests/gpu_coopmat_unit.c`: 59 checks, all ok (also run by `tests/bench-gpu-test.sh`, and by `make test-rocm`).
- `tests/bench-gpu-test.sh`, new mode `vkcoopmat`, nine checks, all ok: on lavapipe the layer switches cooperative
  matrices on with the 8 x 8 x 8 shape and subgroups of 8; opened without `want_mx`, the matrix-unit request says "SRS's
  matrix-unit kernel runs only in GPU Compute"; each of the five test switches turns them off with its own reason (with
  `create` the device still opens, without them); and the switch does nothing without `SRS_TESTING=1`. The layout check (64-bit and 32-bit) covers the new types. The
  existing burn, benchmark and comparison checks still pass (100 ok, 0 failed), and `make native` builds with no warnings.
