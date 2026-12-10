### Added

- **A warning before ROCm OpenCL runs on an RDNA4 card (4.0).** ROCm's OpenCL platform has hung the GPU on an RX 9070 XT
  twice (the screen goes black for a moment, the card is reset and the run is lost). GPU Compute (window and
  `gpu-compare`) and GPU Burnin (Stress & Burnin and `gpu-burn`, OpenCL back end) now say so before anything is opened on it
  and let you choose: window - **Use another platform** / **Carry on anyway**; command line - refuses with exit 2 unless
  `--allow-rocm-opencl-rdna4` (carry on) or `--skip-rocm-opencl-rdna4` (use another OpenCL platform, e.g. Rusticl) is given;
  `--yes` does not answer it; on a terminal `gpu-compare` and `gpu-burn` ask instead (type `CARRY ON`, or `OTHER` / Enter), a script is refused. Stress & Burnin asks with the Auto back end too when OpenCL would be used, and the answer is per run. The card is told by the kernel's graphics generation (read only; GC major 12), else by name; on ROCm an unclassifiable card is treated as RDNA4. `burner search --backend opencl` takes the two flags and passes them to every step. SRS lists the OpenCL platforms and cards by name only, and never creates a context or queue on
  that platform and card before you chose (`gb_opencl.open` refuses it as the last line). Only ROCm's platform on an
  RDNA4 (gfx12xx) card is affected; Rusticl, Mesa Clover, PoCL, NVIDIA, Intel and older AMD cards are not. The saved
  report has a "ROCm OpenCL" line saying whether it was used by your choice or another platform was used.
  The window's check for that platform is bounded (up to 10 seconds, the window greyed meanwhile; a check that crashes counts as could not check too); a stalled OpenCL driver is stopped and, because the check could not be made, the warning is shown as if ROCm OpenCL on RDNA4 were present.
