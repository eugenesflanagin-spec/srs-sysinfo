/* gpuburn_vram.h - the pure parts of GPU Burnin's VRAM pattern load (SRS 3.0), shared by its Vulkan back end
 * (gpuburn_vk.c) and the CPU-only unit test (tests/gpuburn_vram_unit.c): the pattern of a word, the first pattern mode of
 * a part, the next seed, and how much video memory the load fills. No I/O, no globals.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPUBURN_VRAM_H
#define GPUBURN_VRAM_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#define GB_VRAM_FREE_PCT 70         /* a graphics card: 70 % of what the driver reports free */
#define GB_VRAM_SMALL_MB 512        /* an integrated GPU (its "video memory" is the PC's RAM) or a device of another kind:
                                       at most this much, unless the caller names a size */
#define GB_VRAM_MIN_DISCRETE_MB 512 /* a graphics card: at least this much, else the load does not start - a smaller fill can
                                       sit in the GPU's cache (64 - 128 MB on current cards), so the memory chips would not be
                                       checked (3.0 RTM L57) */
#define GB_VRAM_FULL_DISCRETE_MB 1024 /* below this (and from GB_VRAM_MIN_DISCRETE_MB) it runs, but the result says plainly that
                                        only part of the video memory was tested, and how much (owner decision, 3.0 RTM L57) */
#define GB_VRAM_TOO_LITTLE "the driver reports too little free video memory on this graphics card: less than 512 MiB to fill, " \
                           "which the GPU's own cache could hold, so the memory chips would not be checked (close programs that use video memory)"

/* the pattern of word w (counted over the whole fill) for one pass: the SAME function as pat() in
   shaders/gpu/vram_pat.comp (tests/gpuburn_vram_unit.c compares the two texts). 3.0 phase 9 triple check: the
   checkerboard's phase and the walking one's place come from the seed's TOP bits - the low bits of the seed sequence
   (an LCG) repeat after 2 and 32 steps, and a part meets each mode every 4th pass, so the checkerboard was always in the
   same phase and the walking one reached 8 of the 32 bit places */
static inline uint32_t gb_vram_pat(uint32_t w, uint32_t seed, uint32_t mode)
{
    if (mode == 0u) return w * 2654435761u + seed;
    if (mode == 1u) return ~(w * 2654435761u + seed);
    if (mode == 2u) return ((w ^ (seed >> 31)) & 1u) != 0u ? 0xAAAAAAAAu : 0x55555555u;
    return 1u << ((w + (seed >> 27)) & 31u);
}
/* the seed of a part's next pass */
static inline uint32_t gb_vram_next_seed(uint32_t s) { return s * 1664525u + 1013904223u; }
/* the first seed and mode of part i. The word index wraps past 16 GiB (2^32 words), so parts i and i + 32 of a fill of
   64 parts of 512 MiB see the same word numbers: their modes are 2 apart (1 apart between their two passes of a round),
   so they never hold the same pattern mode at the same time (3.0 phase 9 triple check: they held the same checkerboard and
   walking one) */
static inline uint32_t gb_vram_first_seed(int i, uint32_t base) { return base ^ ((uint32_t)i * 0x9E3779B9u); }
static inline uint32_t gb_vram_first_mode(int i) { return ((uint32_t)i + 2u * ((uint32_t)i >> 5)) & 3u; }

/* how many bytes the VRAM load fills. want_b > 0: the caller's size (as asked). Else a graphics card (discrete):
   GB_VRAM_FREE_PCT of what the driver reports free (have_free), or half of the video memory heap when the driver gives
   no free figure; an integrated GPU or a device of another kind: the same, but at most GB_VRAM_SMALL_MB. A graphics card
   gets at least GB_VRAM_MIN_DISCRETE_MB, else the load is refused (3.0 RTM L57; below GB_VRAM_FULL_DISCRETE_MB the run says
   that only part of the memory was tested). cap_b: the most
   the load can hold (its parts). Returns the bytes (a multiple of 16384, at least 16384), or 0 = refuse: the driver
   reports no free video memory (*why), or nothing to fill */
static inline double gb_vram_fill_bytes(int discrete, int have_free, double free_b, double heap_b, double want_b, double cap_b, const char **why)
{
    double w = want_b;
    *why = "";
    if (!(want_b > 0)) {
        if (have_free && !(free_b > 0)) { *why = "the driver reports no free video memory"; return 0; }
        w = have_free ? free_b * GB_VRAM_FREE_PCT / 100.0 : heap_b / 2;
        if (!discrete && w > (double)GB_VRAM_SMALL_MB * 1048576.0) w = (double)GB_VRAM_SMALL_MB * 1048576.0;
    }
    if (!(w > 0)) w = 0;
    if (w > cap_b) w = cap_b;
    w = (double)((unsigned long long)(w / 16384.0)) * 16384.0;
    if (w < 16384.0) { *why = "the driver reports no video memory to fill"; return 0; }
    if (discrete && w < (double)GB_VRAM_MIN_DISCRETE_MB * 1048576.0) { *why = GB_VRAM_TOO_LITTLE; return 0; }
    return w;
}

/* the wrong-value count of one submission from the shader's two counter words: cnt[0] and the carry of its overflow,
   cnt[1] (3.0 RTM L58: one word wrapped when a piece read back about 2^32 wrong words). Saturates where long is 32 bits */
static inline long gb_vram_count(uint32_t lo, uint32_t hi)
{
    unsigned long long v = ((unsigned long long)hi << 32) | lo;
    return v > (unsigned long long)LONG_MAX ? LONG_MAX : (long)v;
}

#endif
