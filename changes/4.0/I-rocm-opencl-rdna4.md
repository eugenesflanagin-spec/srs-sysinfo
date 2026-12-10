### Added

- **A warning before ROCm (HIP and OpenCL) runs on an RDNA4 card (4.0).** On an RX 9070 XT ROCm compute has hung the GPU and
  caused a full GPU reset (the screen goes black for a moment and what is in video memory is lost): twice through ROCm's OpenCL
  platform, then through HIP in a run where the OpenCL column had been skipped. GPU Compute (window and `gpu-compare`) and GPU
  Burnin (Stress & Burnin and `gpu-burn`, HIP and OpenCL back ends, and Auto when it would reach them) now say so before anything
  is opened on such a card and let you make one choice for every ROCm path on it: window - **Skip ROCm on this card** / **Carry on
  anyway**; command line - refuses with exit 2 unless `--allow-rocm-rdna4` (carry on) or `--skip-rocm-rdna4` (skip ROCm's HIP
  and OpenCL on that card) is given (the earlier names `--allow-rocm-opencl-rdna4` / `--skip-rocm-opencl-rdna4` still work);
  `--yes` does not answer it; on a terminal `gpu-compare` and `gpu-burn` ask instead (type `CARRY ON`, or `SKIP` / Enter), a
  script is refused. Skipping leaves the ROCm / HIP and ROCm OpenCL columns out (Vulkan, and another OpenCL platform such as
  Rusticl, still run); GPU Burnin then uses another OpenCL platform's entry for that card or else the Vulkan back end. The answer
  is per run. The card is told by the kernel's graphics generation (read only; GC major 12) - for HIP before HIP is started, so
  asking or skipping never starts it - else by name; an unclassifiable card is treated as RDNA4. CUDA through ZLUDA (which runs on
  HIP) on such a card is held back too, decided before ZLUDA's cuInit. `gpu-burn --list` does not start HIP or ZLUDA on an RDNA4
  card without `--allow-rocm-rdna4`. `burner search --backend hip|opencl` takes the two flags and passes them to every step.
  SRS never creates a context, queue or HIP device on that card before you chose (every back end's open refuses it as the last
  line). Rusticl, Mesa Clover, PoCL, NVIDIA, Intel and older AMD cards are not affected. The saved report has a "ROCm on RDNA4"
  line saying whether ROCm was used by your choice or skipped.
  The window's check for the OpenCL platform is bounded (up to 10 seconds, the window greyed meanwhile; a check that crashes counts as could not check too); a stalled OpenCL driver is stopped and, because the check could not be made, the warning is shown as if ROCm on RDNA4 were present.
