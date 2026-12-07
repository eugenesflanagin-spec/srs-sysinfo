Task 6 of the CO search (4.0 chain A): the CPU agreement, `cpu.conf` and the service's set-up options.

- **`srs-burnerd` has a CPU agreement of its own** (a DRAFT text until the owner approves it): `srs-burnerd --cpu-agreement`
  prints it, `--cpu-agreement-version` prints its version, `pkexec srs-burnerd --setup --accept-cpu-agreement=V` accepts it for
  the service. It is written into a new file, `/etc/srs-burner/cpu.conf`, and **never into `srs-burnerd.conf` or `limits.conf`**,
  so going back to SRS 3.2.0 keeps those two files trusted. Given alone it runs the normal set-up and switches nothing off.
- **The CPU floor**: `--set-limit cpu-co-floor=N` (-50 .. 0, default -30; below -30 needs `--i-accept-the-risk` and the strong
  warning, like the GPU floor) is kept in `cpu.conf`, and `--limits` lists it. The GPU window's Limits dialog still has its three rows.
- **`--remove`** takes the CPU agreement out of `cpu.conf`, keeps the floor and every other line there, warns when a CPU session
  was open and drops its records.
- `cpu.conf` is trusted only under the same checks as `limits.conf`; its writer keeps every line it does not own byte for byte
  (chain D's `cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max` included).
- Tests: `t_cpu_conf_*`, `t_settings_unchanged`, `t_conf_put`, `t_floor_warning`, a fuzz target and six `a-cpu-conf-*` seeds, and the
  cpu.conf section of `tests/burnerd-test.sh`.

Task 7 of the CO search (4.0 chain A): srs-burnerd's CPU CO session.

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

Task 8 of the CO search (4.0 chain A): the watchdog, restarts, the earlier boot, status and protocol 1.7.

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
  record, status-1.7, unknown-method-list, the watchdog ping during a return, a stalled and an oversized `/proc/locks`, chain D's
  hooks with the stub), `cs_write_gate_r` / `cs_write_static` in `cpu_smu_unit`, the SRS-only methods in
  `tests/burnerd-conformance.py`, `hold-cpu` in `tests/burnerd-client.py`, a `cpu17` mode in `tests/fake-srs-burnerd.py`, twelve
  more `a-cpu-*` fuzz seeds.

Task 9 of the CO search (4.0 chain A): the window's and command line's side, `cpu_tune.c`.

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
