Benchmark results keep their colours in the window (4.3 part A, Task 33b). Stream C's request (Task 23): the window ran
every engine with no output (`o = NULL`) and then showed the saved `bench-<name>.txt` through `bench_show_last`, all in
black, so the grey "within normal variation", the green / red vs last and vs best cells, the teal "Compared with earlier
runs" title and the orange busy / settings / run-conditions / "much lower than your usual" lines were lost. Only
`gui_gtk.c` changed; no engine (bench*.c) was touched.

### Changed

- **The worker records, the page replays** (`gui_gtk.c`, `bench_worker`): every engine except the GPU Compute
  comparison now gets a recording `srs_out` (the existing `rc_text` / `rc_tab` / `rc_par` / `rc_tabs` recorder of the
  sortable tables: GLib only, no GTK call on the worker thread). `gui = 1`, so `busy_cond_begin` prints no command-line
  warning on standard error. `bench_save_render` already renders the same function into the file and into `o`, so the
  recording is the saved result with its colours.
- **Shown only when it is the saved result** (`bench_show_rec`): `bench_done` reads the file as before (into a second
  recording) and shows the run's recording only when its text equals the file's, spaces, tabs and line ends aside.
  Anything else shows the file exactly as before. That covers an engine that refused before its result was saved
  (its red line is all the recording has), a Stop with no result, and any future engine whose two renders differ.
  The coloured text keeps the page's monospace font; the columns are the window's tab stops instead of spaces.
- **Kept for the Storage page's switch** (`swin.bm_rec`, `bm_rec_name`): the shown recording stays with the page, so
  switching the Storage page's Test between Speed and SLC cache size and back shows the last run in colour again
  (still only while the file is that run's). Freed when the page or window closes (`on_destroy`, `on_tab_destroy`).
- **Memory:** the recording is made at the start of `bench_worker` and freed at the end of `bench_done` in every path
  (no window any more, not shown, or handed to the page). The thread-start failure path never made one.

### Not in colour (the saved file, in black, as before)

- A page opened later (no recording exists for an older result), and a result written by a command-line run.
- GPU Compute comparison: its engine runs in a child process (2.6.0), so there is nothing to record in the window.
- GPU Burnin: it runs on the Stress & Burnin page in its own process and shows `bench-gpuburn.txt`.
- The "Not started", "Stopped - no result" and "Not enough memory" views (they show the last finished result, which
  has no recording).

### Tests

- New `tests/bench-colour-gui-test.sh SRS-GUI` (run at the end of `tests/bootcheck-gui-test.sh`, so by
  `make test-bootcheck`): xvfb-run, WAYLAND_DISPLAY unset, the private bus and runtime folder, a scratch HOME and all
  four XDG folders, `SRS_TESTING=1`, the quiet made-up /proc for the busy figures and the made-up two-CCD tree. Two
  Cache & Memory runs (SRS_TEST_BENCH_AUTO: one thread, 0.2 s a test, nice 19) on one home. A new test hook,
  `SRS_TEST_BENCH_VIEW_DUMP=FILE` (only with `SRS_TESTING=1`), writes the result view with each run of text after its
  colour and style (`{teal,b,m}Compared with earlier runs`); with `SRS_TEST_BENCH_AUTO` set, bench_done also prints
  `SRS-TEST: bench NAME colours=0|1`. Checks: both runs shown in colour; the title teal and bold; the first run's
  "Nothing to compare with yet" grey; in the second run a vs last cell with a value in green, red or grey, and at
  least one coloured compared cell with a number; at least four colours in the view; the view's text equals
  `bench-cachemem.txt` (spaces aside); no cell cut with "..."; no GLib / GTK warning; the real runtime folder untouched.
- By hand (not committed), the same two runs on the other pages: CPU Benchmark (one CPU at a time), IPI Delay, Crypto,
  SRS Pi, Prime Sieve, CPU Compute, Everyday Work and OS Latency all print `colours=1` with the teal title. Memory
  Latency opened as a tab is the "numa-speeds" page, which draws its report item (already in colour, no change).

### Known differences

- Copy on a page just shown in colour copies the window's text (cells separated by tabs, like every report item's
  page), not the file's space-aligned columns. A page opened later still copies the file's text.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
