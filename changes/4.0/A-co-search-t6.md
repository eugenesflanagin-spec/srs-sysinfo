Task 6 of the CO search (4.0 chain A): the CPU agreement, `cpu.conf` and the service's set-up options.
(Joins `A-co-search.md` at the merge; a separate file here so two parallel tasks do not both create it.)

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
