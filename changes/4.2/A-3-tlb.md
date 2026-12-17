Memory Latency (4.2): every block is timed on 4 KiB pages and on 2 MiB pages, and a block larger than the L2 cache that still fits in L3 but is much slower on small pages is named "TLB-bound (page walks)".

### Added

- **A "2 MiB pages" column** next to the 4 KiB one: the same random-read walk on a buffer that asks Linux for 2 MiB pages
  (transparent huge pages), run after the 4 KiB pass with one buffer at a time, so no more memory is used at once than
  before (the buffer is rounded up to whole 2 MiB).
  "not run" when transparent huge pages are switched off (`enabled=never`), when the setting cannot be read, when SRS
  cannot get the memory for the pass, or for the blocks a Stop left out.
- **The "TLB-bound (page walks)" label** in the Level column, for example `L3, TLB-bound (page walks)`: the block is larger
  than the L2 cache and fits in L3 (the author's rule, 2026-12-14: blocks that fit in L1 or L2 get no label and just show both
  columns), is at least 1.3 times and at least 1 ns slower on 4 KiB pages than on 2 MiB pages, and at least 90 % of the 2 MiB
  pass's buffer really was on huge pages. A note under the table explains it: the extra time comes from the small pages
  (address look-ups the TLB cannot hold, and scattered pages that may not all fit in the cache at once), not a slow cache. A block in RAM is never labelled.
- **A note on the 2 MiB pass:** "2 MiB pages: H of B 2 MiB blocks of the X buffer were huge pages (AnonHugePages in
  /proc/self/smaps)", or why it did not run (SRS changes no setting); when smaps cannot be read it says so and no block
  is called TLB-bound. Under 90 % it says the 2 MiB column ran partly or
  wholly on 4 KiB pages too, and below a quarter it adds the likely reason in the same words as OS Latency, for example
  "Few 2 MiB blocks were truly free (0 MB; the rest is file cache)".
- **The graph** draws the 2 MiB pages as an orange line on the same scale as the blue 4 KiB line, with a legend.
- Glossary: TLB (translation lookaside buffer), Page walk, TLB-bound (page walks); Transparent huge pages now links to
  Memory Latency.

### Changed

- **The 4 KiB column is now always on 4 KiB pages** (SRS asks Linux not to use huge pages for it). Before 4.2 the one
  column could already use 2 MiB pages when transparent huge pages were set to `always`, so results on such a PC can
  differ from earlier runs: larger blocks can read higher in the 4 KiB column, and the old figures compare best with
  the new 2 MiB column.
- **The question before the run** says the walk runs twice, on 4 KiB and on 2 MiB pages, and gives about twice the time
  (about 6 seconds at the default 256 MB). The memory it names is the buffer, rounded up to whole 2 MiB.
- The column header "Latency" is now "4 KiB pages"; `sysreport-search latency --help` and the usage text name both page
  sizes.
