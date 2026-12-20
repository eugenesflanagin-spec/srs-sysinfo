Run conditions (4.3, stream G1, Task 34): the reader. It records the software settings a benchmark ran under, as one line,
a warning, a Benchmark History token and a then / now difference. Read-only. The result line and the warning in the
benchmarks come with stream C (Task 36). The history column and the "conditions differed" note of vs last / vs best come
with stream D (Task 35).

### Added

- **Run conditions** (`runcond.c`, `runcond.h`, new). What it reads:
  - the CPU driver and governor;
  - the EPP, and on how many CPU threads it is set;
  - boost on or off;
  - the CPU clock range: the lowest `scaling_min_freq` and the highest `scaling_max_freq`, and the CPU's own range from
    `cpuinfo_min_freq` / `cpuinfo_max_freq`;
  - the tuned profile, from `/etc/tuned/active_profile`, only while tuned runs: the file is not empty and
    `/run/tuned/tuned.pid` exists (files only: no `tuned-adm` runs and no process is looked at; a stopped tuned leaves
    the profile file behind);
  - the sched_ext scheduler;
  - the THP mode;
  - for a storage run, the drive's I/O scheduler.

  Every value comes from a file a normal user can read. Nothing is written and no program is run. The readers are
  `cpu_pstate.c`'s `cpw_ps_read` and `thp_info.c`; on intel_pstate, boost comes from `intel_pstate/no_turbo`.
  - `rc_line`: "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053
    MHz, tuned cachyos-gaming, scheduler scx_lavd, THP always". A storage run adds ", I/O scheduler adios".
    - Parts SRS cannot read are left out: no tuned, no sched_ext, no EPP, an Intel PC.
    - amd-pstate is shown as "amd-pstate <mode>". Every other driver is shown as the kernel names it ("intel_pstate").
    - The governor is shown unless an EPP is in use and the governor is "performance": that governor holds the EPP at
      performance, so the EPP part already says it.
    - The scheduler is named as OS Latency names it: sched_ext's `root/ops` "lavd_1.1.4_..." becomes "scx_lavd".
  - `rc_warning`: one plain line, never a refusal, and only for a condition that can lower a result. When several
    apply, only the first in this order is shown:
    1. "Boost was off during this run - results are lower than this CPU can do."
    2. "The CPU governor was powersave during this run - results are lower than this CPU can do." This one appears only
       when no EPP is in use. With amd-pstate active or intel_pstate, powersave is the stock governor and the EPP
       decides.
    3. "The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do."
       This one appears when `scaling_max_freq` is more than 1 % below `cpuinfo_max_freq`, so a driver's rounding
       (5053000 against 5053377 kHz) is never "capped". A clock pinned low (lowest = highest = 3000 MHz) gets this
       sentence too.

    A clock pinned at full speed (the lowest raised to the highest, as tuned's cachyos-gaming profile does) is never a
    warning: it does not lower a result. It stays in the line ("CPU clock range 5053-5053 MHz"), the token and the
    then / now difference.
  - `rc_encode` / `rc_decode`: one token with no spaces, for the history row:
    `gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-`.
    - Clocks are in MHz. "-" means not known.
    - In a value, whitespace becomes "+", and ";", "=" and other characters outside printable ASCII become "_". A value
      that is "-" itself becomes "_".
    - Keys that a later SRS adds are skipped.
    - A run with nothing known (no capture, a failed read) encodes as "-". So does a token that does not fit the
      buffer whole (give it at least 320 bytes): a cut token could still decode with a wrong value.
    - "-", an empty string or garbage decodes as "no conditions" (-1).
  - `rc_diff`: "tuned profile powersave → throughput-performance; boost off → on", and how many settings differ.
    - The fixed order: tuned profile, governor, EPP, boost, lowest CPU clock, highest CPU clock, scheduler, THP, I/O
      scheduler.
    - A value not known on either side is not a difference. The exceptions are tuned and sched_ext, where "none" counts
      as a value.
    - A boost change is named once: the highest clock it moves with the top is not named as well.
  - `rc_capture` / `rc_last`: a copy kept by the process when a run starts (thread-safe), given back for 6 hours.

### Tests

- `tests/runcond_unit.c` (`make test-x3d`, 214 checks):
  - `t_rc_normal` (the exact line);
  - `t_rc_none_normal` (no warning);
  - `t_rc_warning_boost_off`, `t_rc_warning_pinned` (pinned at full speed 5053000 / 5053377: no warning, but in the
    line, the token and the difference; pinned low: the cap sentence; capped low: the cap sentence; boost off while
    pinned: the boost sentence; a one-clock CPU: nothing),
    `t_rc_warning_max_capped` (a rounding within 1 % is not capped, a cap just past 1 % is), `t_rc_warning_powersave`
    (amd-pstate passive; no warning with an EPP);
  - `t_rc_no_tuned_no_scx` (an empty `active_profile`; a profile without `tuned.pid` -> left out, encoded "-"; an Intel PC with intel_pstate, EPP on 6 of 8 CPUs and sched_ext
    off; nothing known -> no line);
  - `t_rc_iosched` (adios; bad drive names are not read);
  - `t_rc_encode_roundtrip` (the exact token; encode, decode and encode again give the same string; values that are
    cleaned up; nothing known -> "-"; a buffer too small, also one cutting inside max -> "-");
  - `t_rc_decode_garbage`;
  - `t_rc_diff` (the exact text with count 2; rounding is not a difference; boost moving the top; unknown on one side;
    all nine kinds; a small buffer);
  - `t_rc_capture_last`;
  - `t_rc_no_root` (with a test root and no THP hook, nothing of this PC is read).
- New made-up trees (written by `tests/runcond_fixtures/make-fixtures.sh`, committed): `normal`, `boost-off`,
  `min-locked` (pinned at full speed), `pinned-low`, `max-capped`, `powersave`, `no-tuned`, `tuned-stopped`, `no-scx`, `storage`.
- The link probe (`tests/x3d_probe.c`) now also calls all eight `rc_*` functions, linked from `$(T43LIB)` alone.
  `runcond.c`, `cpu_pstate.c` and `thp_info.c` joined `T43LIB`.

### Docs to fold

- **CHANGELOG.md**, `## 4.3.0 - 2026-12-XX`, Added:
  "Run conditions: every benchmark result records the software settings it ran under: CPU governor, EPP, boost, the CPU
  clock range, the tuned profile, the sched_ext scheduler, THP and, for storage tests, the drive's I/O scheduler. A
  plain warning appears when a setting can lower results: boost off, the governor powersave, or the highest clock
  capped below the CPU's top. Read-only. (Idea from archmode.)"
- **docs/USER-GUIDE.md**, Benchmarks (chapter 9, next to 9.10 Benchmark History), a new "Run conditions" part:
  "Every benchmark result has one Run conditions line. It shows the software settings the run used, for example: Run
  conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053 MHz, tuned
  cachyos-gaming, scheduler scx_lavd, THP always. Storage tests add the drive's I/O scheduler. Anything this PC does not
  have (no tuned, no sched_ext scheduler) is left out. Programs such as tuned, gamemode, power-profiles-daemon or
  SRS's own CPU Tuning change these settings, and they stay changed until something sets them back. When a setting
  makes results lower than the CPU can do, one warning line appears under the result (boost off, governor powersave,
  highest clock capped below the CPU's top). A clock pinned at full speed is shown in the line but is not a warning,
  because it does not lower results. It is a warning only; the
  benchmark still runs. SRS only reads these settings; it never changes them. Benchmark History keeps the conditions
  with each run, and vs last / vs best says which ones differed."
- **docs/GLOSSARY.md**: EPP, Governor (CPU), THP, Boost, sched_ext and I/O scheduler are already there. Add:
  - R: "**Run conditions** - the software settings a benchmark ran under: CPU driver and governor, EPP, boost, the
    CPU clock range, the tuned profile, the sched_ext scheduler, THP and a storage test's I/O scheduler. Shown as one
    line with each result and kept in Benchmark History (4.3). SRS only reads them. *See: User Guide, Benchmarks, Run
    conditions.*"
  - T: "**tuned profile** - the set of power and performance settings the tuned service applies (for example
    throughput-performance or powersave). SRS reads the active one from `/etc/tuned/active_profile` while tuned runs. *See: User Guide,
    Benchmarks, Run conditions.*"
- **CREDITS.md** and **README.md** credits:
  "archmode by the ArchMode Contributors (theofficalnoodles), MIT licence, https://github.com/theofficalnoodles/ArchMode:
  idea only (recording run conditions with benchmark results; the PCIe runtime power-management count)"
- **Release notes**: "Run conditions on Intel (intel_pstate) and in amd-pstate passive / guided mode were tested on
  made-up /sys trees only. Reports are welcome."
