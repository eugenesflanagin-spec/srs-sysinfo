GPU Compute's ROCm / HIP, CUDA (also through ZLUDA) and OpenCL back ends (4.1): the packed FP16 multiply-add chain, the matrix-unit row, the FP16 library line, FP16 matrices up to 8192.

### Added

- **FP16 multiply-add chain, packed pairs, on ROCm / HIP, CUDA and OpenCL** (the comparison's new row "FP16 multiply-add chain,
  packed pairs (peak)"; Vulkan had it already). The same work as the Vulkan test: pairs of FP16 values, two per instruction,
  every value kept small so every step is exact, every result checked. It is a small program of its own, so a driver or
  compiler without FP16 costs only this one cell, which then says why:
  - OpenCL: "not available: this OpenCL driver has no FP16 (cl_khr_fp16)", or "... the OpenCL compiler refused the FP16 kernel
    (...)";
  - ROCm / HIP: "not available: hipRTC refused the FP16 kernel (...)";
  - CUDA: SRS's own FP16 code is built in (no compiler needed, as for the other CUDA rows) for cards of compute capability 5.3
    and newer; an older card says "not available: FP16 arithmetic needs compute capability 5.3 or newer (this one: 5.0)", a
    driver that refuses the code "not available: the CUDA driver refused the FP16 kernel (...)". NVIDIA's runtime compiler is
    never used for this row.
  Checked without a GPU: the HIP and OpenCL code really uses the packed instruction on an RX 9070 XT (gfx1201) and RX 7900
  (gfx1100), and the built-in CUDA code the packed `fma.rn.f16x2` (tools/gpu-isa-check.sh).
- **FP16 matrix multiply through the matrix units** (row "FP16 matrix multiply, vendor library, matrix units"): through
  hipBLASLt on ROCm / HIP and cuBLASLt on CUDA (ZLUDA's cuBLASLt runs on hipBLASLt). FP16 in and out, adding up in FP32,
  every result checked. The library is loaded only when this row runs - after the ROCm-on-RDNA4 question on such a PC, never
  before it, never for the device list. Without the library: "not available: hipBLASLt is not installed" (or cuBLASLt); when it
  offers nothing for the card: "not available: hipBLASLt has no algorithm for this FP16 matrix multiply on this card".
- **"FP16 library" line under the ROCm / HIP and CUDA (ZLUDA) columns** when the FP16 vendor library has no matrix-unit kernels
  for the card. SRS reads only the names of rocBLAS's kernel files and the kernel names listed in them - no GPU, no library
  loaded for it; the card's id (gfx1201 ...) is the one ROCm itself uses, from the kernel's KFD topology in /sys - and writes the
  line only when every FP16 file for the card is one of rocBLAS's generic "fallback" files and
  none of their kernels uses the matrix units. On the author's PC (rocBLAS 10.2 and hipBLASLt 10.2 as Arch packages them, RX 9070 XT): 91 FP16 kernels for
  gfx1201, none with matrix units; hipBLASLt has 4,363 matrix-unit FP16 kernels for gfx1201. The line says only that, never why.
- For developers: `tools/gpu-isa-check.sh [gfx1201]` compiles SRS's own HIP and OpenCL kernel text offline with ROCm's clang
  (no GPU, no runtime) and checks it, and that the FP16 chain is packed; `make cuda-ptx` now also writes the FP16 module
  (sm_53) and refuses one that is not packed.

### Changed

- **FP16 matrix multiply (vendor library) is no longer capped at 2048 x 2048** on ROCm / HIP, CUDA and OpenCL: up to 8192 for the
  comparison's new large rows. The test matrices come from one shared pattern (the old one up to 4096, so a 1024 result is the
  same work as before; a sparser one above) that keeps every FP16 result exact. GPU Burnin does not use FP16 matrices here.
- Upload and download on ROCm OpenCL stay plain read / write: on a quiet PC they measured 98-99 % of Vulkan (2026-12-11), so the
  GPU-copy method Rusticl uses was not switched on for ROCm.

---

## Text for agent 3 (paperwork)

Exact texts (cell reasons; `GB_*` from gpu_backend.h / gpu_libscan.h where agreed, the others new in the back ends):
- FP16 chain: `this OpenCL driver has no FP16 (cl_khr_fp16)`; `the OpenCL compiler refused the FP16 kernel (OpenCL error N[: log])`;
  `hipRTC refused the FP16 kernel (<what hipRTC said>)`; `the CUDA driver refused the FP16 kernel (<CUDA error>)`;
  `FP16 arithmetic needs compute capability 5.3 or newer (this one: M.m)`; without libhiprtc the 4.0 text
  `the runtime compiler (libhiprtc) is not installed, so the own kernels cannot be built`.
- Matrix units: `hipBLASLt is not installed` / `cuBLASLt is not installed`; `hipBLASLt (PATH) lacks SYMBOL`;
  `hipBLASLt has no algorithm for this FP16 matrix multiply on this card`; `hipBLASLt on this driver does not support this FP16
  matrix multiply` (cuBLASLt / "cuBLASLt (ZLUDA)" alike); `hipBLASLt needs the runtime compiler (libhiprtc) for the error check,
  and it is not installed` (the check is one of SRS's own kernels, as for hipBLAS); FAILED cells: `the matrix-unit library
  (hipBLASLt) failed (status N)`, `hipBLASLt could not pick an algorithm (status N)`, `starting hipBLASLt failed (status N)`.
- OpenCL matrix-unit cell: `OpenCL has no access to the matrix units` (GB_MX_NA_OPENCL).
- The FP16 library line: GB_LIBSCAN_NO_MX_FMT + GB_LIBSCAN_LT_HAS, the library named "rocBLAS" (HIP) or
  "rocBLAS (under ZLUDA's cuBLAS)" (CUDA through ZLUDA), e.g. "rocBLAS has no matrix-unit kernels for gfx1201 (only generic
  fallback kernels), so the FP16 vendor-library row runs on the vector units, about as fast as FP32; hipBLASLt has them (see the
  matrix-unit row)". Not written when the files cannot be read, when rocBLAS has matrix-unit kernels for the card, or when its
  FP16 files for the card are tuned (not "fallback") files without matrix units (a card that has none, e.g. gfx1030).
- gb_ops.ref_secs: HIP / CUDA / OpenCL fill it (wall time of prep's reference multiply). gb_ops.xfer: HIP / CUDA "plain";
  OpenCL "copy" (Rusticl, every transfer a GPU copy) or "plain" (every other driver, or when Rusticl refused the copy).

### USER-GUIDE.md section 9.19 GPU Compute - suggested additions

- Under the FP16 chain row: on ROCm / HIP and OpenCL SRS compiles the FP16 code on your PC; on CUDA it is built in for cards of
  compute capability 5.3 and newer (NVIDIA desktop cards from the GTX 10 series on - verify before quoting; ZLUDA reports 8.5). A driver
  without FP16 shows "not available" with the reason in that one cell; the other rows run as before.
- Under the matrix-unit row: the library is hipBLASLt (ROCm / HIP) or cuBLASLt (CUDA). Under ZLUDA the CUDA column's cuBLASLt
  runs on hipBLASLt, and its cuBLAS (the "vendor library" rows) on rocBLAS.
- Options for developers: `tools/gpu-isa-check.sh` (needs ROCm's clang; SKIP without it).

### Glossary

- "fallback kernels": rocBLAS's generic matrix-multiply code for a card it has no tuned code for; it runs on the ordinary vector
  units, not the matrix units. (agent 3 has the entry already; the wording above is what the scan checks.)

### Owner checks on the real GPU (O5; not done by the agents: GPU-hidden sandbox only)

- FP16 chain on HIP (hipRTC builds it at run time) and ROCm OpenCL on the RX 9070 XT: speed about the FP32 chain's, no wrong
  result; then the kernel log (no amdgpu reset / MES / MODE1).
- CUDA through ZLUDA 7-preview.23: that ZLUDA takes the sm_53 FP16 module (its PTX parser lists fma.rn.f16x2; not run here).
- The matrix-unit row on HIP (hipBLASLt) and ZLUDA (cuBLASLt -> hipBLASLt): new ROCm work on RDNA4 - only with "Carry on
  anyway"; expect far above the FP32 rows if hipBLASLt really uses the matrix units; then the kernel log.
