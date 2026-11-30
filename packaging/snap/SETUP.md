# SRS in the Snap Store: one-time setup

## In plain words

- The recipe for the snap is `snap/snapcraft.yaml` (in the repository's top folder, where
  snapcraft looks for it).
- Every release run **builds** the snap (job `snap`) and keeps it as the run's `snap` artifact.
- The run **uploads** it to the Snap Store (job `snap-publish`) only when all of this is true: it
  is a version tag, the repository variable `SNAP_PUBLISH` is `true`, and **a person has approved
  the run** in the `snap-store` environment. Without the variable the job is skipped; nothing is
  uploaded. So nothing happens in the store until you have done steps 1 to 4 below.
- It uploads to the **edge** channel only (fixed in the workflow), never to stable by itself.
  Moving a revision to stable is one command you type when you have tried it (step 4). Since
  3.0.0 the snap's `grade` is `stable`, so the store takes it for every channel (the 3.0
  development builds before it had `devel`, which the store takes for edge and beta only).
- **Not tested yet.** The recipe was written and syntax-checked on a PC without snapcraft. The
  first real build is the workflow's. Run it once without a release (step 0) and expect to fix
  small things.

None of the steps below is done by a script or by the workflow. They need your own account.

## 0. Try the build first (no account needed)

```sh
gh workflow run release.yml --ref <branch>
gh run watch
```

Look at the job **snap**. If it is green, download the `snap` artifact from the run's page and
try it on an Ubuntu machine or VM:

```sh
sudo snap install --dangerous ./srs-sysinfo_<version>_amd64.snap  # --dangerous: not from the store
sudo snap connect srs-sysinfo:hardware-observe
sudo snap connect srs-sysinfo:system-observe
sudo snap connect srs-sysinfo:mount-observe
sudo snap connect srs-sysinfo:network-observe
srs-sysinfo                          # the window
srs-sysinfo.sysreport-search --version
snap connections srs-sysinfo         # which interfaces are connected
```

Things to check on that first try, because nobody has yet:

| Check | If it is wrong |
|---|---|
| The window opens, with the theme of the desktop | the `gnome` extension line in `snapcraft.yaml` |
| Overview says "Running inside a Snap sandbox", badge "Limited (sandbox)" | `runenv.c` (it looks for `SNAP`, `SNAP_NAME` and its own file inside `$SNAP`) |
| Processor, Memory, Sensors, USB & PCI pages are filled | the four `snap connect` lines above |
| Device names on the PCI page (not just numbers) | the `layout:` for `/usr/share/hwdata` |
| The distribution's name is the PC's, not "Ubuntu Core 24" | `sys_os_release()` in `sec_core.c` reads `/var/lib/snapd/hostfs/etc/os-release` |
| F1 opens the user guide | the guide is in the snap under `usr/share/doc/srs-sysinfo`; opening it goes through the desktop portal |
| Menu entry and icon appear | the `sed` on `srs-gui.desktop` at the end of `snapcraft.yaml` |
| The SRS Burner tab shows the card and says "out of reach inside the Snap sandbox"; nothing can be changed | `gtune_can_write()` in `gpu_tune.c`; `srs-burnerd` is not in the snap (`usr/lib/srs` removed) |

## 1. Make a Snapcraft account

The Snap Store uses **Ubuntu One** accounts. Create one at <https://login.ubuntu.com> (e-mail
address, password, and a second sign-in factor is a good idea), then sign in once at
<https://snapcraft.io/account> and accept the developer terms.

## 2. Reserve the name

On a machine with snapcraft (`sudo snap install snapcraft --classic`):

```sh
snapcraft login
snapcraft register srs-sysinfo
```

`srs-sysinfo` must be free. If it is taken, pick another name and change `name:` in
`snap/snapcraft.yaml`, the `Exec=srs-sysinfo` in its last lines, and the file name check in the
workflow's `snap` job.

## 3. Make a login for the workflow

```sh
snapcraft export-login --snaps srs-sysinfo --channels edge,beta,candidate -
```

`stable` is left out on purpose: the workflow's login then cannot release to stable even by
mistake. You promote to stable with your own login (step 4).

The `-` prints the login to the terminal instead of a file. It is a long block of text that lets
its holder **upload `srs-sysinfo` to the listed channels and nothing else**. Treat it
like a password. It expires after a year by default (add `--expires 2028-01-01` to choose a date);
when it has expired the `snap-publish` job fails with a login error and you repeat this step.

## 4. Give it to GitHub, behind an approval

The login goes into a GitHub **environment** named `snap-store`, not into the repository's plain
secrets. An environment can demand that a person presses "Approve" before a job that uses it
starts, and only that job can read its secrets.

In the browser, in the repository:

1. **Settings -> Environments -> New environment**, name `snap-store`.
2. Tick **Required reviewers** and add yourself. Save.
3. Optional: under **Deployment branches and tags** choose "Selected branches and tags" and add
   the tag rule `v*`, so only version tags can use the environment.
4. On the same page, **Environment secrets -> Add secret**: name `SNAPCRAFT_STORE_CREDENTIALS`,
   value the text from step 3 of this file.
5. **Settings -> Secrets and variables -> Actions -> Variables -> New repository variable**:
   name `SNAP_PUBLISH`, value `true`. This is the switch; delete it (or set it to anything else)
   to stop uploads again.

**Order matters: make the `snap-store` environment with its required reviewer (steps 1 and 2)
BEFORE you set `SNAP_PUBLISH` to `true` (step 5).** If a job names an environment that does not
exist, GitHub quietly creates it - with no reviewers - and the upload would then run without
anybody approving it. Check under **Settings -> Environments -> snap-store** that "Required
reviewers" lists you before you set the variable.

Or from a terminal, after the environment exists **with its required reviewer** (steps 1 to 3 need the browser or `gh api`):

```sh
gh secret set SNAPCRAFT_STORE_CREDENTIALS --env snap-store --repo eugenesflanagin-spec/srs-sysinfo
# paste the text from step 3, then Ctrl+D
gh variable set SNAP_PUBLISH --body true --repo eugenesflanagin-spec/srs-sysinfo
```

Do **not** also store the login as a plain repository secret: then the approval protects nothing.

What happens at the next `v*` tag: the run builds everything, creates the GitHub release, and the
`snap-publish` job waits with "Review pending". GitHub mails you; open the run, press **Review
deployments -> Approve**. The snap is uploaded and released to the **edge** channel. Nobody gets
it by `snap install srs-sysinfo` yet; try it yourself with `sudo snap install srs-sysinfo --edge`.
When it is good, promote that revision by hand:

```sh
snapcraft status srs-sysinfo                         # shows the revision number in edge
snapcraft release srs-sysinfo <revision> stable
```

The workflow releases to **edge** only; the channel is written into the workflow and no variable
changes it (an earlier draft had a `SNAP_CHANNEL` variable; it is gone). For promoting from the
terminal as above your own `snapcraft login` is used, not the workflow's login.

The first upload of a new snap is checked automatically by the store. Because SRS asks for
interfaces that are not connected automatically, the upload itself goes through, but see step 5.

## 5. Ask for the interfaces to connect by themselves

Four of SRS's interfaces are not connected automatically for a snap from the store:
`hardware-observe`, `system-observe`, `mount-observe`, `network-observe`. Until the store grants
that, every user has to type the four `snap connect` lines from step 0, and before that most
pages are empty.

Ask in the Snapcraft forum, category **store-requests**: <https://forum.snapcraft.io/c/store-requests>.
Write the request yourself; what the reviewers want to know:

- the snap's name and what the program is (a hardware information viewer that only reads inside
  the snap: its GPU tuning needs a root service the snap does not contain);
- which interfaces you ask auto-connection for, and for each one what SRS reads through it
  (the list with reasons is at the top of the `plugs` comment in `snap/snapcraft.yaml`);
- that SRS only reads through them;
- a link to the source: <https://github.com/eugenesflanagin-spec/srs-sysinfo>.

Reviewers vote; it usually takes some days. Requests for "observe" interfaces by hardware viewers
are common.

## What each interface is for

| Interface | Connects by itself | What SRS reads through it |
|---|---|---|
| `hardware-observe` | no | `/sys` and `/proc` hardware files, udev: processor, memory, PCI, USB, sensors, DMI |
| `system-observe` | no | `/proc` of the whole system: load, memory, the process list, the PC's os-release |
| `mount-observe` | no | mounted file systems and free space |
| `network-observe` | no | adapters, addresses, routes, link speed |
| `network` | yes | Network Benchmark and Update hardware lists, only when you start them |
| `home` | yes on desktops | saving reports, the Storage benchmark's folder (not hidden folders) |
| `opengl` | yes | `/dev/dri` and the graphics drivers: GPU pages, GPU Benchmark, GPU Burnin |
| `x11`, `wayland`, `desktop` | yes | the window, fonts, themes |

Interfaces that would show more and were left out to keep the request small (each needs its own
justification, some are rarely granted): `removable-media` (drives under `/media`, `/run/media`,
`/mnt`), `raw-usb` (the IR Blaster's dongles), `log-observe` (kernel log), `block-devices`
(SMART; very rarely granted), `process-control` (ending a process from the Performance tab).

## Strict or classic

The snap is **strict**: it reaches only what the interfaces allow.

| | strict (now) | classic |
|---|---|---|
| Sees the PC like a normal package | no | yes |
| Run as root (pkexec), SMART, SPD, DMI serials, MSRs | no | yes |
| System helper programs (`sensors`, `smartctl`, ...) | no | yes |
| Installs on every distribution with snapd | yes | not on Fedora Silverblue-style systems, and needs `--classic` |
| Store approval | automatic upload; interfaces by forum request | **manual review by the store team first**; classic is granted for tools that cannot work confined, and has to be argued for in the forum |

To switch you would change `confinement: classic`, drop the `gnome` extension (classic snaps
cannot use it the same way) and bundle GTK another way. That is a different recipe, not a
one-line change, and it needs the store's approval **before** the first upload works.

## What is limited inside the snap

Expected, not measured (no snap install has been tried yet): Run as root and everything behind it
(SMART drive health, memory SPD, DMI serial numbers, MSRs, ACPI tables, kernel log); Refresh root
data at boot and Start with the desktop; rows that call helper programs of the system; the
operating system pages that describe packages and services; files outside the home folder; the
GPU tests with ROCm / HIP, CUDA and OpenCL. SRS shows the list itself under
Processor > Hypervisor ("What is limited inside the Snap sandbox"), headed by a line that says
it has not been tested on a real snap install. Correct that list in `runenv.c` after step 0.

## Glossary

- **Snap** - Canonical's package format: one file with the program and what it needs.
- **Snap Store** - the catalog snaps are installed from (`snap install <name>`).
- **snapcraft** - the tool that builds snaps from `snapcraft.yaml` and uploads them.
- **Confinement** - how fenced-in a snap is: *strict* (only its interfaces) or *classic* (not fenced).
- **Interface / plug** - one named permission, for example `hardware-observe`. A plug is a snap's
  request for it; *connecting* it switches it on.
- **Auto-connection** - an interface that is switched on at install time without the user typing
  `snap connect`. For sensitive ones the store has to grant it per snap.
- **Channel** - a release track: *stable* (what `snap install` gives), *candidate*, *beta*, *edge*.
- **Ubuntu One** - the account used to sign in to the Snap Store.

---

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
