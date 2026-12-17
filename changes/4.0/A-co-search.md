### Added

- **CO Search (4.0): a per-core Curve Optimizer search** that writes the CO. In the window, the **CO Search (4.0)** tab on
  Benchmarks & Stress, right after the Core Cycler (item `co-search`, which counts: 563 items); on the command line,
  `sysreport-search co-search` (`agree`, `status`, `--check-write CORE`, `--cores`, `--floor`, `--resume`, `--start-over`,
  `--skip-late-wait`, `--ignore-smu-tool`, `--accept-current-co`, `--yes`). It finds, core by core, how far each core's CO
  can go down and still pass the Core Cycler's checked loads (one thread of the core, its sibling idle) and gives one value
  per core to type into the BIOS. Each core's BIOS value first (Standard), then a coarse pass of 2 at a time (Quick), the
  first failure refined with a step of 1, a back-off of 2 counts that never goes above the core's BIOS value (Standard),
  then all found values together, and a wait for late machine-check errors. About 6 h 24 min for 8 cores from BIOS values of -10 to the default lowest CO of -30 (the start dialog shows the estimate for your PC).
- **One write, through srs-burnerd.** SRS sets one core's CO with RSMU 0x06 on Zen 4 desktop Raphael (one CCD, all 8 cores),
  each set read back on every core; every other CPU is read only. SRS's CO path writes only 0xD5 / 0x06 and never the all-core
  message, MP1 or HSMP. The window and the command line never write the SMU themselves.
- **A CPU agreement** (version 1) accepted twice: by you (type I ACCEPT; `co-search agree` or the tab) and by
  the administrator for the service (`srs-burnerd --setup --accept-cpu-agreement=V`), in `cpu.conf`, never in the older
  files. `--set-limit cpu-co-floor=N` sets the lowest CO the service writes (default -30).
- **Warn, don't refuse:** another SMU program (the service names it), a CPU that still holds the last session's test values
  after a kexec, and another benchmark each come back as a question; a search that carried on is never green. Your choice on an
  SMU program covers only the programs that were named to you: one that starts after you answered is asked about again, with
  nothing written (the session that began is ended at once).
- **Crash, Stop and Resume.** A record is written before every change; a crash is charged to the value being written or
  tested, never to a deeper one; **Resume** goes on; a **safety stop** (command line exit code 3) is not resumed. The tab
  shows a red "Check the CO values" line in every window of the same boot when the start values could not be confirmed
  back, and a window closed with a search going waits until they are.
- **The load gate** (`load_gate.c`): one rule for which SRS loads may run together. The CO Search, the Core Cycler and the
  SRS Burner searches use it now; the other 4.0 chains wire theirs later.
- Documentation: User Guide 9.25 (CO Search, no other section renumbered), Section Reference entry, CLI reference
  (`co-search`, exit-code table), glossary (back-off, Curve Optimizer search, Quick / Standard set, SMU tool, start values),
  man pages (`sysreport-search`, `srs-gui`, `srs-burnerd`), README, CREDITS; `sysreport-search --help` now lists `co-search`.

The pieces, in the order they were built:

**The CPU agreement, `cpu.conf` and the service's set-up options.**

- **`srs-burnerd` has a CPU agreement of its own** (version 1): `srs-burnerd --cpu-agreement`
  prints it, `--cpu-agreement-version` prints its version, `pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=V` accepts it for
  the service. It is written into a new file, `/etc/srs-burner/cpu.conf`, and **never into `srs-burnerd.conf` or `limits.conf`**,
  so going back to SRS 3.2.0 keeps those two files trusted. Given alone it runs the normal set-up and switches nothing off.
- **The CPU floor**: `--set-limit cpu-co-floor=N` (-50 .. 0, default -30; below -30 needs `--i-accept-the-risk` and the strong
  warning, like the GPU floor) is kept in `cpu.conf`, and `--limits` lists it. The GPU window's Limits dialog still has its three rows.
- **`--remove`** takes the CPU agreement out of `cpu.conf`, keeps the floor and every other line there, warns when a CPU session
  was open and drops its records. The Arch, Debian and RPM removal steps do the same without the program (and name `cpu.conf` among what stays).
- `cpu.conf` is trusted only under the same checks as `limits.conf`; its writer keeps every line it does not own byte for byte
  (the CPU limits' `cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max` included).
- Tests: `t_cpu_conf_*`, `t_settings_unchanged`, `t_conf_put`, `t_floor_warning`, a fuzz target and six `a-cpu-conf-*` seeds, and the
  cpu.conf section of `tests/burnerd-test.sh`.

**Srs-burnerd's CPU CO session.**

- **Four new service requests** - `cpu_co_session_begin`, `cpu_co_set`, `cpu_co_heartbeat`, `cpu_co_session_end` - hold one CPU
  CO session at a time, separate from the GPU's tuning session. The client names only "Core N" and a value; the service builds
  the message and the core's mask itself.
- **Every write is read back on every core** and compared as a whole; a mismatch, an unreliable read-back or a set error ends
  the session and puts the start values back at once, and the answer says truthfully whether they are back. Core 0 expected at
  0 and read as 0 is "not confirmed" (an unanswered read gives 0 too). The record `cpu-co-session` is written before every SMU
  write; nothing is sent without it.
- **The service names other SMU programs itself** (ZenTune, ZenSMU, RyzenAdj, ...) at begin and at each set; the user may carry
  on. It also waits up to 5 s for ZenSMU's and linux-ryzen-undervolt's own lock files before a write, then refuses naming the tool.
- A positive CO is never written, nor any value to a core whose start value is positive; outside the floor .. 0 only a core's
  own start value is allowed. The request's `co_floor` can only make `cpu.conf`'s floor stricter.
- A CPU change never notes "tuned": a CPU crash does not skip the GPU's start-up profile.
- After a return that could not be confirmed, no new CPU session begins until the PC restarts (`cpu-return-failed`), and the
  kept record is never overwritten. Another tool's lock counts only as a plain file owned by root, is never opened in a way that
  can hang, and the return waits at most 3 s for it - and only when root holds it or the holder cannot be identified for certain (a holder positively identified as an unprivileged process never blocks the return of the start values); `status` answers at once even while a return runs.
- `cpu.conf`: an administrator's comment-only file is no longer removed, `--setup` checks it before writing anything (never half
  applied), and two writers lock the settings folder.
- Tests: `tests/burnerd-co-write-test.sh` (run from `tests/burnerd-write-test.sh`, with goldens in `tests/burnerd_cpu_golden`),
  `t_parse_cpu_methods`, `t_bcp_record_ok`, `t_dispatch_ext`, seven `a-cpu-*` fuzz seeds and a record seed.

**The watchdog, restarts, the earlier boot, status and protocol 1.7.**

- **The start values go back without the window.** When the client of a CPU CO session sends no heartbeat for 20 s (the window
  crashed, was killed or hangs), srs-burnerd's own thread puts the start values back at once - no request from anyone is
  needed - and says the outcome in `status` (`cpu.last_return`) and the log.
- **A return that failed is tried again** every 30 s for 10 minutes (another tool held its SMU lock, the SMU was busy). While it
  is due, the session shows as `returning`, and a new session cannot begin (`cpu-return-failed`); once a retry succeeds, a new
  session may begin again in the same boot. After 10 minutes it is given up loudly: restart the PC to get the BIOS values back.
- **A restart of the service in the same boot** (a package update, socket activation) brings the session back from its record:
  its client has the heartbeat time to answer, else the start values go back. A session whose return had failed is tried again
  at once. A stop (SIGTERM) waits for a request at work, then refuses CPU requests; the record stays and nothing is written.
- **The PC went down while SRS had changed a CO**: the record of that earlier boot is kept as `cpu-co-prev` and shown in
  `status` as `earlier_boot` (core, value, phase, start values, time). Nothing is written at the start; SRS checks at the next
  begin that the values are back (a kexec gives a new boot without resetting the CPU): while a core still reads the last session's
  test value, a new session begins only when the user chooses to keep the current values (`accept_current`; the window and the
  command line ask). That choice by the record's owner (or root) clears the evidence; another user's choice keeps it. The evidence
  is written to the log in full first. A damaged earlier record counts as "cannot check" and needs the same choice. Before, a session could not begin again even after a real reboot.
  A record that cannot be trusted is never used as a session (an earlier boot's is moved aside to `cpu-co-bad`; `--remove`
  drops it with the other two).
- **Protocol 1.7** (`cpu-co-tune-v1`): `status` has a `"cpu"` block with the CPU agreement, the floor, whether this CPU may be
  written (checked without any SMU command) and why not, the session, the last return and the earlier boot.
- Every return runs off the service's main loop, so systemd's watchdog is fed all through it, and no try of a return begins
  more than 6 s after it began. The check of who holds another tool's lock reads `/proc/locks` within 300 ms and believes at
  most 4 MB of it (was: no time limit, 64 MB and a copy); past either, the lock counts and nothing is written.
- `co-unreadable` is told apart from `cpu-read-only` by a typed reason, no longer by the words of the message.
- Tests: `tests/burnerd-co-write-test.sh` (gui-dies, heartbeat-keeps, return-fails, cpu-session-returning, the retry,
  restart-same-boot, not-yours and root's exemption, sigterm, restart-new-boot, earlier-boot-writing / -cleared, an untrusted
  record, status-1.7, unknown-method-list, the watchdog ping during a return, a stalled and an oversized `/proc/locks`, the CPU writes'
  hooks with the stub), `cs_write_gate_r` / `cs_write_static` in `cpu_smu_unit`, the SRS-only methods in
  `tests/burnerd-conformance.py`, `hold-cpu` in `tests/burnerd-client.py`, a `cpu17` mode in `tests/fake-srs-burnerd.py`, twelve
  more `a-cpu-*` fuzz seeds.

**The window's and command line's side, `cpu_tune.c`.**

- **One door to the service.** The CO Search window and `co-search` reach the CPU session only through `cpu_tune.c`: fixed request
  texts (only "Core N" and a value, never a message ID or a core mask), sent through the one socket function of the GPU client.
  It never writes the SMU itself, not even when SRS runs as root. In a test it uses only a made-up root and a test socket.
- **Warn, don't refuse.** Another SMU program running or starting, a CPU that still holds the last session's test values after a
  restart that did not reset it, and a damaged earlier record each come back as a question the window or the command line can
  put to the user (Continue / Cancel), never as a silent refusal. Continue sends `ignore_smu_tool` or `accept_current`.
- **Never cleaner than reality.** An answer that cannot be read, no answer at all, and a refusal the client does not know are
  shown as such. After "the start values are not back" the client reads `status` `last_return` for the same session before it
  says "restart the PC" for good (the service keeps trying for 10 minutes). `saved: false` (the service's state was not saved)
  and core 0's "not confirmed" are carried to the screen. A heartbeat that meets a busy or stopping service is retried; the
  session is given up only after 20 s with no answer that says it lives, and even then it can still be ended or checked (a new
  begin is refused while the service still holds it).
- **Older services.** A 3.2 service answers the new requests "unknown method"; the client says: "the SRS GPU service running is
  an older one that cannot change CO; it is replaced at its next start".
- **SMU tools.** The scan lists programs running now and the SMU appliers enabled at boot (links under `etc/systemd/system/*.wants`
  named zensmu, zentune, ryzenadj, ryzen-stabilizator; read-only): a boot-time applier means the "BIOS value" read now may be that
  tool's. The user's CPU agreement is kept in SRSDEF.ini ("CPU Tuning Agreement").
- Tests: `tests/cpu-tune-test.sh` with `tests/cpu_tune_harness.c` (run from `make test-co-search`).

**The runner, `co_run.c`.**

- **The search loop.** One controller thread follows the decisions of `co_search.c`: for each step it writes the values through
  srs-burnerd's CPU session (`cpu_tune.c`), only the core under test away from its BIOS value; the core whose turn just ended is
  put back as its own step before the next core is touched; in the final run every found value stays applied (no write between
  turns). Each step runs every checked load the CPU can run on one thread of the core (its sibling idle), Quick or Standard.
- **The record before every write.** The search record (`co-search-run.json`) is written and synced before each write request
  (naming the core and the value being written) and before each test. A record that cannot be written ends the search with the
  start values back.
- **Nothing believed that cannot be checked.** Every core's CO is read before and after each test: a value that changed (another
  SMU program, a sleep) or a read that fails stops the search (a safety stop, the start values back, never resumed). A safety stop
  of the service, a write with no answer and a write SRS should never ask for stop it the same way. A machine-check error on the
  core under test fails its step; one on another searched core sends that core back (its last value + 2, never above its BIOS
  value); errors on shared parts or on cores not searched make the result less certain (never green).
- **Warn, don't refuse.** A question at the session's begin (another SMU program, a CPU that still holds the last test values)
  goes back to the window or the command line; the runner never answers it. A program that starts during the search stops it
  with the start values back; the search can be resumed once the user has decided.
- **The heartbeat follows progress.** It beats every 5 s only while the search made progress in the last 15 s: a search stuck in
  a write or a test stops beating, and the service puts the start values back by itself within 35 s.
- **One load at a time, both ways.** The search starts only through the load gate (`lg_blocked`): not beside Stress & Burnin or
  a GPU test of the same window, an SRS Burner search, a Core Cycler run, Memory Test or a CPU check. The Core Cycler and the SRS
  Burner searches (the command line's check, the search page's Start, Quick tune's Test / Find, and the search itself under its
  lock) now refuse while a CO search, Memory Test or a CPU check runs; the Core Cycler's Start tooltip says why. Their 3.2
  sentences are kept.
- **Known limit (R-m).** Stress & Burnin, the benchmarks and GPU Compute started in ANOTHER SRS window are refused during a CO
  search only once their own start paths use the load gate (with the Memory Test). Until then the gate sees Stress & Burnin and GPU tests of
  the SAME window only, and another window's benchmark only through its `bench.lock` (the window and the command line ask first).
- Tests: the runner's part of `tests/co_search_unit.c` (`dist/test/co-run-unit`, whole searches against srs-burnerd's test build
  on the made-up SMU), `t_cc_co_search_gate` in `tests/cycler_unit.c`, and the CO-search and Memory-Test lock cases in
  `tests/core-cycler-cli-test.sh` and `tests/core-cycler-gui-test.sh`.

**The search record, the crash charge and Resume.**

- **The record is bound to its owner.** `co-search-run.json` (mode 0600, written as a new file and renamed, never through a link)
  names this boot (boot_id, btime), this PC (machine-id) and this user. A record that cannot be used - unreadable, a symbolic link,
  another user's or another PC's, damaged JSON, a search state that does not check out, a step in flight naming a core that is
  not one of the search's - is refused with the reason. It is never read as "no record", and never as a crash of a core.
- **What a record says.** Finished; stopped (Stop, or a refusal that passes: resumable); a safety stop (not resumed: look at the
  cause, then Start over - also when the PC went down while a safety stop was putting the values back); going in this or another
  window (not a crash); the PC went down (another boot); SRS went down without Stop (the same boot); or SRS cannot tell.
- **The crash charge never records a value deeper than one that may have crashed.** When the PC went down while a value was being
  written and SRS cannot be sure it reached the core (the service's own record says "writing", or there is none), the crash
  counts against the less negative of the value before and the value being written. When the service's record says the write
  was applied, it counts against that value; when the service's last write was another one, the request never reached the core and
  the value before counts. A crash during a test counts against the value tested; during the final run the core whose turn it was
  is raised by 2 (never above its BIOS value); while a core went back to its start value its last tested value is backed off 2.
  A crash with no core under test (the wait for late errors, the end) is not tied to a core: the result can never be green.
  When every core had its new value (the final run, the wait for late errors) Resume repeats the final run, and a second such
  crash ends the search "not confirmed" (orange, the command line's exit 1); during the per-core part the cut step is tested
  again. A crash that changes nothing (the value on the core had already failed) still counts: never green. A crash while the
  final run writes the found values one by one is never blamed on the core being written: it is not tied to a core. A crash with
  a core at its BIOS value (its first step not yet on it, or right after its BIOS check) keeps that core at its BIOS value and
  makes the result orange: "a crash happened that could not be tied to a core value". So does a crash between steps (right after a
  verdict) and one whose new value had not reached the core: the value on the core is charged, and the result is never green.
- **A record cut short is never shown as a result.** A crash or an SRS stop read back from the record is shown "not finished -
  the search was cut short", never "every searched core has a found value".
- **Resume.** After the PC restarted it charges the crash, then goes on; if the BIOS values changed meanwhile it warns ("CO
  changed since the search began: core 1 -10 -> -15"), finished cores keep their results and cores still to test start from the
  new value. After SRS itself went down (the same boot) it first waits up to 30 s for the service to confirm the start values
  back and reads every core: anything else refuses ("restart the PC to get the BIOS values back, then Resume") - a session never
  begins over values that may be the search's own. That step is tested again; a second time on the same step charges it. After a
  Stop the step cut short is tested again; if the PC went down before SRS put the start values back, a note says so (no charge).
  A stop because another SMU program started asks the user again at Resume (Continue, or close it). When the service asks whether
  to keep the values the CPU still holds (after a kexec, or when its record of the last session was damaged), Resume asks the
  same Continue / Cancel question as Start; the answer is used once, only for that record and only if the service asks exactly the
  same question again (any other question, another record, or a Resume refused in between asks again). Resume takes the run lock before it reads the record. Start
  over sets the record aside (`co-search-run.cleared.json`; an earlier one is kept as `co-search-run.cleared-DATE-TIME.json`) rather than deleting it. A Start re-reads the record under the run lock, so a search another window stopped is never written over unseen.
- **For the CPU limits and boost:** one function builds the CO search's sentence about an earlier boot, with a hook for their words
  after the CO words.
- Tests: `t_charge_*`, `t_crash_*`, `t_resume_*`, `t_record_*`, `t_unsure_rules`, `t_no_resume_after_safety` and the earlier-boot
  hook tests in `tests/co_search_unit.c` (`dist/test/co-run-unit`): a crash of the PC is the 3.2 recipe (the search's process ends
  at the named step, the service is killed, the record and the service get another boot id, the made-up SMU its BIOS values).

### Changed

- The Core Cycler's and SRS Burner's searches refuse while a CO search, Memory Test or a CPU check runs (their 3.2 sentences
  are kept); the Core Cycler's Start tooltip says why.
- The Core Cycler's single-core test step and the run-record helpers moved out of `cycler.c` into `core_test.c` and
  `run_record.c`, unchanged, so the CO search and Memory Test share them.
- The agreement dialog of GPU tuning is now shared (`agree_dialog.c`); its texts and the `unlock:` test-log lines are
  unchanged.
- `srs-burnerd` protocol 1.7 (`cpu-co-tune-v1`; a client checks 1.7 or later and the capability words); `status` has a `cpu`
  block. A 3.2 service answers the new requests "unknown method" and the window says so.
- Statements that said SRS never changes a CPU setting or that 3.2 has no CO write are now true of the Core Cycler only; the
  docs say where the CO Search writes. `srs-burnerd.service` header comments are general (comment lines only; no directive
  changed).
- Item count 563 (was 562).

### Fixed

The 3.2.1 list (D1-D6), small fixes from the 3.2.0 release check, first on this branch:

- **Core Cycler: "SRS could not tell whether the PC restarted"** (a record with no core running, then Resume) now counts
  as a run cut short without Stop, as the code comment always said, not as "the PC went down". The pass stays orange.
- **Core Cycler: a long reason on the CO line is no longer cut off.** The CO line, the note that the CO changed and the
  "At Resume" line keep up to 300 / 300 / 320 characters (they had 200 / 240 / 220, with 11 characters to spare for the
  restart hint).
- **`sysreport-search cycle`** says why the CO could not be read once (on the CO line), not twice.
- Documentation: the three lists of what makes a pass less certain (section reference, CLI reference, man page) now also
  name a skipped core, a Resume after a crash or a stop, and Stop; the user guide's command-line paragraph says that a
  signal `cycle` was started with ignored stays ignored (`nohup`).
- Tests: the SIGHUP-ignored test now proves the run was still going after the signal and then ended BY SIGTERM (exit 130,
  record stopped), so a run that finished first fails it; the Core Cycler shell tests use `tests/dflsig LIST cmd...`
  instead of GNU `env --default-signal`. New unit cases `t_cc_unsure_no_core` and `t_cc_co_line_long`.

### Known limits

- **One PC tested.** The CO read and a first CO write (one core, one step toward 0 and back) were checked on one real PC (see
  Checked on real hardware), and so was a short search on that one core; a full 8-core search has not yet run on real
  hardware. It is one machine with one kind of processor.
- **Dragon Range (laptop Ryzen) is read only** (the author's answer Q8), and so is a two-CCD CPU.
- **A Raphael with fewer than 8 cores in its CCD** (Ryzen 5 7600X / 7600 / 7500F) is read only (V1): which physical slot is
  which core is not verified.
- **A positive CO has never been seen** on real hardware (Fable N5); a positive BIOS CO is not searched (the author's answer Q6).
- **The shared buffer works both ways** (Fable N4): the ryzen_smu driver has one command buffer and no lock between programs,
  so SRS can overwrite another program's command as well as the other way round.
- **V6: a busy SMU mailbox can hang the ryzen_smu driver.** Its timeout returns are dead code, and a program that drives the
  mailbox over `smn`, such as RyzenAdj, bypasses the driver's lock. The other command is then overwritten, and the next one
  can wait for billions of polls with every SMU user blocked. Stop other SMU tools before a search; the warning names the
  program it found.
- **V3: no `smn` in 4.0**, so SRS cannot read the SMU's reply register: on core 0 a value of 0 cannot be confirmed (an
  unanswered read gives the same 0). **The author's ruling 2026-12-07: core-0-at-0 = not confirmed back.** A search that writes core 0 and puts
  it back to 0 ends red ("Check the CO values", also in other windows of the same boot), the command line exits 3 and the report says
  that Core 0 can't be confirmed (check it in the BIOS, or reboot). Such a search can never end green. The service says it too: an added
  field `core0_unconfirmed` in `status` `cpu.last_return` (protocol minor 7 unchanged), true only when the session moved Core 0 (a set that
  timed out or got no answer counts), Core 0 started at 0 and the return read is ambiguous. `co-search status`, the "Search record" line and
  the window (even with no record) read it. The removal steps of the Arch, Debian and RPM packages name each CPU session record they
  remove and keep a cpu.conf that still holds comments.
- **The search time:** about 6 h 24 min for 8 cores from BIOS values of -10 to the default lowest CO of -30 (about 4 h 30 min from -25); early failures shorten it, repeats add to it.
- **Suspend during a search** was not tested; do not suspend the PC.
- **R-m:** Stress & Burnin, the benchmarks and GPU Compute started in another SRS window are held back only by `bench.lock`
  (SRS asks first). Closed with the Memory Test, in the same release: they now refuse to start beside a CO search in any SRS window.
- Not built: the "Problems and errors" page does not yet have a CO line for an earlier boot's record (IR-7); the tab and the
  command line show it themselves.

### Credits

- **ZenStates-Core** by Ivan Rusanov (GPL-3.0) and **ZenSMU** by Braulio Oliveira (MIT): the public facts of the per-core CO
  set message (RSMU 0x06), its argument and the read-back rule; **RyzenAdj** by FlyGoat and contributors (LGPL-3.0) and the
  **Universal x86 Tuning Utility** by JamesCJ60 (GPL-3.0) as corroboration; **ryzen_smu** for the driver's
  behaviour (its licence is in CREDITS.md). Facts only, no code copied; the ZenSMU MIT notice is in CREDITS.md, once.
- **CoreCycler** by sp00n: the idea of testing one core at a time, which the search's test uses.

### Checked on real hardware

- The CO **read** (3.2) was checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD): it read -25 while -25 was applied and -10
  after the BIOS was set to -10.
- The CO **write** was checked on the same Ryzen 7 7800X3D on 2026-12-08 (`sysreport-search co-search --check-write 7`): with
  the BIOS at -25 / -26 / -27 / -27 / -26 / -25 / -25 / -25, core 7 went from -25 to -24 and back to -25, every core was read
  before, between and after, only core 7 changed (raw `0xFFFFFFE7` -> `0xFFFFFFE8` -> `0xFFFFFFE7`), every core read its start
  value at the end and no machine-check error was logged.
- A short **search** on the same PC on 2026-12-08 (`sysreport-search co-search --cores 7 --floor -28`, the author watching, 27
  minutes with the wait for late errors): core 7 passed -25 (Standard), -27 and -28 (Quick) and -28 again (Standard), so it was
  found at -28, the floor it was given; 0 machine-check errors; every core read its start value at the end. A full 8-core
  search has not yet run on real hardware.
