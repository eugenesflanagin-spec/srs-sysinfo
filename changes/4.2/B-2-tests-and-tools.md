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

### Tests

- `tests/coopmat-probe-test.sh`: ten checks on lavapipe, all ok; skipped (exit 0) when lavapipe, glslangValidator or the
  Vulkan headers are missing.
