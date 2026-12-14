/* gpu_libscan.h - 4.1: does the FP16 vendor library have matrix-unit kernels for this card? Told from the library's own kernel files
 * alone: a read-only file scan, no GPU runtime, no dlopen of hipBLASLt, so it needs no ROCm-on-RDNA4 choice and may run at any time
 * (gpuburn_rt.c's list() fills gb_info.lib_note with it for HIP and for CUDA through ZLUDA, whose cuBLAS runs on rocBLAS).
 *
 * What SRS says is only what it reads: "this library has no matrix-unit kernels for your card" - never why, never a version history.
 *
 * Self-contained by contract: gpu_libscan.c needs libc and dlopen only (zlib, for hipBLASLt's .dat.zlib files, is opened with dlopen
 * like every other optional library of SRS - never linked with -lz: the i686 / aarch64 command-line builds link -lm -ldl alone), and
 * it must build on every platform that builds the section engine (SECS in the Makefile); off 64-bit Linux every call answers
 * "cannot tell" (-1, or "" for the note). tests/gpu_libscan_unit.c links it alone: gpu_libscan.c -ldl -lm.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_LIBSCAN_H
#define GPU_LIBSCAN_H

#include <stddef.h>

enum { GB_LIB_ROCBLAS, GB_LIB_HIPBLASLT };

/* the card's gfx id from the kernel, read only: <root>/sys/bus/pci/devices/<pci>/ip_discovery/die/0/GC/0/{major,minor,revision}
   -> "gfx" major minor revision-in-hex: 12.0.1 -> "gfx1201", 11.0.0 -> "gfx1100", 9.0.10 -> "gfx90a". root "" = the real /sys (a test
   passes a made-up tree; see gb_rocm_sysfs_root). 0 = gfx written, -1 = unknown (no PCI address, no such file) */
int gb_libscan_gfx(const char *root, const char *pci, char *gfx, size_t gn);

/* the folder of the loaded shared library that holds addr (dladdr; e.g. a rocBLAS function the caller already dlsym'd) - under ZLUDA
   libcublas.so is in /usr/lib and pulls librocblas.so from /opt/rocm/lib, so it is never the caller's own folder. 0 = written, -1 = unknown */
int gb_libscan_dir_of(const void *addr, char *dir, size_t dn);

/* count the FP16 matrix-multiply kernels that library lib ships for gfx. lib_dir = the folder of the loaded library file
   (gb_libscan_dir_of); the scan reads
     GB_LIB_ROCBLAS:   $ROCBLAS_TENSILE_LIBPATH if set, else <lib_dir>/rocblas/library: TensileLibrary_Type_HH*_<gfx>*.dat (plain files)
     GB_LIB_HIPBLASLT: <lib_dir>/hipblaslt/library/<gfx>/ *HH_HPA*.dat.zlib (zlib-compressed)
   n_kernels = the kernel names ("Cijk_..."), n_mx = those that use the matrix units (a "_MI<d>x<d>x<d>" part in the name).
   0 = counted (n_kernels > 0), -1 = cannot tell (no such folder, no file for gfx, unreadable, zlib missing; why says which) */
int gb_libscan(int lib, const char *lib_dir, const char *gfx, int *n_kernels, int *n_mx, char *why, size_t wn);

/* the line for gb_info.lib_note (size on): blas = the library the FP16 vendor-library row calls ("rocBLAS", or "rocBLAS (under ZLUDA's
   cuBLAS)"), blas_dir / lt_dir = the folders of the loaded rocBLAS / hipBLASLt (NULL or "" = not found; hipBLASLt is only looked for on
   disk, never loaded here). Written only when the rocBLAS scan counted kernels and none of them uses the matrix units:
     GB_LIBSCAN_NO_MX_FMT (blas, gfx) - and only when it is PROVEN from the files that they are generic fallback kernels: every
     FP16 kernel file the scan read for gfx has "_fallback_" in its name (a kernel count alone never says "fallback"; tuned files
     without matrix units, e.g. gfx1030, write nothing) - then GB_LIBSCAN_LT_HAS when the hipBLASLt scan counted matrix-unit
     kernels for gfx.
   Everything else (matrix-unit kernels found, cannot tell) writes "" - never a guess */
void gb_libscan_note(const char *blas, const char *blas_dir, const char *lt_dir, const char *gfx, char *out, size_t on);

/* the agreed texts (bench_gpucompare.c shows the line as "FP16 library"; the guide quotes them). 4.1 fix round 3 (review I-4): no fixed
   FP16 / FP32 ratio is claimed - on a Radeon RX 9070 XT (rocBLAS fallback kernels, gfx1201) the FP16 vendor-library row measured 0.8x
   FP32 at 1024, 1.6x at 4096 and 0.8x at 8192, every time far below the matrix-unit row (25.6 against 147.7 thousand GFLOPS at 4096).
   With "rocBLAS (under ZLUDA's cuBLAS)" and GB_LIBSCAN_LT_HAS the line is 260 characters (gb_info.lib_note holds 320) */
#define GB_LIBSCAN_NO_MX_FMT "%s has no matrix-unit kernels for %s (only generic fallback kernels), so the FP16 vendor-library row runs on " \
                             "the vector units only, far below what matrix units can do"
#define GB_LIBSCAN_LT_HAS "; hipBLASLt has them (see the vendor-library matrix-unit row)"   /* 4.2: "vendor-library", as there are two matrix-unit rows */

#endif
