# SRS as a Flatpak, and what stands between it and Flathub

## In plain words

- **Set up, not run on GitHub yet:** every release run is meant to build
  `srs-sysinfo-<version>-x86_64.flatpak` and attach it to the GitHub release (the `flatpak` and
  `flatpak-release` jobs). Those jobs have never run on GitHub; `build-flatpak.sh` built the bundle
  once on the author's PC (2026-11-29) and `sysreport-search --version` ran in its sandbox. Anyone can
  install that one file with Flatpak. Nothing to submit.
- **Not done, and not automatic:** listing SRS on **Flathub**. Flathub is a separate catalog with
  its own review by people. Three things have to be settled by the author first, and the first one
  cannot be solved by a tool:
  1. **Flathub does not accept manifests written with AI help**, and it forbids AI-written
     submission texts. The manifest in this folder was written with AI help. So it may not be
     submitted as it is, and this file deliberately contains **no ready-made pull request text**.
  2. **The app id does not pass Flathub's check** (one error, explained below, with three ways out).
  3. **Flathub may say no to this kind of program** ("system utilities which are generally used
     on host will not be accepted"). Similar programs are on Flathub, so it is a risk, not a ban.

Nothing in this file is submitted by a workflow or a script.

## 1. What Flathub's rules say (read on 2026-11-24)

From <https://docs.flathub.org/docs/for-app-authors/requirements>, section "Generative AI policy".
Check the page again before you act; rules change.

> Submitters must disclose any AI-generated code, documentation, packaging, or other material they
> know or reasonably believe is included in the application or its Flathub packaging. The disclosure
> must identify the affected parts and approximate extent.
>
> Flathub manifests must not contain AI-generated or AI-assisted content. Disclosure does not exempt
> manifests from this restriction.
>
> AI tools or agents must not open or automate Flathub submission pull requests, or generate their
> commit messages, descriptions, review comments, or replies.

What that means here:

| Thing | Status under that policy |
|---|---|
| `io.github.eugenesflanagin_spec.srs_sysinfo.yml` in this folder | AI-assisted. **Not allowed** as a Flathub manifest. Fine for the GitHub release bundle, which is not Flathub. |
| The pull request title, text, commit messages, replies to reviewers | Must be **written by you**, in your own words. None are provided here on purpose. |
| SRS itself (the C source, the guide) | If AI help was used for it, the submission must **say so**: which parts, roughly how much. The reviewers then decide; they may decline. |

The honest ways forward:

- **A. Do not go to Flathub.** Offer the Flatpak bundle from the releases (already automatic), or
  go one step further and host your own Flatpak repository (see section 6). No review, no policy
  question, and updates can still be automatic.
- **B. Go to Flathub by the rules.** You write the manifest yourself (a manifest for this program
  is short; the facts it needs are in sections 3 and 4), you write the pull request yourself, and
  you disclose the AI-assisted parts of SRS. Do not copy this folder's manifest and present it as
  hand-written: undisclosed or misrepresented material is a reason for rejection and, repeated, for
  a ban.
- **C. Ask first.** Open a question in Flathub's Matrix room or forum, saying plainly what was
  made with AI help, before spending time on B.

## 2. The app id problem

Flathub's linter reports exactly one error for this manifest:

```
appid-url-not-reachable: Tried https://github.com/eugenesflanagin-spec/srs_sysinfo | Status: 404
```

Why: for an id that starts with `io.github.`, Flathub works out the repository address from the
id. In the user part an underscore becomes a dash (`eugenesflanagin_spec` -> `eugenesflanagin-spec`,
correct). The **last part is taken as it is**: `srs_sysinfo`. The repository is `srs-sysinfo`, so
the address does not exist.

| Way out | What changes | Good | Bad |
|---|---|---|---|
| **1. Dash id, Flatpak only**: `io.github.eugenesflanagin_spec.srs-sysinfo` | Only the Flatpak: the manifest's `app-id`, its file name, and one more `sed` that rewrites `<id>` in the metainfo while building | AppImage, packages and AppImageHub stay as they are | Software centres see the Flatpak and the distro package as two different apps |
| **2. Dash id everywhere** | Also the metainfo file name and `<id>`, plus `<provides><id>` with the old id; `build-appimage.sh`, `AppRun`, the snap's `common-id`, the docs | One id for everything | A change to the released AppImage metadata; must be tested through the whole release build |
| **3. Keep the id, ask Flathub for an exception** | Nothing | No change | Flathub: "an exception can be granted after manually checking" - not certain |

Way 1 was tried here in a scratch copy (id changed in the manifest, `<id>` rewritten by `sed`):
`flatpak-builder-lint manifest` and `flatpak-builder-lint repo` both reported **no errors and no
warnings**. A dash is allowed in the last part of a Flatpak id, and only there.

## 3. What the manifest does

- **Runtime:** `org.gnome.Platform` 51 (the newest when this was written; Flathub wants the newest
  at submission). It brings GTK 3, SQLite, the PCI / USB name lists (hwdata), curl, zlib, zstd,
  lz4, xz and the Vulkan loader, so SRS needs **no extra modules**.
- **Source:** the GitHub release tarball of a tag, with its sha256. `x-checker-data` tells
  Flathub's update robot (flatpak-external-data-checker) to look at the newest GitHub release and
  open a pull request with the new address and sha256. That is the "new release in git -> new
  build on Flathub" part: once an app is on Flathub, each `v*` tag leads to such a pull request in
  the app's Flathub repository, and merging it (by hand, or automatically when the test build
  passes - `automerge-flathubbot-prs` in that repository's `flathub.json`) publishes the update.
- **Build:** `make native`, then `make install-system DESTDIR= SYSPREFIX=/app`. The boot-time
  service, SRS's GPU service `srs-burnerd` (SRS 3.0's root service for SRS Burner, which cannot
  run in a sandbox) and the four extra menu entries are removed. The menu entry and icon are renamed to the
  app id (`rename-desktop-file`, `rename-icon`), and the metainfo's `<launchable>` and `<icon>` are
  rewritten to match.
- **`flathub.json`** in this folder: `only-arches: x86_64` (SRS's GUI is built for x86-64 only).

**Set at the 3.0 release.** There was no 2.7.1 release: the sandbox notice and this packaging
came into the 3.0 line instead (merged 2026-11-25). One thing is a placeholder until the `v3.0.0`
tag exists, and one was set with the 3.0.0 version:

| Where | What to change at the release |
|---|---|
| `io.github.eugenesflanagin_spec.srs_sysinfo.yml`, `sources:` | `url:` already names the `v3.0.0` tag; `sha256:` is 64 zeros until that tarball exists: put in its sum (`curl -sL <url> \| sha256sum`). Until then a direct `flatpak-builder` call fails on the sum; the release bundle is not affected (`build-flatpak.sh` swaps in the tag's own source and its sum) |
| `snap/snapcraft.yaml`, `grade:` | `stable` since 3.0.0 (set with the version; the 3.0 development builds before it had `devel`, which the store takes for the edge and beta channels only). The version comes from `srs.h` by itself. The `license:` line already says `GPL-3.0-or-later`, like `LICENSE` and the metainfo |

## 4. Permissions (finish-args) and why

Flathub reviews permissions separately and wants each one explained. Inside the Flatpak SRS only
reads: SRS Burner's GPU tuning (3.0), the one part of SRS that changes hardware settings, needs
the root service `srs-burnerd`, which the Flatpak does not contain and cannot reach.

| Permission | Why | Without it |
|---|---|---|
| `--socket=wayland`, `--socket=fallback-x11`, `--share=ipc` | The window | No window |
| `--device=all` | GPUs (`/dev/dri`), USB devices (IR Blaster), and "is it there" checks (`/dev/kvm`, `/dev/cpu`) | `--device=dri` would keep the GPU pages; USB and device pages would be empty |
| `--filesystem=/sys:ro` | Adds `/sys/firmware` (DMI, ACPI, EFI), `/sys/kernel`, `/sys/module`, `/sys/fs`, `/sys/power`. Flatpak shows only `/sys/block`, `bus`, `class`, `dev`, `devices` by itself | Machine, BIOS, memory, driver and IOMMU rows empty |
| `--share=network` | The sandbox otherwise has its own empty network: no adapters on the Network pages. Also the Network Benchmark and Update hardware lists, only when started | Network pages empty |
| `--filesystem=home` | Save Report, Save All Items, `~/sysreports`, the Storage benchmark's folder. SRS uses GTK's own file window, not the portal one | Reports could only be saved inside the sandbox's private folder |
| `--talk-name=org.freedesktop.Notifications` | Desktop notifications | No notifications |

A reviewer is likely to ask about `--device=all` and `--filesystem=home`. Honest answers: a hardware
viewer needs to see devices; and `home` could be dropped if SRS's Save dialogs were changed to the
portal file chooser (`GtkFileChooserNative`), which has not been done.

**Deliberately not asked for:** `--talk-name=org.freedesktop.Flatpak` (it would let SRS run
programs outside the sandbox, which is how "Run as root" could be made to work; Flathub treats it
as a sandbox escape), `--filesystem=host`, the system bus, and `--own-name=org.kde.*` for the tray.

## 5. What is limited inside the Flatpak

Measured on 2026-11-24 by saving every item (`-save=[all]`) once outside and once inside the
sandbox on the same PC: 560 items; 58 came out more than 40 % shorter inside. That was the 2.7
code; 3.0 was built once as a Flatpak on that PC and only its `--version` was started in the
sandbox, it was not used (the SRS Burner row below comes from the code and a made-up sandbox in the
tests).

| Limited | Why |
|---|---|
| **Run as root / srs-root**: SMART drive health, memory SPD, DMI serial numbers, MSRs, ACPI table copies and the kernel log cannot be collected | No `pkexec` in a sandbox. But `--filesystem=home` lets the Flatpak read `~/.cache/srs/root`: data a normal install collected earlier is shown (seen on the test PC: the SMART item was the same inside and outside) |
| **The Big Top, the Performance tab's processes** | The sandbox sees only its own processes |
| **Refresh root data at boot, Start with the desktop, the tray icon** | Cannot install a service or a start-up entry from inside; the tray library is not in the runtime |
| **Overview: free space of the system disk**, and drive health when no older root data exists | Need the real `/` / root data |
| **Devices, Device properties and similar lists** | They come from `udevadm`, which is not in the runtime. PCI, USB, sensors, drives and graphics read `/sys` directly and are complete |
| **Rows that call helper programs**: `sensors`, `smartctl`, `dmidecode`, `lsusb`, `iw`, `nmcli`, `vulkaninfo`, `clinfo`, `inxi`; the full system report `srs-sysreport` | Not in the runtime (`lspci`, `lsblk`, `findmnt`, `curl` are) |
| **Operating system pages**: installed packages, services, startup programs, users and groups | They describe the sandbox. The distribution's name and the kernel are the PC's (SRS reads `/run/host/os-release`) |
| **Files outside the home folder** | `flatpak override --user --filesystem=/path io.github.eugenesflanagin_spec.srs_sysinfo` allows more |
| **GPU tests with ROCm / HIP, CUDA, OpenCL** | Only the runtime's graphics drivers: Vulkan is expected to work |
| **SRS Burner (GPU Tuning, 3.0): Try a setting, Find a safe undervolt** | Every change goes through SRS's root service `srs-burnerd`, which runs outside the sandbox and is not in the Flatpak. SRS does not use it from inside: the page shows the card's values, says why nothing can be changed, and its buttons stay greyed |

Not limited in that comparison: processor, memory amounts, sensors and temperatures (hwmon), PCI
and USB devices, drives and volumes, graphics, network adapters.

**Not tried in the Flatpak** (no benchmark or stress test was run for this work, on purpose):
Stress & Burnin, the CPU and GPU benchmarks, the Network Benchmark, Update hardware lists, saving a
report through the window, F1 (the guide opens through the desktop's "open file" portal; the jump
to the right section may be lost), notifications, and a Wayland session (the window was only
started under X11, in a virtual display).

SRS says all this itself: the Overview shows "Running inside a Flatpak sandbox", the badge says
"Limited (sandbox)", and Processor > Hypervisor lists what is limited.

## 6. Without Flathub: the bundle, or your own Flatpak repository

**The bundle (works now).** From the release page:

```sh
flatpak install --user ./srs-sysinfo-<version>-x86_64.flatpak
flatpak run io.github.eugenesflanagin_spec.srs_sysinfo
flatpak run --command=sysreport-search io.github.eugenesflanagin_spec.srs_sysinfo --version
```

Flatpak fetches the GNOME runtime from Flathub the first time (several hundred MB). A bundle does **not**
update by itself: a new version means downloading and installing the new file.

**Your own repository (not set up).** `flatpak build-export` plus `flatpak build-update-repo`
make a folder that any static web host can serve (GitHub Pages can). Users add it once with a
`.flatpakref` file and then get updates with `flatpak update`, like from Flathub. The release
workflow could publish it on every tag. It needs a GPG key for signing (a new secret) and a
`gh-pages` branch, so it is a decision for the author, not something this branch does.

## 7. If you go to Flathub: the steps (from Flathub's submission page)

These are Flathub's own steps, listed so you know what is coming. The texts are yours to write.

1. Decide section 2 (the id) and write your manifest. Build and check it the way Flathub does:
   ```sh
   flatpak install --user flathub org.flatpak.Builder
   flatpak-builder --user --force-clean --install-deps-from=flathub --repo=repo \
       --mirror-screenshots-url=https://dl.flathub.org/media --compose-url-policy=full \
       builddir <app id>.yml
   ostree commit --repo=repo --canonical-permissions --branch=screenshots/x86_64 \
       builddir/files/share/app-info/media
   flatpak run --command=flatpak-builder-lint org.flatpak.Builder manifest <app id>.yml
   flatpak run --command=flatpak-builder-lint org.flatpak.Builder repo repo
   ```
   (Without `--compose-url-policy=full` a repo built with the system's own `flatpak-builder`
   reports two false errors about screenshots and icons not being mirrored. Flathub's own
   `flatpak run org.flatpak.Builder` does not need the flag.)
2. Fork <https://github.com/flathub/flathub> with "Copy the master branch only" **unticked**.
3. `git clone --branch=new-pr git@github.com:<you>/flathub.git`, then
   `git checkout -b srs-sysinfo-submission new-pr`.
4. Add only the manifest (named `<app id>.yml`) and `flathub.json`. No source code, no binaries.
5. Open the pull request **against the `new-pr` branch**, never `master`. Title: `Add <app id>`.
   Keep Flathub's pull request template and tick its boxes yourself. Explain each permission
   (section 4) and disclose the AI-assisted parts of SRS (section 1).
6. Answer the reviewers. When they are content, comment `bot, build` to start a test build.
7. After approval Flathub creates the app's own repository and invites you. Switch on two-factor
   sign-in on GitHub and accept the invitation **within one week**.
8. From then on each `v*` tag leads to an update pull request in that repository (section 3).

## Glossary

- **Flatpak** - a way to package a program together with what it needs, so it runs on any
  distribution, inside a sandbox.
- **Sandbox** - a fence around a program: it sees only the parts of the PC it was allowed to.
- **Flathub** - the main catalog of Flatpak programs. Reviewed by volunteers.
- **Manifest** - the recipe file that tells `flatpak-builder` how to build a Flatpak.
- **Runtime** - the shared base (libraries such as GTK) a Flatpak program runs on.
- **finish-args** - the list of holes in the sandbox's fence that the program asks for.
- **Bundle (`.flatpak`)** - one file holding one Flatpak program, for installing without a catalog.
- **Linter** - `flatpak-builder-lint`, Flathub's checker for manifests and built repositories.
- **Portal** - a desktop service that does one thing for a sandboxed program after asking the
  user, for example "pick a file to save to".
- **App id** - the program's unique name in reverse web-address form.

---

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
