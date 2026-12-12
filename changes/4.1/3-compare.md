GPU Compute comparison (4.1): the matrix-unit and packed FP16 rows in the report, the FP16 library line, optional large matrices.

### Added

- **Two new rows in GPU Compute (window and `gpu-compare`).** "FP16 matrix multiply, vendor library, matrix units": the FP16
  multiply through the library made for the card's matrix units - hipBLASLt on ROCm / HIP, cuBLASLt on CUDA (with ZLUDA it runs
  on hipBLASLt); FP16 in and out, adding up in FP32, checked like every row. Vulkan says "not available: SRS has no matrix-unit
  kernel for Vulkan yet", OpenCL "not available: OpenCL has no access to the matrix units". On ROCm the library is loaded only
  after the ROCm-on-RDNA4 choice, like the rest of the column. And "FP16 multiply-add chain, packed pairs (peak)", between the
  FP32 and FP64 chains, with a note under the table when it ran: on Radeon RX 7000 / 9000 packed FP16 at about the FP32 speed
  is expected, not a fault (measured on a Radeon RX 9070 XT: about 1.04x); FP16 is faster mainly through the matrix units. The rows of 4.0 keep their names and
  order.
- **An "FP16 library" line under a ROCm / HIP or CUDA (ZLUDA) column** when the vendor library's own kernel files have no
  matrix-unit kernels for the card, for example "rocBLAS has no matrix-unit kernels for gfx1201 (only generic fallback kernels), so the FP16 vendor-library row
  runs on the vector units, about as fast as FP32; hipBLASLt has them (see the matrix-unit row)". SRS only reads the files
  (nothing is run on the GPU, no GPU library is loaded for it); when the files show matrix-unit kernels, or it cannot tell, nothing is said.
- **Large matrices (optional; off by default, so results stay comparable).** Window: a **Large matrices** drop-down next to
  Seconds per test (Off, 4096, 8192, Auto (by video memory); remembered). Command line: `gpu-compare --matrix-large
  off|4096|8192|auto`. Five rows run after the 1024 rows in each column - FP32 own kernel, FP32 vendor library, FP16 own kernel,
  FP16 vendor library, FP16 matrix units - titled with the size that ran; FP64 stays at 1024. Auto: 8192 on a graphics card of
  its own with 8 GB or more, 4096 with 3 GB or more, else none (the Sizes line says what it chose and why). The size climbs one
  doubling at a time, and the next size is tried only when 8 x the time of one multiply at the size before x 1.5 stays under half
  a second - so no piece of GPU work gets near the 5-second "GPU hung" watchdog, which is not changed - and only when about 6
  matrices + 256 MiB fit in half the video memory and twice the system memory needed is free (8192 is not tried when the video
  memory is not known). A cell left out says "not available: not run at ..." with the reason. A back end that rounded or capped
  the size says so in a "size" line. The question before the run counts the large rows in its time.
- **History.** The comparison's line in `bench-history.tsv` also records `fma16`, `gemm16lib` and `gemm16mx` per column, and
  with large matrices `large=N` (`large=auto:N`) in the settings and `large N: gemm32 ..., gemm32lib ..., gemm16 ...,
  gemm16lib ..., gemm16mx ...` per column. Older lines have none of these keys.

### Changed

- **The note on the 1024 x 1024 size no longer says "That is the small size, not a fault".** It now says that the size is too
  small to keep a big card busy, so the vendor library rows can stay below the card's rated peak, and points at the large rows;
  it is left out when a column has the "FP16 library" line (then the library, not the size, is why FP16 stays at the FP32 speed).
- The report's first column is as wide as the longest row title shown; a large cell's percentage of Vulkan is shown only when both
  ran at the same size.
- The time in the question before a run counts the two new rows (about 25 s per back end at the defaults, was 20).
- `gpu --only` and its help name the GPU Benchmark's new test word `fp16s`.
