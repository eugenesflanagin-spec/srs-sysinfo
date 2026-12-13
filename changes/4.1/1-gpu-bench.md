GPU Benchmark and the Vulkan back end (4.1): FP16 packed pairs and one value at a time, the FP16 note, large matrices on Vulkan.

### Changed

- **The FP16 row of the GPU Benchmark now says what it always measured: "FP16 multiply-add (packed pairs)".** The test has
  always worked on pairs of FP16 values (two values per instruction); only the row name is new. The shader, the test word
  `fp16` and the history id are unchanged, so every older FP16 result is the same work and still compares.
- **A note under the result explains the FP16 number.** On a Radeon RX 7000 or 9000 card (and Radeon graphics with the same
  graphics core built into a processor): "FP16 multiply-add here works on packed pairs (two FP16 values per instruction). On
  Radeon RX 7000 and 9000 cards packed FP16 at about the FP32 speed is expected, not a fault (measured on a Radeon RX 9070 XT: about
  1.04x); on these cards FP16 is faster mainly through the card's matrix units (GPU Compute's matrix-unit row)." On other cards
  only the first sentence. SRS tells the card family from the card's graphics-core version in /sys (read only), or from its name.
- **The time it names is about 18 s at the defaults** (11 tests x 1 s x 1.5 + 2 s), in the command line's help, the window's
  status line and launcher, and the docs; they said about 15 s, from before the 11th test. The window's start question now
  counts all 11 tests (it said 10 and worked out 17 s).

### Added

- **New GPU Benchmark test "FP16 multiply-add (one value at a time)"** (test word `fp16s`, shown right after the packed row):
  the same FP16 work without pairs, one FP16 value per instruction. Next to the packed row it shows what working on pairs
  gains on your card. Before showing it I checked the machine code that the Radeon Vulkan driver (RADV, Mesa 27.0-devel) makes
  for an RX 9070 XT (gfx1201), without the card: the packed test really uses the packed instruction (`v_pk_fma_f16`) and the
  new test really stays one value at a time (`v_fma_f16`); the driver does not pack it again on its own. A note under the
  result says what the row is. `--only fp16s` runs it alone; the old test words keep their meaning.
- **Large matrices on Vulkan (for the GPU Compute comparison's new large rows).** The Vulkan column can now multiply 4096 x 4096
  and 8192 x 8192 matrices, FP16 too (it was capped at 2048): the test matrices come from one shared pattern that keeps every
  FP16 result exact up to 8192. Before it starts a large multiply SRS checks that the four matrices fit in the free video memory
  the driver reports, and that one piece of GPU work stays under half a second (it times the first multiply at that size); when
  either check fails, that cell says "not run at ..." and why. The 5-second "GPU hung" guard is unchanged. GPU Burnin
  (FP32 and FP64 only) runs the same work as before.
- **The matrix-unit row says why Vulkan has none:** "SRS has no matrix-unit kernel for Vulkan yet".
- For developers: `tools/vk-isa-dump.c` shows the driver's machine code of SRS's GPU shaders without running them (pipelines
  only; it refuses to start unless Mesa's drm-shim stands in for the card, or `--real-device` is given). Not built by default.
