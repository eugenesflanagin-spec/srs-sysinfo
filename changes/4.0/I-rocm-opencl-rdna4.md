### Added

- **A warning before ROCm OpenCL runs on an RDNA4 card (4.0).** ROCm's OpenCL platform has hung the GPU on an RX 9070 XT
  twice (the screen goes black for a moment, the card is reset and the run is lost). GPU Compute (window and
  `gpu-compare`) and GPU Burnin (Stress & Burnin and `gpu-burn`, OpenCL back end) now say so before anything is opened on it
  and let you choose: window - **Use another platform** / **Carry on anyway**; command line - refuses with exit 2 unless
  `--allow-rocm-opencl-rdna4` (carry on) or `--skip-rocm-opencl-rdna4` (use another OpenCL platform, e.g. Rusticl) is given;
  `--yes` does not answer it. SRS lists the OpenCL platforms and cards by name only, and never creates a context or queue on
  that platform and card before you chose (`gb_opencl.open` refuses it as the last line). Only ROCm's platform on an
  RDNA4 (gfx12xx) card is affected; Rusticl, Mesa Clover, PoCL, NVIDIA, Intel and older AMD cards are not. The saved
  report has a "ROCm OpenCL" line saying whether it was used by your choice or another platform was used.
