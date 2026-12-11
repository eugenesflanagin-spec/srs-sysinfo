GPU Benchmark and the Vulkan back end (4.1): FP16 packed pairs and one value at a time, the FP16 note, large matrices on Vulkan.

### Changed

- **The FP16 row of the GPU Benchmark now says what it always measured: "FP16 multiply-add (packed pairs)".** The test has
  always worked on pairs of FP16 values (two values per instruction); only the row name is new. The shader, the test word
  `fp16` and the history id are unchanged, so every older FP16 result is the same work and still compares.
- **A note under the result explains the FP16 number.** On a Radeon RX 7000 or 9000 card: "FP16 multiply-add here works on
  packed pairs (two FP16 values per instruction). On Radeon RX 7000 and 9000 cards AMD rates FP16 and FP32 vector maths the
  same, so about 1x the FP32 speed is normal; FP16 is faster only on the card's matrix units." On other cards only the first
  sentence. SRS tells the card family from the card's graphics-core version in /sys (read only), or from its name.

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
  either check fails, that cell says "not run at ..." and why. The 5-second "GPU hung" guard is unchanged. GPU Burnin is not
  changed (FP16 there stays at most 2048 x 2048).
- **The matrix-unit row says why Vulkan has none:** "SRS has no matrix-unit kernel for Vulkan yet".
- For developers: `tools/vk-isa-dump.c` shows the driver's machine code of SRS's GPU shaders without running them (pipelines
  only; it refuses to start unless Mesa's drm-shim stands in for the card, or `--real-device` is given). Not built by default.

---

## Text for agent 3 (paperwork)

### USER-GUIDE.md section 9.17 GPU Benchmark - "What it measures", replace the FP32/FP16/FP64 bullet with

- **FP32, FP16, FP64 multiply-add** - floating-point maths (numbers with a decimal point) at three precisions: FP32 (single
  precision) is what games and most GPU programs use, FP16 (half precision) is used by AI and some effects, FP64 (double
  precision) by science programs. In **GFLOPS** - billions of operations per second. Most gaming cards do FP64 at only a small
  fraction of their FP32 speed; that is normal. A card or driver without FP16 or FP64 says "not supported".
  FP16 is measured two ways:
  - **FP16 multiply-add (packed pairs)** - two FP16 values per instruction. This
    is the FP16 test SRS has always had (only the name is new in 4.1), so older results compare with it.
  - **FP16 multiply-add (one value at a time)** - the same work with one FP16 value per instruction. Next to the packed row it
    shows what working on pairs gains on your card.
  On Radeon RX 7000 and 9000 cards packed FP16 comes out about as fast as FP32, and the page says why: AMD rates FP16 and FP32
  vector maths the same on these cards (they run FP32 two at a time as well); FP16 is much faster only on the card's matrix units,
  which this page does not use (see GPU Compute's matrix-unit row).

  (Owner check before release, O5: the machine code suggests one value at a time runs at about half the packed speed on the
  RX 9070 XT; not measured yet. Add the measured ratio here if you want a number in the guide.)

### USER-GUIDE.md section 9.17 - "Reading the result", add

- FP16 packed pairs at about the FP32 speed is normal on Radeon RX 7000 / 9000 (see above); on a Radeon RX 6000 or older,
  packed FP16 is usually about twice FP32.

  (Owner check: the RX 6000 sentence is from the plan's reading of the architecture, not measured; keep or drop.)

### USER-GUIDE.md section 9.19 GPU Compute - Vulkan column facts

- The Vulkan column runs the large rows (4096 / 8192) with its own kernels, FP32 and FP16; FP16 stays exact up to 8192.
- Before a large multiply the Vulkan column checks the free video memory the driver reports (it needs room for four matrices)
  and times the first multiply at that size; a size that would not fit or would make one piece of GPU work longer than half a
  second is "not run at ..." with the reason, never an error.
- Matrix-unit row on Vulkan: "SRS has no matrix-unit kernel for Vulkan yet" (a cooperative-matrix shader is an option for 4.2).

### CLI-REFERENCE.md `gpu` (and the man page's `gpu` line, and the usage text in cli.c)

- `--only` list: fp32, fp16, fp16s, fp64, int32, read, write, copy, upload, download, latency.
- Option table: "`--only LIST` | Run only these tests (comma-separated): fp32, fp16 (FP16 packed pairs), fp16s (FP16 one value at
  a time), fp64, int32, read, write, copy, upload, download, latency".
- cli.c (agent 3's file) has the list twice: the usage string of `cmd_gpu` and the "unknown --only value" message (`valid: ...`).
  The parser itself already accepts `fp16s` (it walks every test word).
- The time estimate in `cmd_gpu` counts the tests from the same list, so a full run counts 11 tests now (was 10): about 0.15 s
  longer per second of `--seconds`, nothing to change.

### GLOSSARY.md

- **Packed maths (FP16 pairs)** - two FP16 numbers kept side by side in one 32-bit register and worked on by one instruction, so
  one instruction does two FP16 sums. Radeon RX 7000 / 9000 also do two FP32 sums at a time (another way), so there FP16 and FP32
  end up equal.

  (Owner check: whether to add how other makers' cards behave - not verified here; NVIDIA's gaming cards are said to run
  non-matrix FP16 at the FP32 rate.)

### History line (bench-history.tsv)

- `gpu` results: `fp16` keeps meaning packed pairs (unchanged shader); the new test writes `fp16s`, right after `fp16`. An old
  line never contains `fp16s`.
