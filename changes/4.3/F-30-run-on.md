"Run on" helpers (4.3, stream F4, Task 30) and the amd-pstate extras of the CPU section (stream F5): the read-only parts.
The benchmark pages, the CLI option and the history record that use the helpers come with stream C (Tasks 31-33); the
place of the amd-pstate lines in the CPU section comes with Task 28.

### Added

- **"Run on" helpers** (`x3d_cache.c`, `x3d_cache.h`). On a two-CCD AMD chip (exactly two L3 caches, and /proc/cpuinfo
  says AMD), the CPU and Cache & Memory
  benchmarks can run on the whole CPU (the default) or on one CCD. The helpers only read; the pinning of the benchmark's
  own threads is the caller's (stream C):
  - `x3d_run_choices` - the choices, whole CPU first: "whole CPU", "CCD 0 (V-Cache)", "CCD 1". None (the choice is hidden) on a one-CCD CPU,
    on Intel / Arm CPUs with two L3 caches, on Threadripper / EPYC (three or more), or when /proc/cpuinfo cannot be read. "(V-Cache)" only on the CCD with the larger L3 of an X3D chip; on both CCDs of a V-Cache-on-both
    chip (9950X3D2); on neither CCD of a two-CCD chip without V-Cache (9950X).
  - `x3d_run_parse` - "all" (any CPU) or "ccd0" / "ccd1" (only on a two-CCD AMD chip). Anything else,
    e.g. "ccd1" saved on another PC and read on a one-CCD CPU, is refused (-1), so the caller can refuse the run before it
    starts.
  - `x3d_run_cpus` - the online logical CPUs of that CCD (or of every CCD for the whole CPU), ascending; a CPU whose
    `cpuN/online` says 0 is left out, read at the time of the call.
  - `x3d_run_label` - "whole CPU", "CCD 0 (V-Cache)", "CCD 1" for results and Benchmark History ("ran on CCD 0
    (V-Cache)").
- **amd-pstate extras** (`pstate_extra.c`, `pstate_extra.h`, new): dynamic EPP and the per-core floor frequency, read-only,
  shown only when the kernel offers them. When neither is offered (every released kernel so far, and the author's
  7.4-rc7 kernel) nothing at all is shown - no "not available" line. The lines:
  - "Dynamic EPP (amd-pstate): on." / "Dynamic EPP (amd-pstate): off." ("not readable." when the file is there but its
    value is not);
  - "Floor frequency (amd-pstate): 3000 MHz on every core." when every core has the same floor;
  - "Floor frequency (amd-pstate), per core: 3000 MHz on CPUs 0-1,3; 3500 MHz on CPUs 2,4-6." when they differ (logical
    CPU numbers; each clock once; the line ends in " ..." if it would pass 2 KB).
  Where it reads (both features are public, unmerged patch series, untested on a real kernel):
  - dynamic EPP: `/sys/devices/system/cpu/amd_pstate/dynamic_epp` first, then `cpufreq/policy0/dynamic_epp` ("enabled" /
    "disabled", "1" / "0"); and policy0's `energy_performance_preference` = "dynamic" (the form of a later rework that
    drops the file) counts as on. Sources: "[PATCH v6 1/5] cpufreq/amd-pstate: Add dynamic energy performance
    preference" (Mario Limonciello, https://lkml.iu.edu/hypermail/linux/kernel/2603.3/11247.html) and "[PATCH v3 5/9]
    cpufreq/amd-pstate: Remove amd_dynamic_epp cmdline and dynamic_epp sysfs" (K Prateek Nayak,
    https://lkml.iu.edu/2607.3/04281.html).
  - floor frequency: `cpufreq/policyN/amd_pstate_floor_freq` (kHz), else `cpuN/cpufreq/amd_pstate_floor_freq`; the CPUs of
    a policy from `policyN/affected_cpus` (CPU N when that file is missing). Source: "[PATCH v4 06/12] amd-pstate: Add
    sysfs support for floor_freq and floor_count" (Gautham R. Shenoy, https://lkml.iu.edu/2603.3/06091.html) and its
    documentation patch (https://lkml.iu.edu/hypermail/linux/kernel/2603.2/11181.html).

### Tests

- `tests/x3d_unit.c` (`make test-x3d`): `t_run_choices_1ccd` (0 on the one-CCD 7800X3D and on Intel),
  `t_run_choices_2ccd_x3d` ("whole CPU", "CCD 0 (V-Cache)", "CCD 1"; max honoured; labels cut safely),
  `t_run_choices_vcache_second` ("CCD 1 (V-Cache)"; both labelled on the 9950X3D2), `t_run_choices_9950` (no
  "(V-Cache)"), `t_run_only_two_ccd_amd` (Intel two-socket and Arm trees with two L3s, a hand-built AMD CPU with four
  L3s, and two L3s with /proc/cpuinfo unreadable: 0 choices, "ccd0" / "ccd2" refused, "all" accepted), `t_run_parse` ("ccd1" and "ccd0" on one CCD -> -1; "all" everywhere; junk, trailing text, leading zero, overflow, NULL),
  `t_run_cpus` (on `2ccd-9950`: CCD 1 -> 16 CPUs 8-15,24-31; CCD 0's list names CPU 7, whose `online` is 0 -> 15 CPUs
  without 7; whole CPU -> 31, ascending; on `2ccd-9950x3d`: CCD 1 -> 15; hand-made lists: unsorted / repeated, backwards,
  past the CPU limit, junk, and a list cut at 63 characters whose last entry is dropped).
  `t_pse_both` (dynamic EPP on; one "every core" line), `t_pse_floor_mixed` (the per-core line; policy0's "0"; a policy
  without `affected_cpus`; the `cpuN/cpufreq` fallback; a CPU without a floor), `t_pse_none` (an amd-pstate PC without
  the extras, and no tree at all: nothing written), `t_pse_other_forms` (EPP "dynamic"; "1"; one policy for two CPUs; a
  1024-CPU mixed line stays under 2 KB; an unknown value -> "not readable.").
- New made-up trees (written by `tests/x3d_fixtures/make-fixtures.sh`, committed): `pstate-extras`,
  `pstate-floor-mixed`, `pstate-none`, `pstate-epp-dynamic`, `pstate-shared-policy`, `pstate-dyn-unknown`.
- The link probe (`tests/x3d_probe.c`) now also calls `x3d_run_choices`, `x3d_run_parse`, `x3d_run_cpus`,
  `x3d_run_label`, `pse_read` and `pse_render`, linked from `$(T43LIB)` alone.

### Docs to fold

**CHANGELOG.md** (`## 4.3.0`, Added):

- "Run on" for the CPU and Cache & Memory benchmarks on two-CCD AMD chips: whole CPU (default), CCD 0 or CCD 1, with
  "(V-Cache)" on the CCD that has the stacked cache. Only the benchmark's own threads are pinned while it runs; nothing on
  the system changes. Hidden on one-CCD CPUs. (Helpers in this task; the pages and the CLI option with stream C.)
- amd-pstate extras in the CPU section: whether dynamic EPP is on, and the floor frequency of each core - shown only when
  the kernel offers them (not yet in a released kernel). Read-only.

**docs/USER-GUIDE.md** (Benchmarks, CPU and Cache & Memory pages - a "Run on" paragraph):

- **Run on** (only on two-CCD AMD chips, such as a Ryzen 9 7950X3D or 9950X): run the benchmark on the whole CPU
  (the default), or on one CCD - the group of cores that shares one L3 cache. On X3D chips the CCD with the stacked cache
  is marked "(V-Cache)", so you can compare the cache-rich CCD with the faster one. Only the benchmark's own threads are
  kept on that CCD while it runs; nothing on the system is changed. A CCD run is never compared with a whole-CPU run or
  with a run on the other CCD. On a CPU with one CCD (for example a Ryzen 7 7800X3D), on Threadripper and EPYC, and on Intel or Arm CPUs the choice is
  not shown.

**docs/USER-GUIDE.md** (the CPU section / Processors page, under the amd-pstate lines):

- **Dynamic EPP (amd-pstate)** - on or off. When on, the amd-pstate driver picks the energy/performance preference by
  itself. **Floor frequency (amd-pstate)** - the floor clock amd-pstate reports for each core, as one line when every
  core has the same value, otherwise per core. Both are shown only when the kernel offers them (they are new kernel
  features, not yet in a released kernel); otherwise nothing is shown.

**CREDITS.md / README credits** (x3d-toggle entry):

- x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the idea of "Run on" a single CCD - its
  `src/stress.c` moves a load from one CCD to the other, its `scripts/framework/ccd.sh` builds a CPU mask per CCD. Idea
  only, no code adapted. And the idea of showing amd-pstate's `dynamic_epp` and `amd_pstate_floor_freq` (x3d-toggle
  reads them in `src/daemon/config.c`, `src/gtk4/pages/gui_cpu.c`, `src/gtk4/popups/popup_topology.c`): idea and file
  names only, no code.

**packaging/release-notes** (4.3.0, untested hardware):

- Run on is hidden on one-CCD CPUs and untested on the author's PC; reports welcome.
- The amd-pstate extras (dynamic EPP, floor frequency) follow public kernel patch series that are not merged yet; the
  author's 7.4-rc7 kernel has neither, so they are tested on made-up /sys trees only; reports welcome.
