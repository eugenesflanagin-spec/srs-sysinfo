srs-burnerd's system call filter denies more calls, and the FIFREEZE risk of its one capability is written down (4.3 part E).

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.

### CHANGELOG (4.3.0)

- Changed: the GPU service's unit (`srs-burnerd.service`) now also denies `setns`, `unshare`, the three `io_uring` calls,
  `userfaultfd`, `process_vm_readv`, `process_vm_writev` and `name_to_handle_at` - calls the service never makes (checked
  in its source code, in its builds and by tracing its test build) but that a broken-into service holding `CAP_SYS_ADMIN`
  could misuse. `clone` and `clone3` stay (the service's threads); `listmount` and `statmount` are left out because
  systemd 255 and libseccomp 2.5 do not know them. `systemd-analyze security` still gives the unit 1.6.
  `tests/burnerd-unit-test.sh` checks the new line and that every call the unit names is known to the systemd it runs
  with. `man 8 srs-burnerd` and the User Guide now say plainly that `CAP_SYS_ADMIN` could let a broken-into service freeze
  a file system (FIFREEZE), why that is accepted and how the sandbox limits it.

### Docs to fold

- `docs/USER-GUIDE.md`, section **9.23 SRS Burner (GPU Tuning)**, paragraph *Who may ask.* (where the guide first says
  the service "runs as root with **one capability**"): replace "see *NVIDIA cards* and *What this costs* below for what it
  would allow if someone broke into the service." (the words wrap across two lines there) with:

  > see *NVIDIA cards* and *What this costs* below for what it would allow if someone broke into the service (since 4.3
  > that part also says why it could freeze a file system, and why that is accepted).

- `docs/USER-GUIDE.md`, the same section, part **NVIDIA cards (new in 3.0, untested).**, paragraph *What this costs.*
  (the full explanation of srs-burnerd and its one capability, `CAP_SYS_ADMIN`):
  1. In the sentence that lists "the unit's other rules", replace "loading modules and new namespaces)" (the words wrap
     across two lines there) with:

     > loading modules, new namespaces, and since 4.3 the io_uring, userfaultfd and cross-process memory calls)

  2. After the sentence that ends "so a drop-in left from a card you took out does no harm and adds nothing.", add this
     paragraph:

     > *Freezing a file system.* `CAP_SYS_ADMIN` would also let a broken-into service **freeze a file system**
     > (FIFREEZE): every write to it then waits until it is thawed, so programs that write to that disk stop
     > responding. That is a denial of service only - nothing is read or changed - and it is possible only after
     > someone has already taken over the service. It is accepted because the NVMe power-state read needs the
     > capability. The sandbox limits what else such an attacker could do: no mount calls, no new namespaces,
     > read-only system folders, only the device files the service reads, and (since 4.3) the namespace, io_uring,
     > userfaultfd and cross-process memory calls denied. It cannot block the freeze itself, because that request goes
     > through the same system call (`ioctl`) as the NVMe read; the service's own code never sends it. A restart of the
     > PC ends a freeze.
