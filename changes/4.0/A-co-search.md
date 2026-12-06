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
