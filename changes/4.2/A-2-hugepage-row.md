OS Latency (4.2): the "Page fault, 2 MiB huge page" row explains itself - settings, free memory, free 2 MiB blocks and what Linux counted.

### Added

- **Four context lines under the table** (when transparent huge pages are on and the row ran): "Huge pages (2 MiB row)" with the
  `enabled` and `defrag` modes, "Free memory at the row's start" with MemFree and MemAvailable in MB (MemAvailable also
  counts file cache Linux can drop), "Free 2 MiB blocks then" counted from `/proc/buddyinfo` (order 9 and above), and
  "Huge-page faults in the row" with how much `thp_fault_alloc` and `thp_fault_fallback` in `/proc/vmstat` grew (the whole PC).
  A value that cannot be read says "not readable".
- **One explaining sentence** when fewer than a quarter of the pages were huge, for example "Few 2 MiB blocks were truly free
  (6 MB; the rest is file cache)", with what the `defrag` setting means for a program that asks for huge pages. A low count is
  never called a fault.
- **A Hint line** when the row's worst time is 2 ms or more and `defrag` makes programs wait: Linux was making a 2 MiB block
  free first; `defrag=defer` removes the wait. SRS only reads the setting.
- **Benchmark History:** the OS Latency line gains `2M fault <median> (<got>/<tried> huge)` after `4K fault`.
- Glossary: Buddy allocator / buddyinfo, Compaction, MemAvailable vs MemFree, THP defrag.

### Changed

- The "Transparent huge pages" line now reads `enabled` through the same reader as the new lines (no visible change).
