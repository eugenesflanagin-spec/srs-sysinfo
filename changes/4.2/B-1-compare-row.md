GPU Compute, Vulkan matrix-unit row (part B): what you see in the window and in `gpu-compare`.

### Added

- **A new row in GPU Compute: "FP16 matrix multiply, own kernel, matrix units".** It comes right after the vendor-library
  matrix-unit row. On Vulkan it is SRS's own FP16 matrix multiply on the card's matrix units, through the driver's
  cooperative matrices (`VK_KHR_cooperative_matrix`). FP16 numbers go in and out, and the sums are FP32. The checks are
  exact: the first result against SRS's own sums (entries spread over the matrix, two whole rows and every position of one
  tile pattern), then every value of each timed result against that first one. A wrong one is WRONG RESULT, never a speed. The tiles have the shape the driver offers, and the
  **how it ran** line under the Vulkan column names it, for example "FP16 matrix units: SRS's own kernel through
  VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in subgroups of 8".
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
  number says nothing about a graphics card. SRS checked in RADV's own machine code that this kernel runs on the matrix units
  (WMMA instructions) for a Radeon RX 9070 XT (gfx1201) only, offline, without using the card; the run on the real card
  is still pending. On other drivers and cards SRS cannot tell whether the driver uses the matrix units or ordinary vector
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
