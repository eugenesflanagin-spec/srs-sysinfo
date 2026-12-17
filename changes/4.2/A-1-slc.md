Storage (4.2): an SLC cache size test - one long write until the drive's speed drops, to show how much it writes at full speed today.

### Added

- **SLC cache size test** (`sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]`): one
  long new file, 1 MiB direct-I/O writes with 8 in flight, random data (a new seed each run, the file offset in every
  4 KiB piece) and NOCOW on btrfs, with the speed recorded every second. It stops once the speed has stayed below 60 %
  of the cache speed for 15 s; when the run ends first (the write limit, Stop, the margin) after 5 s or more below
  that line, the drop is still reported from where it began with a **Less certain** line ("seen for only N s", the author's
  note F2 2026-12-14; an I/O error's end is not used). With no drop, the speed in the cache is the best 5-second average
  and a **Speed at the end** line gives the last 5 s (the author's note F3; it was the mean of the whole run). The report shows
  **Today's cache size** (GB written before the drop, at the file system's fill level; or "no drop found in N GB
  written"), the speed in the cache and after it, how full the file system was, what was written, why it stopped, the
  drives under the folder when the file system spans two or more (models and kernel names only), the temperature
  (before and highest), a speed table (each row the average since the row before; a last part shorter than 2 s joins
  the row before, the author's note F4 2026-12-14) and a note saying it is today's size, not a fixed figure. In the window it is
  the Storage Benchmark's **Test** choice (below).
- **Progress on the command line:** while `storage --slc` runs, a helper thread prints the engine's stage text (for
  example `SLC cache test: 42.0 GB written, 1850 MB/s now`) to stderr about every 10 s of real time, so a run of up to
  2 hours does not look stuck. The stdout report is unchanged (the stage is cleared before it is printed);
  `2>/dev/null` hides the lines; a run shorter than 10 s prints none. The test checks that no progress line reaches
  stdout and that any on stderr are well-formed (no timing is asserted).
- **Safety rules:** keeps 5 % of the file system free, at least 20 GB and at most 50 GB (the author, 2026-12-14; was max(10 %, 20 GB)); writes at most the free space minus that, 512 GB
  and `--slc-max-gb` (4-512); free space read again every second (it writes only up to the margin and stops below it;
  a second in which it waited for the margin is no speed sample); the file is new, unlinked at once and gone at the
  end, also after Ctrl+C, a crash or the window's Stop (the command line has no Stop); direct I/O required (no buffered
  fallback); on btrfs a NOCOW flag that does not stick refuses the run; RAM, network, FUSE and read-only folders
  refused, USB only when allowed, a warning for hard disks and one for USB drives (both for a USB hard disk); always
  asks first (No is the default).
- **Under tests** (`SRS_TESTING` or `SRS_TEST_BENCH_AUTO` set) the test refuses (`test mode: a full SLC run is not allowed
  here`) unless a test hook is active: a made-up speed trace (`SRS_TEST_SLC_TRACE`, writes nothing) or a real write of
  at most 256 MiB (`SRS_TEST_SLC_MAX_MB`). The hooks work only with `SRS_TESTING=1`.
- **Result file** `~/.cache/srs/bench-storage-slc.txt` (the speed test's result is kept), shown in the Storage Benchmark
  item after the speed result. **Benchmark History** test `storage-slc`: settings `drive=... fs=... full=N% max=NGB`
  (`devices=N`, `test-trace`), result `cache N GB, A -> B MB/s` (with `, slowdown seen only N s` for a drop seen only at the end) or `no drop in N GB, best A MB/s, end B MB/s` (fewer than 5 whole seconds: `no drop in N GB, A MB/s`), then ` ERROR`,
  ` LOW SPACE` or ` STOPPED` when the run ended that way (` STOPPED` only from the window's Stop), followed by the
  drive memory part (`, DRAM ...`, below).
- Glossary: SLC cache (dynamic SLC), NOCOW (chattr +C), Write amplification / SSD wear.

### Changed

- The SLC plan refuses a size or free space it could not read (NaN, negative, zero) and a NaN limit; the HMPRE value
  from `nvme id-ctrl` is read as a plain decimal number (a leading zero is not octal, anything after it refuses).

### Added (Drive memory: DRAM or DRAM-less)

- **Drive memory (DRAM)** line in the SLC cache size test's report and in its question: for an NVMe drive, "doesn't use
  system memory as a cache (HMB); likely has its own DRAM (HMPRE = 0)" (the author's wording, 2026-12-14) or "DRAM-less: borrows N MiB of the PC's RAM" (HMB size = HMPRE x 4 KiB). It is read only from
  the srs-root cache: the HMPRE line of `nvme-idctrl-<disk>.txt` (or `nvme-idctrl-<controller>.txt`), else the kernel
  log's "allocated N MiB host memory buffer" line in `dmesg.txt`, else "unknown (needs root ...)" (a cache from before
  4.2: run Run as root once more). A drive that is not NVMe: "not checked". One line per drive when the file system
  spans two or more. The history result ends with `, DRAM likely`, `, DRAM no (HMB N MiB)`, `, DRAM unknown` or
  `, DRAM not checked` (after ` ERROR` / ` LOW SPACE` / ` STOPPED`).
- **srs-root** runs one more read-only command, `nvme id-ctrl /dev/<disk>`, next to `nvme smart-log`, and saves
  `nvme-idctrl-<disk>.txt`. The file holds the drive's serial number: SRS reads only the `hmpre` line and never shows or
  saves the file's text. Tests: the report, the question and the history on a made-up cache, no serial number in any
  output, and a check that srs-root.sh runs only `nvme id-ctrl` and `nvme smart-log`.
- Glossary: DRAM-less SSD / HMB / HMPRE.

### Added (the Storage window's Test choice)

- **Test** on the Storage Benchmark page (at the start of the second row): **Read / write speed** (the default) or
  **SLC cache size (one long write)**. With SLC cache size chosen, Test file, Seconds per test and Standard / Light grey
  out, and the page shows the last result of the chosen test. Run asks first with the same question as the command line
  (a warning, No is the default); a folder or drive that cannot be tested gives "Not started: <reason>" in the status
  line. The folder is remembered as for the speed test.
- **Stop** works for the SLC test in the window (the command line still has none): the run ends in a moment, the
  status says "Stopped - the result so far is shown", the report says "Stopped because: you pressed Stop", the history
  line is marked ` STOPPED` (then the `, DRAM ...` part), and the unnamed file's space comes back at once. Closing
  the Storage tab, switching tabs or quitting SRS mid-run first asks "Keep running" (the default) or "Stop it"; Stop it
  stops the run the same way (when quitting, the space comes back but the result may not be saved).
  The other endings: "Finished", "Finished with an error: <why>" (the result so far is shown), "Not started: <why>".
- The SLC result has its own file and history test (`bench-storage-slc.txt`, `storage-slc`); an SLC run never touches
  the speed test's result. Test: `make test-slc-gui` (tests/slc-gui-test.sh, under Xvfb, made-up speed traces only:
  a finished run, Stop, the speed result kept, the refusal under tests without a test hook, and that the Storage page's
  test autorun does nothing without both `SRS_TESTING=1` and `SRS_TEST_STORAGE_MODE=slc`).

### The real-drive runs (the author, 2026-12-14 and 2026-12-15)

Three NVMe drives of the author's PC, all btrfs, 80 to 86 % full, each run with the author's OK; no file was left behind.

| Drive | Fill | Build | Result |
|---|---|---|---|
| ADATA XPG GAMMIX S70 Blade 2 TB (own DRAM) | 84 % | 0.1 | drop found: about 15.8 GB at 2,256 MB/s, then 635 MB/s; stopped after 15 s below the line |
| same, two minutes later | 84 % | 0.2 (final margin) | drop found: about 27.8 GB at 1,544 MB/s, then 671 MB/s; a 5 s dip at 22.7 GB rightly not taken for the drop |
| PNY CS2340 500 GB | 80 % | 0.1 | DRAM-less, HMB 40 MiB (HMPRE 10240 x 4 KiB, through srs-root); no drop in 45.4 GB, about 3.2 GB/s |
| Samsung 980 PRO 1 TB (own DRAM) | 86 % | 0.1 | no drop in 36.8 GB, 2.1 to 2.3 GB/s |

The 0.1 runs still had the 10 % margin, which ended the PNY and Samsung runs early (the author's note F1 set 5 %, 20 to 50 GB). The
second ADATA run came while the drive was still moving the first run's data out of its cache, hence the larger and
uneven result: the cache is dynamic. Not seen on a real drive: a drop only at the end of a run and "Speed at the end".
