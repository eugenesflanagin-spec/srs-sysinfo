Stream F shown in SRS (4.3 part A, Task 28): the `[x3d]` and `[irqmap]` report items, amd-pstate's extras at the end of
`[cpu]`, Boot Check's `os.x3d_mode`, the AOD line of the CPU Tuning window, and the two new tabs of the Processor page.
Read only on the hardware.

### Added (what this task did)

- **`[x3d]` X3D V-Cache** (`sec_cpu.c`, `s_x3d`; group cpu, Linux data): F's `x3d_read` / `x3d_render`. A CPU without
  V-Cache (L3 found, `any_vcache == 0`) gets only "This CPU has no 3D V-Cache." as a grey note, so srs-gui's "nothing
  to show" check leaves the tab out (the item table has no separate summary flag; this is the same mechanism as the
  other optional items).
- **`[irqmap]` Where Interrupts Land** (`sec_cpu.c`, `s_irqmap`): F's `irq_read` / `irq_group` / `irq_render` on a heap
  `irq_map`; the 10 busiest, `[irqmap:all]` every device interrupt.
- **`[cpu]`**: F's `pse_read` / `pse_render` under the table, only when the kernel offers dynamic EPP or a floor
  frequency (no blank line otherwise). No new item.
- **Item count** 571 -> 573 in every file `tests/item-count-check.sh` checks; `docs/SECTIONS/README.md` Processors group
  44 -> 46 and both rows in "Every item"; `guide_map.inc` regenerated (`docs/gen_guide_map.py`, 573 items mapped).
  USER-GUIDE 6.1's "there are 573 of them" (a wording the checker does not match) and the Boot Check software list of
  `packaging/man/sysreport-search.1` too.
- **Boot Check `os.x3d_mode`** (`bootcheck_collect.c`, `bootcheck_snap.c`): a USER-part, software-class item, label
  "X3D cache preference switch". Added only when `x3d_mode_value` returns 1 (an empty file: "not readable here (the
  file is empty)"); on a PC without the file there is no item at all. Read only under bootcheck_collect.c's own /sys
  rule (`sys_root()` = "" real system, or a made-up root with `SRS_TESTING=1`): a test without a made-up root never
  reaches x3d_cache.c's real-/sys fallback.
- **Processor page tabs** (`gui_gtk.c`, Enthusiast lineup): CPU Summary, Processors, **X3D V-Cache**, **Where Interrupts
  Land**, CPU Clocks, ... The Where Interrupts Land tab has a **Show all** check box (no Alt+letter); ticked, the item is
  drawn again with the argument "all" (`swin.show_all` -> `render()`'s argument when the id has no `:arg`).
- **CPU Tuning window** (`cpu_tuning_gui.c`): one grey line under the tabs with `aod_line`, hidden when empty. Read once
  per window by the sampler thread on its first reading (never on the GTK thread, never per tick); the test dump has
  `aod: <text> | shown` or `aod: (none)`.

### Tests

- `tests/bootcheck_unit.c` (`make test-bootcheck`): `t_x3d_mode_item` (made-up word "t28madeup" then "cache" read from a
  made-up `amd_x3d_vcache` tree, the platform-device path, kind software, user part, label; no file -> no item; cache ->
  frequency is one software change, not due with the default options, due with "kernel and boot-option changes");
  `t_x3d_report_item` (two-CCD 9950X3D fixture: "CCD 1: 32 MB" - this PC has one CCD; the Intel fixture: the one
  sentence with no value text under the GUI's empty-item rule; the one-CCD fixture); `t_irqmap_report_item` (a made-up
  /proc with 12 devices named "t28madeup0..11" and the stand-in systemctl: 10 of 12, "all" lists all 12, the stand-in's
  "service inactive"). `t_collect_user_no_service` now also checks that no `os.x3d_mode` appears
  without a made-up root, with an over-long root, or without the file.
- `tests/bootcheck-gui-test.sh`: `-save=[cpu]` with the `pstate-extras` tree (both lines) and `pstate-none` (neither);
  `-save=[x3d]` (two-CCD, Intel); `-save=[irqmap]` and `[irqmap:all]` on the made-up /proc; the Enthusiast tab dumps
  (X3D V-Cache after Processors, Where Interrupts Land after X3D V-Cache, its `!irqall` button, Show all switched on by
  `SRS_TEST_IRQMAP_SHOW_ALL=1` under `SRS_TESTING=1`); the CPU Tuning window's AOD line with `present-no-driver`
  (the exact sentence), `driver-attrs` ("driver amd-wmi-aod loaded: 3 settings readable" - no such driver exists for
  this PC) and `absent` (nothing).

### Docs folded here

- `docs/SECTIONS/processors.md`: the X3D V-Cache and Where Interrupts Land sections (F-25 / F-26 text, id `irqmap`
  instead of F's suggested `irq`, the GUI's Show all and the CLI's `[irqmap:all]`, Boot Check's item), the amd-pstate
  extras under CPU Table (F-30), Contents and the Processor page tab list.
- `docs/USER-GUIDE.md`: 6.1 tab list, 7.5 paragraphs (X3D V-Cache, Where interrupts land, amd-pstate extras), Boot
  Check's software list, 9.27 CPU Tuning's AOD paragraph (F-27).
- `docs/CLI-REFERENCE.md`: `[x3d]`, `[irqmap]`, `[irqmap:all]`, `[cpu]`'s extras; Boot Check key `os.x3d_mode`.

### Docs to fold (Task 23; files this task does not own)

- **CHANGELOG.md** (`## 4.3.0`, Added): F-25's X3D V-Cache line, F-26's Where interrupts land line (the Core Cycler note
  belongs to Task 29), F-27's AOD line, F-30's amd-pstate extras line; plus "Boot Check records the X3D cache preference
  switch (`os.x3d_mode`) as a software setting where the kernel has it; the Processor page has two new tabs, X3D V-Cache
  and Where Interrupts Land (with Show all)".
- **CREDITS.md / README.md credits**: the shared x3d-toggle entry of F-25 (with F-26's irq.c, F-27's aod.c guard
  pattern and F-30's dynamic_epp / floor_freq idea).
- **README.md**: "SRS adds 31 items of its own" was already stale before this task (538 + 31 = 569, not 571); only the
  "**573** in all" count was changed here.
- **packaging/release-notes** (4.3.0, untested hardware): two-CCD X3D chips (F-25), the amd-pstate extras (F-30),
  boards with an AOD driver (F-27) - made-up /sys only; reports welcome.
- `make guide` (the HTML / PDF guide) was not rebuilt here.

### Notes for Task 23

- `bc_short("os.x3d_mode")` still returns the key itself: the brief's short name "X3D switch" needs `bootcheck_state.c`,
  which this task does not own; software keys are skipped by `bc_setting_changes` anyway, so nothing user-visible uses
  it today.
- Whole-report tests that render `[all]` or the Processor page now run `[irqmap]`: without an absolute
  `SRS_TEST_PROC_ROOT` it reads this PC's /proc/interrupts (read only); under `SRS_TESTING=1` the real systemctl never
  runs (irqbalance's service state is then left out).
