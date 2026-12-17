GPU Compute, Vulkan matrix-unit row (part B): what you see in the window and in `gpu-compare`.

### Added

- **A new row in GPU Compute: "FP16 matrix multiply, own kernel, matrix units".** It comes right after the vendor-library
  matrix-unit row. On Vulkan it is SRS's own FP16 matrix multiply on the card's matrix units, through the driver's
  cooperative matrices (`VK_KHR_cooperative_matrix`). FP16 numbers go in and out, and the sums are FP32. The checks are
  exact: the first result against SRS's own sums (entries spread over the matrix, two whole rows and every position of one
  tile block), then every value of each timed result against that first one. A wrong one is WRONG RESULT, never a speed. The tiles have the shape the driver offers, and the
  **how it ran** line under the Vulkan column names it, for example "FP16 matrix units: SRS's own kernel through
  VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in subgroups of 8 (a
  software renderer: the matrix units are emulated on the CPU)" on lavapipe. On a graphics card the part in brackets says
  instead that the Vulkan driver decides how it runs them, that SRS checked RADV's machine code for a Radeon RX 9070 XT
  (gfx1201) only, and that on other drivers and cards SRS cannot tell whether the driver uses the matrix units or
  ordinary vector instructions (Fable review M-2).
- **When the Vulkan driver cannot run it,** the cell says "not available" and the line under the column says why, for
  example "this Vulkan driver has no VK_KHR_cooperative_matrix, Vulkan's way to the matrix units" or "the driver offers no
  FP16 matrix-unit shape (FP16 inputs, FP32 sums, 8 or 16 wide)". Then nothing runs in that cell: no plain kernel is ever
  shown under the matrix-unit name.
- **The other back ends say why they have no such row,** before they start, build or load anything for it. ROCm / HIP:
  "SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through hipBLASLt (the vendor-library
  matrix-unit row)"; CUDA says the same with cuBLASLt. OpenCL: "OpenCL has no access to the matrix units", shown once for
  both matrix-unit rows.
- **The same row with large matrices:** "FP16 matrix multiply, own kernel, matrix units, 4096 x 4096" (or 8192), after the
  vendor-library matrix-unit large row. With a large size six rows now run instead of five, with the same time and memory
  checks as the others.
- **History:** the comparison's line in `bench-history.tsv` records `gemm16ownmx` per column, right after `gemm16mx`, and
  at the end of each column's `large N:` part. It is 0 where the row is not available.
- **Honest limits.** On lavapipe (Mesa's Vulkan that runs on the CPU) the "matrix units" are emulated on the CPU, so that
  number says nothing about a graphics card; the how-it-ran line says so. SRS checked in RADV's own machine code that this kernel runs on the matrix units
  (WMMA instructions) for a Radeon RX 9070 XT (gfx1201) only, offline, without using the card; on the author's card the
  row then ran with those tiles and every result right (see "The real-card run" below). On other drivers and cards SRS cannot tell whether the driver uses the matrix units or ordinary vector
  instructions for it.

### Changed

- **The Vulkan cell of "FP16 matrix multiply, vendor library, matrix units"** now says "not available: Vulkan has no vendor
  library; its matrix-unit row is SRS's own kernel ("FP16 matrix multiply, own kernel, matrix units")" instead of "SRS has
  no matrix-unit kernel for Vulkan yet".
- **The note under the table** now ends its matrix-units part with "and on Vulkan SRS's own kernel through the driver's
  cooperative matrices (VK_KHR_cooperative_matrix)".
- **The FP16 notes and the help texts** now speak of the matrix-unit rows (plural) and name the Vulkan one. GPU Compute's note
  ends "... the matrix units (the matrix-unit rows: SRS's own kernel on Vulkan, hipBLASLt / cuBLASLt on ROCm and CUDA)", the
  GPU Benchmark's note says "GPU Compute's matrix-unit rows", and `gpu-compare --help` and the question before a run say
  "FP16 on the matrix units (vendor library; on Vulkan SRS's own kernel)".
- **The time in the question before a run** counts the new row: about 26 seconds per back end at the defaults (was about
  25), more with large matrices.
- **The "FP16 library" line** under a ROCm / HIP or CUDA (ZLUDA) column now ends "hipBLASLt has them (see the
  vendor-library matrix-unit row)" (was "(see the matrix-unit row)"): there are two matrix-unit rows now, and hipBLASLt is
  the vendor-library one.
- Only GPU Compute switches Vulkan's cooperative matrices on. GPU Benchmark and GPU Burnin run as before.

### Tests

- `tests/bench-gpu-test.sh`: the Vulkan column (lavapipe) has a value in the new row, right after the vendor-library
  matrix-unit row; the how-it-ran line names the 8 x 8 x 8 shape; the note names the Vulkan kernel; the history line has
  `gemm16ownmx` after `gemm16mx`. A spoiled result (`SRS_TEST_VK_MX_WRONG=1`) gives WRONG RESULT, return code 2 and a
  history line that ends in WRONG; without the extension (`SRS_TEST_VK_COOPMAT=noext`) the reason is shown. A new mode,
  `comparelarge`, runs the large rows too (tiny: 128): the new large row has a value, the history has `large 128: ...
  gemm16mx ..., gemm16ownmx ...`, and with no fitting shape (`noshape`) both rows are not available with the reason shown once.
- `tests/gpucompare-large-test.sh` (HIP stub): the row and its large row are not available with the hipBLASLt reason;
  the history has `gemm16ownmx 0` in both places; every value still starts in one column.
- `tests/gpu-stub-test.sh`: HIP points at hipBLASLt, CUDA at cuBLASLt, OpenCL shares "OpenCL has no access to the matrix
  units" (shown once). The 4.1 build and library counts of these runs are unchanged, so the new row starts nothing on them.
- `tests/bench-gpu-test.sh`, `tests/gpucompare-large-test.sh`, `tests/gpucompare-child-test.sh`: `gpu-compare --help` names SRS's
  own kernel on Vulkan; the FP16 note names the matrix-unit rows; the child's saved page (lavapipe, 1024) has a value in the
  Vulkan matrix-unit row.

### Known limits

- The 16 x 16 x 16 path ran on one card only (the author's Radeon RX 9070 XT with RADV, two runs): the fastest at 1024 x
  1024 there, but at 4096 and 8192 the vendor libraries were well ahead (hipBLASLt 137.8 and 99.1 TFLOPS against 78.8
  and 61.7). That it uses the matrix units was read in RADV's machine code, built offline (eight WMMA instructions,
  subgroups of 32, no spills); the run on the card shows the speed and that every result was right. Lavapipe runs only
  8 x 8 x 8.
- Other drivers (NVIDIA, Intel ANV) and their shapes are not tested; on them SRS cannot tell whether the driver really
  uses the matrix units (WMMA was confirmed in RADV's machine code for gfx1201 only).
- On lavapipe the "matrix units" are emulated on the CPU.
- BF16 and FP8 are not measured; the matrix-unit rows are FP16 only.

### The real-card run (the author, 2026-12-14)

The author's Radeon RX 9070 XT with RADV, the card at its default settings except a raised power limit (374 W), so these
are not stock numbers. A 4.2 test build ran GPU Compute twice with all five back ends (ROCm allowed), 20 s per test:
once with Large matrices on Auto (it chose 8192), once with 4096. The how-it-ran line read as planned: "FP16 matrix
units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 16 x 16 x 16 (FP16 in, FP32 sums), 128 threads per
workgroup in subgroups of 32", then the part in brackets. No WRONG RESULT, no hang and no GPU reset in either run; the
Vulkan rows from 4.1 gave their usual figures in the first run.

| FP16 matrix units, TFLOPS | SRS's own kernel (Vulkan) | hipBLASLt (ROCm / HIP) | cuBLASLt (CUDA through ZLUDA) |
|---|---|---|---|
| 1024 x 1024 (first run / second run) | 60.5 / 60.5 | 51.7 / 50.7 | 60.0 / 59.0 |
| 4096 x 4096 | 78.8 | 137.8 | 136.8 |
| 8192 x 8192 | 61.7 | 99.1 | 99.0 |

At 1024 SRS's own kernel was the fastest of all back ends in both runs (only just ahead of cuBLASLt); at 4096 it reached
about 57 % of hipBLASLt, at 8192 about 62 %. SRS's own FP16 kernel on the vector units (Vulkan) gave 6.9 TFLOPS at 1024
and at 4096 and 5.1 at 8192, so the matrix units were about 8.7x, 11.4x and 12.2x faster. The figures are in User Guide
9.19 ("Tested on a real card (4.2)"), the release notes and the CHANGELOG.

### Metainfo (for the version bump)

Ready text for the 4.2.0 `<release>` entry of the metainfo file; it is written into the file at the version bump, together
with the other parts' text, as 4.1 did. The last sentence was updated after the real-card run.

```xml
<p>New in GPU Compute: an FP16 matrix multiply on the matrix units through Vulkan, SRS's own kernel through the
driver's cooperative matrices (VK_KHR_cooperative_matrix). The first result is checked against SRS's own sums at
spread-out positions, two whole rows and every position of one tile block; every timed result must match it. A driver
that cannot run it shows "not available" with the reason. Tested on Mesa's software Vulkan driver; for a Radeon RX
9070 XT the kernel was built offline and uses the matrix units (WMMA), and on a real RX 9070 XT (default settings except
a raised power limit) it ran with every result right, at about 60 TFLOPS at 1024 x 1024 and 79 at 4096 x 4096.
Other Vulkan drivers are not tested.</p>
```
