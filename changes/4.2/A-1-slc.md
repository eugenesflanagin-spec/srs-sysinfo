Storage (4.2): an SLC cache size test - one long write until the drive's speed drops, to show how much it writes at full speed today.

### Added

- **SLC cache size test** (`sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]`): one
  long new file, 1 MiB direct-I/O writes with 8 in flight, random data (a new seed each run, the file offset in every
  4 KiB piece) and NOCOW on btrfs, with the speed recorded every second. It stops once the speed has stayed below
  60 % of the cache speed for 15 s. The report shows **Today's cache size** (GB written before the drop, at the file
  system's fill level; or "no drop found in N GB written"), the speed in the cache and after it, how full the file
  system was, what was written, why it stopped, the drives under the folder when the file system spans two or more
  (models and kernel names only), the temperature (before and highest), a speed table and a note saying it is today's
  size, not a fixed figure. The window's choice for it follows in a later 4.2 change.
- **Safety rules:** keeps max(10 % of the file system, 20 GB) free; writes at most the free space minus that, 512 GB
  and `--slc-max-gb` (4-512); free space read again every second (it writes only up to the margin and stops below it;
  a second in which it waited for the margin is no speed sample); the file is new, unlinked at once and gone at the
  end, also after Ctrl+C or a crash (Stop comes with the window); direct I/O required (no buffered
  fallback); on btrfs a NOCOW flag that does not stick refuses the run; RAM, network, FUSE and read-only folders
  refused, USB only when allowed, a warning for hard disks; always asks first (No is the default).
- **Under tests** (`SRS_TESTING` or `SRS_TEST_BENCH_AUTO` set) the test refuses (`test mode: a full SLC run is not allowed
  here`) unless a test hook is active: a made-up speed trace (`SRS_TEST_SLC_TRACE`, writes nothing) or a real write of
  at most 256 MiB (`SRS_TEST_SLC_MAX_MB`). The hooks work only with `SRS_TESTING=1`.
- **Result file** `~/.cache/srs/bench-storage-slc.txt` (the speed test's result is kept), shown in the Storage Benchmark
  item after the speed result. **Benchmark History** test `storage-slc`: settings `drive=... fs=... full=N% max=NGB`
  (`devices=N`, `test-trace`), result `cache N GB, A -> B MB/s` or `no drop in N GB, A MB/s`, ending in ` ERROR` or
  ` LOW SPACE` (` STOPPED` comes with the window's Stop).
- Glossary: SLC cache (dynamic SLC), NOCOW (chattr +C), Write amplification / SSD wear.

### Changed

- The SLC plan refuses a size or free space it could not read (NaN, negative, zero) and a NaN limit; the HMPRE value
  from `nvme id-ctrl` is read as a plain decimal number (a leading zero is not octal, anything after it refuses).

### Added (Drive memory: DRAM or DRAM-less)

- **Drive memory (DRAM)** line in the SLC cache size test's report and in its question: for an NVMe drive, "has its own
  DRAM cache (HMPRE = 0)" or "DRAM-less: borrows N MiB of the PC's RAM" (HMB size = HMPRE x 4 KiB). It is read only from
  the srs-root cache: the HMPRE line of `nvme-idctrl-<disk>.txt` (or `nvme-idctrl-<controller>.txt`), else the kernel
  log's "allocated N MiB host memory buffer" line in `dmesg.txt`, else "unknown (needs root ...)" (a cache from before
  4.2: run Run as root once more). A drive that is not NVMe: "not checked". One line per drive when the file system
  spans two or more. The history result ends with `, DRAM yes`, `, DRAM no (HMB N MiB)`, `, DRAM unknown` or
  `, DRAM not checked` (after ` ERROR` / ` LOW SPACE` / ` STOPPED`).
- **srs-root** runs one more read-only command, `nvme id-ctrl /dev/<disk>`, next to `nvme smart-log`, and saves
  `nvme-idctrl-<disk>.txt`. The file holds the drive's serial number: SRS reads only the `hmpre` line and never shows or
  saves the file's text. Tests: the report, the question and the history on a made-up cache, no serial number in any
  output, and a check that srs-root.sh runs only `nvme id-ctrl` and `nvme smart-log`.
- Glossary: DRAM-less SSD / HMB / HMPRE.
