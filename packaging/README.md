# Packaging and releases

This folder builds the release files for SRS: packages for Arch, Debian 13,
Ubuntu 24.04, Fedora 44 and openSUSE Tumbleweed, the generic Linux tarball,
the AppImage, and the checksums. GitHub builds them for you when you push a version tag
(see `.github/workflows/release.yml`). You can run the same build on your own
PC with `build-all.sh`.

The same run also builds a **Flatpak bundle** and a **snap** (see [App stores](#app-stores-flatpak-and-snap)
below). They are extras: the release does not wait for them, and `build-all.sh` does not build them.

Every package is built in a fresh Docker container of its distro, then
installed with that distro's own package manager in a second fresh container
and checked by `test.sh` (programs start, version is right, the built-in explanations of Problems and errors load and
explain a sample line (3.1), user guide is
installed, menu entries are valid and their icons installed (4.2), the GPU service `srs-burnerd` is installed but
not switched on, and removing the package runs its hook without an error). The AppImage is built in an Ubuntu 22.04
container and started in fresh Debian 12 and Fedora 44 containers (see
[The AppImage](#the-appimage) below).

## Making a release

1. **Set the version.** Change `SRS_VERSION` in `srs.h` (for example to `1.2.0`).
   That is the only place the build reads it: the Debian changelog, the RPM
   spec and the man pages get it automatically at build time. Some examples
   and metadata still name the version and are changed by hand - see the
   list under step 3.
2. **Update `CHANGELOG.md`.** Rename `## Unreleased` to `## 1.2.0 - YYYY-MM-DD`
   (the date is used in the package changelogs).
3. **Write the release notes** in `packaging/release-notes/v1.2.0.md`, in plain
   words, with the "Tested on one PC" part and the list of untested hardware.
   Its first `# ` line becomes the release title. If there is no such file,
   the `## 1.2.0` section of `CHANGELOG.md` is used instead. Name the `.deb`
   files with a dot, as GitHub shows them: `srs-sysinfo_1.2.0-1.deb13_amd64.deb`.
   The first step of the workflow (`release-info.sh check`) stops when the
   notes are 100,000 characters or longer (GitHub takes at most about 125,000,
   and its release step runs last, after every build) and when the changelog
   heading still says `unreleased`.
   **For 3.0.0 also** (done on 2026-11-30, in the 3.0.0 version commit; kept as the list for the next
   such bump) - the files the version bump had to change (from the release-prep dry run of 2026-11-29;
   afterwards `git grep -n '2\.99'` lists only this list and the test data at the end):
   - **must change before the tag:**
     - `srs.h`: `SRS_VERSION "3.0.0"` (the tests read it from there: `tests/gpu-tune-test.sh` and
       `tests/fake-srs-burnerd.py` follow by themselves, and so does `srs.rc`'s version through the Makefile);
     - `CHANGELOG.md`: the heading's date (`## 3.0.0 - YYYY-MM-DD`) and remove the 2.99.x paragraph under it;
     - `docs/CLI-REFERENCE.md`: re-paste the whole `--version` transcript (`### --version`, with this build's
       gcc string) and, in the `gpu-tune status --json` example, the service's `version` and `build`;
     - `docs/SECTIONS/tools.md`: the GPU Service row's `srs-burnerd 2.99.0 running` example;
     - the AppStream metainfo (`packaging/appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml`):
       a 3.0.0 `<release>` with real text, including the "Tested on one PC" paragraph;
     - `snap/snapcraft.yaml`: `grade: stable`, and its comments that say 2.99.x / "set at the 3.0 release"
       (near the top and at `grade:` / `adopt-info:`);
     - the device lists: step 4 (the hwdata pin in `packaging/build-appimage.sh`);
     - `make guide` (about 30 s) for `docs/SRS-User-Guide.pdf` and `docs/html/SRS-User-Guide.html`, then
       `make check-guide`;
   - **decide** (re-paste from 3.0.0, or keep on purpose as an example):
     - the sample output that shows V2.6.0: the saved-report title line in `docs/USER-GUIDE.md`, three in
       `docs/SECTIONS/srs-items.md`, one in `docs/SECTIONS/tools.md` (`/usr/bin/sysreport-search, V2.6.0`),
       and one in `docs/CLI-REFERENCE.md` (a 2.6.0 `gpu-burn` JSON result; the other 2.6.0 there is history);
     - the `2.7.0` placeholders in `.github/ISSUE_TEMPLATE/bug_report.yml`, `hardware_wrong.yml` and
       `packaging/appimage/SUBMIT.md`;
     - `README.md`'s Flatpak paragraph (done 2026-11-30: the 3.0.0 release has its `.flatpak` file; the
       first test run failed on a missing `eu-strip` and the workflow now installs elfutils);
     - the "2.99.x / 3.0 development line" wording in this file (here and at the Flatpak build commands),
       `packaging/flatpak/SUBMIT.md` (the snap `grade:` row), `packaging/snap/SETUP.md` and the comment at
       the snap jobs in `.github/workflows/release.yml`;
     - the committed `packaging/man/*` `.TH` lines (they said 2.99.0; now 3.0.0 / November 2026, and every
       build stamps the real version and month anyway);
   - **after the tag:** the Flatpak manifest's `sha256` (its address already names `v3.0.0`), and the AUR
     files (step 10);
   - **stays 2.99.0 on purpose:** test data only - `tests/burner_search_unit.c` (a made-up gpu-burn
     result), `tests/burner-profile-test.sh` (a made-up result record) and `tests/burnerd_corpus/*.json`.

   **For 3.1.0** (2026-12-01, in the 3.1.0 version commit) the same list applied, from 3.0.99: `srs.h`; the CHANGELOG
   heading (and its "Development version 3.0.99" line removed); the `--version` transcript, the saved-report title and
   the `gpu-tune status --json` service version in `docs/CLI-REFERENCE.md`; the GPU Service row in
   `docs/SECTIONS/tools.md`; the guide's "Version" line; a 3.1.0 `<release>` in the metainfo; the `packaging/man/*`
   `.TH` lines; the issue forms' placeholders; the snap's `adopt-info` comment; `make guide`. hwdata v0.413 was still the
   newest tag (step 4: nothing to refresh). Afterwards `git grep -n '3\.0\.99'` finds only this paragraph. After the
   v3.1.0 tag (2026-12-02) the Flatpak manifest names the v3.1.0 tarball and its sum, and the AUR files are at 3.1.0-1.

   **For 3.1.1** (2026-12-03, in the 3.1.1 version commit) the same list applied, from 3.1.0: `srs.h`; the CHANGELOG
   heading (`3.1.1 - 2026-12-03`); the three places in `docs/CLI-REFERENCE.md`; the GPU Service row; the guide's
   "Version" line; a 3.1.1 `<release>` in the metainfo; the `.TH` lines; the issue forms; the snap comment; `make guide`.
   hwdata v0.413 is still the newest tag (2026-12-03). After the v3.1.1 tag (2026-12-04) the Flatpak
   manifest names the v3.1.1 tarball and its sum, and the AUR files are at 3.1.1-1.

   **For 3.2.0** (2026-12-05, in the 3.2.0 version commit) the same list applied, from 3.1.1: `srs.h`; the CHANGELOG
   heading (`3.2.0 - 2026-12-05`, was "unreleased"); the three places in `docs/CLI-REFERENCE.md`; the GPU Service row;
   the guide's "Version" line; a 3.2.0 `<release>` in the metainfo; the `.TH` lines; the issue forms; the snap comment;
   `make guide`. hwdata had a newer tag: the AppImage's lists now come from v0.414 (commit bd71208, pci.ids
   2026.12.03, usb.ids 2026.11.25; sums computed here, 2026-12-05). After the v3.2.0 tag (2026-12-05) the Flatpak
   manifest names the v3.2.0 tarball and its sum, and the AUR files are at 3.2.0-1.

   **For 4.0.0** (2026-12-11, in the 4.0.0 version commit; local only until the author pushes) the same list applied, from
   3.2.0: `srs.h`; a new CHANGELOG heading (`4.0.0 - 2026-12-11`, written from `changes/4.0/`); the three places in
   `docs/CLI-REFERENCE.md` (the `gpu-tune status --json` example also names the service's protocol 1.9); the GPU Service row;
   the guide's "Version" line; a 4.0.0 `<release>` in the metainfo; the `.TH` lines; the issue forms; the snap comment;
   `make guide`. Step 4 was done on 2026-12-11: hwdata v0.414 is still the newest release, so the pin stayed.
   After the v4.0.0 tag the Flatpak manifest names the v4.0.0 tarball and its sum, and the AUR files go to 4.0.0-1.

   **For 4.0.1** (2026-12-12, in the 4.0.1 version commit; local only until the author pushes) the same list applied, from
   4.0.0: `srs.h`; a new CHANGELOG heading (`4.0.1 - 2026-12-12`, written from `changes/4.0.1/`); the three places in
   `docs/CLI-REFERENCE.md` (the `--version` line, the saved-report title and the `gpu-tune status --json` example's
   service version and build); the GPU Service row; the guide's "Version" line; a 4.0.1 `<release>` in the metainfo; the
   `.TH` lines; the issue forms; the snap comment; `packaging/release-notes/v4.0.1.md`; `make guide`. Step 4 was done on
   2026-12-11: hwdata v0.414 is still the newest release, so the pin stayed. After the v4.0.1 tag the Flatpak manifest
   names the v4.0.1 tarball and its sum, and the AUR files go to 4.0.1-1.

   **For 4.1.0** (2026-12-13, in the 4.1.0 version commit; local only until the author pushes; the date is the planned
   release day and moves with it) the same list applied, from 4.0.1: `srs.h`; a new CHANGELOG heading (`4.1.0 -
   2026-12-13`, written from `changes/4.1/`); the three places in `docs/CLI-REFERENCE.md`; the GPU Service row; the
   guide's "Version" line; a 4.1.0 `<release>` in the metainfo; the `.TH` lines; the issue forms; the snap comment;
   `packaging/release-notes/v4.1.0.md` (written during 4.1, its heading already said 4.1.0); `make guide`. Step 4 was
   done on 2026-12-12: hwdata v0.414 is still the newest release, so the pin stayed. After the v4.1.0 tag the Flatpak manifest names the v4.1.0 tarball and
   its sum, and the AUR files go to 4.1.0-1.

   **For 4.2.0** (2026-12-14, in the 4.2.0 version commit; the date is the release day and moved with it to
   2026-12-15) the same list applied, from 4.1.0: `srs.h`; the CHANGELOG heading (`4.2.0 -
   2026-12-15`, the section written from `changes/4.2/` while parts A-D were merged); the three places in
   `docs/CLI-REFERENCE.md`; the GPU Service row; the guide's "Version" line; a 4.2.0 `<release>` in the metainfo; the
   `.TH` lines; the issue forms (`make test-report-problem` checks that they follow `srs.h`); the snap comment;
   `packaging/release-notes/v4.2.0.md` (its title set); `make guide`. Step 4 was done on 2026-12-14: hwdata v0.414 is
   still the newest release, so the pin stayed. After the v4.2.0 tag the Flatpak manifest names the v4.2.0 tarball and
   its sum, and the AUR files go to 4.2.0-1.

   **For 4.2.1** (2026-12-17, in the 4.2.1 version commit; local only until the author pushes; the date is the planned
   release day and moves with it) the same list applied, from 4.2.0: `srs.h`; a new CHANGELOG heading (`4.2.1 -
   2026-12-17`, the section written from parts A, B and F1 to F4 and `changes/4.2.1/`); the three places in
   `docs/CLI-REFERENCE.md` (and the version line in its `--report-issue` example); the GPU Service row; the guide's
   "Version" line and its Report a Problem example; a 4.2.1 `<release>` in the metainfo; the `.TH` lines; the issue forms;
   the snap comment; `packaging/release-notes/v4.2.1.md`; `make guide`. Step 4 was done on 2026-12-17: hwdata v0.414 is
   still the newest release, so the pin stayed. After the v4.2.1 tag the Flatpak manifest names the v4.2.1 tarball and
   its sum, and the AUR files go to 4.2.1-1.

   **For 4.2.2** (2026-12-18, in the 4.2.2 version commit; local only until the author pushes; the release date stays
   `2026-12-XX` in the CHANGELOG until the author's hands-on test, and the metainfo's `<release>` date, which must be a
   real date for `appstreamcli validate`, is a planned day that moves with it) the same list applied, from 4.2.1: `srs.h`; a
   new CHANGELOG heading (`4.2.2 - 2026-12-XX`); the places in `docs/CLI-REFERENCE.md`; the GPU Service row in
   `docs/SECTIONS/tools.md`; the guide's "Version" line; a 4.2.2 `<release>` in the metainfo; the `.TH` lines; the issue
   forms; the snap comment; `packaging/release-notes/v4.2.2.md`; `make guide`. After the v4.2.2 tag the Flatpak manifest
   names the v4.2.2 tarball and its sum, and the AUR files go to 4.2.2-1.

   **For 4.3.0** (2026-12-22, in the 4.3.0 version commit; local only until the author pushes; the date is the planned
   release day and moves with it) the same list applied, from 4.2.2: `srs.h`; a new CHANGELOG heading (`4.3.0 -
   2026-12-22`); the places in `docs/CLI-REFERENCE.md` (the `--version` lines,
   the saved-report title and the `gpu-tune status --json` example); the GPU Service row in `docs/SECTIONS/tools.md`; the
   guide's "Version" line and its Report a Problem example; a 4.3.0 `<release>` in the metainfo; the `.TH` lines; the
   issue forms; the snap comment; `packaging/release-notes/v4.3.0.md`; `make guide`. After the v4.3.0 tag the Flatpak
   manifest names the v4.3.0 tarball and its sum, and the AUR files go to 4.3.0-1.

   **For 4.3.1** (2026-12-23, in the 4.3.1 version commit; local only until the author pushes; the date is the planned
   release day and moves with it) the same list applied, from 4.3.0: `srs.h`; a new CHANGELOG heading (`4.3.1 -
   2026-12-23`); the places in `docs/CLI-REFERENCE.md`; the GPU Service row in `docs/SECTIONS/tools.md`; the guide's
   "Version" line and its Report a Problem example; a 4.3.1 `<release>` in the metainfo; the `.TH` lines; the issue
   forms; the snap comment; `packaging/release-notes/v4.3.1.md`; `make guide`. After the v4.3.1 tag the AUR files go to
   4.3.1-1.

   **For 4.3.2** (released 2026-12-26; until the author's hands-on test the CHANGELOG said `2026-12-XX`, and the
   metainfo's `<release>` date was a planned day) the same list applied, from 4.3.1: `srs.h`; a new CHANGELOG heading; the places in `docs/CLI-REFERENCE.md`;
   the GPU Service row in `docs/SECTIONS/tools.md`; the guide's "Version" line and its Report a Problem example; a 4.3.2
   `<release>` in the metainfo; the `.TH` lines; the issue forms; the snap comment;
   `packaging/release-notes/v4.3.2.md`; `make guide`. After the v4.3.2 tag the AUR files go to 4.3.2-1.

   **For 4.3.3** (not released yet: the CHANGELOG says `2026-12-XX`, the metainfo's `<release>` date is a planned day) the
   same list applied, from 4.3.2. After the v4.3.3 tag the AUR files go to 4.3.3-1.
4. **Refresh the device lists** (the PCI, USB and PnP names; every final release ships the newest
   ones). The AppImage brings its own copies, pinned in `packaging/build-appimage.sh`; the
   distribution packages, the Flatpak (GNOME runtime) and the snap (Ubuntu's `hwdata`) use the
   system's, and every copy of SRS can fetch newer ones itself (**Update hardware lists**).
   - find the newest hwdata tag and its commit (the `^{}` line is the commit the tag points to):
     ```sh
     git ls-remote --tags https://github.com/vcrhonek/hwdata | grep -v '\^{}' | sort -V -k2 | tail -1
     git ls-remote https://github.com/vcrhonek/hwdata 'refs/tags/vX.Y^{}'
     ```
   - download the three lists from that commit into an empty folder and compute their sums yourself
     (never copy a sum from anywhere else):
     ```sh
     C=<commit>; D=$(mktemp -d); cd "$D"
     for f in pci.ids usb.ids pnp.ids; do
       curl -fsSL -o $f https://raw.githubusercontent.com/vcrhonek/hwdata/$C/$f
     done
     sha256sum *.ids; grep -m1 Version pci.ids; grep -m1 Version usb.ids
     ```
   - in `packaging/build-appimage.sh` put the commit into `HWDATA=`, the three sums into `IDS=(...)`
     and the tag into the comment above them;
   - the in-app list check (read-only: each list's version and which copy is used):
     `sysreport-search update-lists --list` on this PC; for the AppImage's own copies, after its
     build (`build-all.sh`, or `build-appimage.sh` + `test-appimage.sh`),
     `./srs-sysinfo-VER-x86_64.AppImage --appimage-extract 'usr/share/hwdata/*'` and
     `grep -m1 Version squashfs-root/usr/share/hwdata/pci.ids squashfs-root/usr/share/hwdata/usb.ids`;
   - the Windows images' copies (`dist/win/*.ids`, not part of the release) come from this PC's
     hwdata package, or from the folder above: `make -B data HWDATA_DIR="$D"`;
   - say it in the CHANGELOG ("device name lists updated to hwdata vX.Y").
5. **Commit and push** to `main`.
6. **Run the workflow once without a tag** and wait for green: on GitHub, **Actions** tab, "Release
   packages", **Run workflow** on the branch you just pushed (or `gh workflow run release.yml --ref main`
   and `gh run watch`; see [Test run without a release](#test-run-without-a-release)). Every job must
   pass, the `flatpak` and `snap` jobs included. The snap has never been built anywhere (snapcraft is not
   on the build PC), so this run is its first build. Do not tag until the run is green.
7. **Push the tag:**
   ```sh
   git tag v1.2.0
   git push origin v1.2.0
   ```
8. **Watch it run:** on GitHub, open the **Actions** tab and click the
   "Release packages" run (or `gh run watch`). It takes about 10 to 15 minutes.
   If the tag does not match `SRS_VERSION`, it stops in the first step.
9. **Check the release** on the **Releases** page: 5 packages, the
   `-linux-x86_64.tar.gz`, the `-x86_64.AppImage` and its `.AppImage.zsync`,
   `SRS-User-Guide.pdf` and `SHA256SUMS` (10 files).
   The release is only created if every build and every install test passed.
   A few minutes later the `flatpak-release` job adds two more files, `-x86_64.flatpak` and its
   `.flatpak.sha256` (12 files then; `SHA256SUMS` lists only the first 9). If the `flatpak` job
   failed, the release is complete without them and the run shows red.
10. **Update the AUR package** (`~/aur/srs-sysinfo`; the workflow does not touch
    the AUR). `packaging/arch/PKGBUILD` is the CI copy of the AUR file: everything
    except `source=`, `pkgver` and the checksum must be the same. Since 3.0 that is
    more than a new `pkgver`:
    - copy the changed lines of `packaging/arch/PKGBUILD` into the AUR `PKGBUILD`:
      the `license=` array (`'GPL-3.0-or-later' 'GPL-3.0-only' 'MIT' '0BSD' 'CC-BY-4.0'`, the same as
      the CI file; GPL-3.0-only is the GPU service srs-burnerd's three files), the whole `optdepends`
      list (the CI file has the AUR's `libdrm`, `elksmart-comm-git` and the NVML words of `nvidia-utils`,
      plus the newer polkit text and the GPU service), `install=srs-sysinfo.install`, the `check()`
      line `make check-licence` and the `package()` lines (all five man pages with their version
      stamp, `CREDITS.md`), with the comments above `license=` and in `package()`;
      afterwards `diff <(sed '/^source=\|^sha256sums=\|^pkgver=/d' packaging/arch/PKGBUILD)
      <(sed '/^source=\|^sha256sums=\|^pkgver=/d' ~/aur/srs-sysinfo/PKGBUILD)` shows only the CI
      file's opening comment ("CI copy of the AUR PKGBUILD ...");
    - copy `packaging/arch/srs-sysinfo.install` into `~/aur/srs-sysinfo/` and
      `git add` it: without it, removing the package would leave the GPU service's
      socket switched on and its settings and NVIDIA drop-in behind;
    - set the new `pkgver` and `pkgrel=1`, run `updpkgsums`, then
      `makepkg --printsrcinfo > .SRCINFO`;
    - before you push, check `.SRCINFO`: it must say `license = GPL-3.0-or-later` and
      `license = GPL-3.0-only` (and MIT, 0BSD, CC-BY-4.0), `optdepends = libdrm: ...` and
      `install = srs-sysinfo.install`, and `git status` must list
      `srs-sysinfo.install` as tracked;
    - build it once (`makepkg -f`), then commit and push.

## Test run without a release

On GitHub: **Actions** tab, "Release packages", **Run workflow**, pick a
branch. Or from a terminal:

```sh
gh workflow run release.yml --ref main
gh run watch
```

This builds and tests everything but creates no release. The files are on the
run's page under **Artifacts**: `release-files` holds exactly what a release
would get (with `SHA256SUMS` and the release notes), and `pkg-<distro>` holds
each package with its build logs (lintian / rpmlint output, file list).

## Building on your own PC

Needs Docker. From the repository folder:

```sh
packaging/build-all.sh                     # everything, from the committed HEAD
packaging/build-all.sh fedora-44 arch      # only some distros
packaging/build-all.sh path/to/srs-sysinfo-1.2.0.tar.gz   # from a source tarball
```

Only **committed** files are built (it uses `git archive HEAD`), so commit
first. Results go to `dist/release-<version>/`:

- `<distro>/pkg/` the package, `<distro>/build.log`, `<distro>/test.log`,
  `lintian.txt` or `rpmlint.txt`, `contents.txt` (file list)
- `appimage/` the AppImage, its `.zsync`, `contents.txt`; `appimage.log` and
  `appimage-test.log` beside it (`SRS_NO_APPIMAGE=1` skips the AppImage)
- `release/` all release files plus `SHA256SUMS`
- `release-notes.md` the notes the release would use

The single steps can also be run on their own, exactly as the workflow does:

```sh
packaging/build.sh debian-13 srs-sysinfo-1.2.0.tar.gz out/debian-13
packaging/test-in-container.sh debian-13 out/debian-13/pkg 1.2.0
packaging/make-tarball.sh out/arch/pkg/srs-sysinfo-1.2.0-1-x86_64.pkg.tar.zst srs-sysinfo-1.2.0.tar.gz out/tarball
packaging/build-appimage.sh srs-sysinfo-1.2.0.tar.gz out/appimage
packaging/test-appimage.sh out/appimage/srs-sysinfo-1.2.0-x86_64.AppImage 1.2.0
packaging/test-appimage.sh -s shots/ out/appimage/srs-sysinfo-1.2.0-x86_64.AppImage 1.2.0 ubuntu:22.04 archlinux:latest
```

## What is in this folder

| File | What it does |
|---|---|
| `distros.sh` | The list of distros and which Docker images they use |
| `build.sh` | Builds one distro's package in a fresh container |
| `build-arch.sh`, `build-deb.sh`, `build-rpm.sh` | The build steps that run inside that container |
| `test-in-container.sh` | Installs a package in a fresh container and runs `test.sh` |
| `test.sh`, `test-common.sh` | The install checks |
| `explain-expect.sh` | What the package tests expect of the built-in explanations (3.1): the entry count and a sample line, counted from `data/explain` |
| `make-tarball.sh`, `INSTALL.txt.in` | The generic Linux tarball and its INSTALL.txt |
| `build-appimage.sh` | The AppImage and its `.zsync` (Ubuntu 22.04 container, pinned tools) |
| `test-appimage.sh` | Starts the AppImage in fresh containers of other distros (CLI + window under Xvfb) |
| `appimage/AppRun` | The AppImage's start script (GUI, or the command-line programs by name) |
| `appimage/*.metainfo.xml` | AppStream metadata (name, description, screenshots) for software centres |
| `appimage/SUBMIT.md` | Ready-made text for listing the AppImage in AppImageHub and AM |
| `build-flatpak.sh` | The Flatpak bundle and its `.sha256`, from the manifest in `flatpak/` (flatpak-builder, no Docker) |
| `flatpak/*.yml`, `flatpak/flathub.json` | The Flatpak manifest (permissions with their reasons) and the "x86-64 only" note for Flathub |
| `flatpak/SUBMIT.md` | Where SRS stands with Flathub, the permissions, what is limited in the sandbox |
| `snap/SETUP.md` | The author's one-time steps for the Snap Store (the recipe itself is `snap/snapcraft.yaml` in the top folder) |
| `release-info.sh` | Reads the version, checks the tag, prints the release notes |
| `lib-version.sh` | Writes the version into the Debian changelog, spec and man pages |
| `build-all.sh` | Runs all of the above on your PC |
| `arch/PKGBUILD`, `arch/makepkg.conf` | Arch build (a copy of the AUR PKGBUILD that builds from the local source) with generic x86-64 flags |
| `debian/`, `rpm/`, `man/` | Debian/Ubuntu and Fedora/openSUSE packaging, man pages (`debian/srs-sysinfo.prerm` and `.postrm`, `arch/srs-sysinfo.install` and the spec's `%preun` switch SRS's GPU service off when the package is removed; `apt purge` also deletes its folders) |
| `release-notes/` | Release notes per tag |
| `ci.sh` | (4.2.1) The checks of `.github/workflows/ci.yml` on every push and pull request: `deps`, `build`, `gates`, `asan` |
| `copr-srpm.sh`, `../.copr/Makefile` | (4.2.1) The source package (SRPM) for Fedora Copr, made from the git tree (see [Fedora Copr](#fedora-copr)) |

The generic tarball is the Ubuntu 24.04 package unpacked (the release workflow and
`build-all.sh` both make it from that `.deb`), so it needs a glibc at least as new
as Ubuntu 24.04's (`INSTALL.txt` in the tarball states the exact version). For
Debian, Ubuntu, Fedora and openSUSE the distro packages are the ones to use.

## The AppImage

`srs-sysinfo-VER-x86_64.AppImage` is the whole program in one file, for any
distribution. It is built by `build-appimage.sh` in a fresh **Ubuntu 22.04**
container, the oldest Ubuntu LTS still supported, so it runs on glibc 2.35 and
newer (the build prints the exact number: the highest `GLIBC_` symbol version
of any program or library inside).

How it is made:

1. `make native` + `make install-system` into an AppDir, as for the packages.
   The boot-time unit and the extra menu entries (with their icon links, 4.2) are left out; the man pages,
   the user guide (PDF + HTML), the icon, `srs-gui.desktop` and the AppStream
   file `appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml` go in.
2. `pci.ids`, `usb.ids` and `pnp.ids` from the hwdata project (pinned to hwdata v0.414 in
   `build-appimage.sh`, refreshed at every release: step 4 above) go into
   `usr/share/hwdata`. SRS uses the system's own copy first and this one only
   when the system has none.
3. **linuxdeploy** with **linuxdeploy-plugin-gtk** copies GTK 3 and every other
   library SRS needs (except the ones every distro has, such as glibc and X11),
   plus the tray library `libayatana-appindicator3`. The gtk plugin's hook makes
   GTK use X11 (XWayland on Wayland desktops) unless `GDK_BACKEND` is set.
   Not bundled on purpose: the optional libraries the benchmarks load at run time
   with `dlopen` - zlib, zstd, lz4 and xz/liblzma (Everyday Work), libcurl
   (the Network Benchmark's internet test), the Vulkan loader and ROCm / HIP,
   CUDA, OpenCL and CLBlast (the GPU Benchmarks; they must match the host's
   GPU driver) - come from the host system; a missing one only skips its
   rows or says "not available" / "not installed".
4. `appimage/AppRun` replaces linuxdeploy's: `sysreport-search` and
   `srs-sysreport` (as first argument, or as the name of a link to the AppImage)
   start without the GTK settings; otherwise it runs `srs-gui` with the
   arguments, which is the window, or the CLI when there are arguments. It also
   remembers your desktop's own values of the variables the hook changes
   (`SRS_HOSTENV_*`), so the PDF viewer SRS opens for the guide gets them back.
5. **Licences:** for every bundled library, the Ubuntu package it came from is
   looked up (`dpkg -S`) and that package's `copyright` file is copied to
   `usr/share/doc/<package>/`. `usr/share/doc/srs-sysinfo/BUNDLED-LIBRARIES.txt`
   lists library, package and version. The build stops if fewer than 10 licence
   files were found.
6. **appimagetool** packs it with the static type2 runtime and embeds the update
   information `gh-releases-zsync|eugenesflanagin-spec|srs-sysinfo|latest|srs-sysinfo-*x86_64.AppImage.zsync`,
   and writes the `.zsync` file. AppImageUpdate reads that, looks at the newest
   GitHub release and downloads only the changed blocks.
7. A self-check extracts the result and checks the files, the update
   information, `--version` and the glibc it needs.

Containers have no FUSE, so every AppImage there runs with
`APPIMAGE_EXTRACT_AND_RUN=1` (it unpacks itself to /tmp instead of mounting).

**The tools are pinned.** `build-appimage.sh` downloads linuxdeploy,
linuxdeploy-plugin-gtk, appimagetool, the type2 runtime and the ID files from
their GitHub releases (or a fixed commit), each with its sha256. To update one,
change its URL and sum in the `TOOLS` / `IDS` lists at the top. GitHub shows the
sha256 of each release file: `gh api repos/OWNER/REPO/releases/tags/TAG --jq
'.assets[] | .name + " " + .digest'`.

**Run as root from the AppImage.** pkexec runs the helper as root, but root
cannot read inside the AppImage while it runs: the FUSE mount is visible only
to the user who started it. So `srs-gui` copies `srs-root` (a short read-only
shell script) right before the prompt into a new folder only the user can open
(`$XDG_RUNTIME_DIR/srs-root-XXXXXX`, mode 0700, a local tmpfs root can read;
`~/.cache/srs` if that is missing or mounted noexec), runs `pkexec <copy>` and
deletes the copy afterwards. Why this is safe: polkit asks for the administrator
password exactly as for the packaged helper, and the prompt shows the file that
runs; nothing is setuid, no polkit rule or system file is added. The copy is
the same script the user's own AppImage contains; the user can already change
that file (and could run anything through pkexec with the password), so no new
trust is involved, and other users cannot read or change the private folder.
The boot-time unit cannot be installed from an AppImage, so **Refresh root data
at boot** stays greyed out there (its tooltip says why).

**Listing it in catalogs** (AppImageHub, AM) is done by hand once per project:
see `appimage/SUBMIT.md`.

## App stores: Flatpak and Snap

**In plain words.** Two more ways to install SRS, both *sandboxed*, so both show less than the
packages above (no Run as root, no process list of the whole PC; SRS says so on its Overview).
Four jobs at the end of the workflow handle them. They never hold back the release.

| Job | When | What it does |
|---|---|---|
| `flatpak` | every run | `build-flatpak.sh`: builds the manifest from this run's source tarball, starts `sysreport-search --version` and (3.1) `explain` inside the sandbox, checks the files, makes `srs-sysinfo-VER-x86_64.flatpak` |
| `flatpak-release` | version tags, after `release` | `gh release upload`: adds the bundle and its `.sha256` to the GitHub release |
| `snap` | every run | `snapcore/action-build`: builds `snap/snapcraft.yaml` with snapcraft; the `.snap` is the run's `snap` artifact |
| `snap-publish` | version tags, after `release`, **only** with the repository variable `SNAP_PUBLISH` = `true` and after a person approved the run (environment `snap-store`) | uploads the snap to the Snap Store's **edge** channel (fixed in the workflow, no variable changes it); stable is a manual `snapcraft release`. Otherwise the job is skipped |

**The Flatpak on your own PC** (needs `flatpak` and `flatpak-builder`; the GNOME runtime and SDK,
about 1 GB, are installed for your user from Flathub the first time):

```sh
VER=$(packaging/release-info.sh version)                                 # the version in srs.h (4.0.0)
git archive --format=tar.gz --prefix=srs-sysinfo-$VER/ -o /tmp/srs-sysinfo-$VER.tar.gz HEAD
packaging/build-flatpak.sh /tmp/srs-sysinfo-$VER.tar.gz out/flatpak     # out/flatpak: new, empty, or from an earlier run
flatpak install --user out/flatpak/srs-sysinfo-$VER-x86_64.flatpak      # the version is the tarball's
flatpak run io.github.eugenesflanagin_spec.srs_sysinfo
```

The manifest in the repository names a *released* tarball (address and sha256), which is what
Flathub would build. Until the `v3.0.0` tag exists that is a placeholder: the address of the
`v3.0.0` tag and a sum of 64 zeros (there was no 2.7.1 release; the sandbox notice and this packaging
came into 3.0). `build-flatpak.sh` builds a copy whose source is the tarball you give it; a tag
cannot contain the sha256 of its own tarball. After the release, put the tag's sum in `sha256:`
(`curl -sL <url> | sha256sum`), or leave it: only a direct `flatpak-builder` call uses it. The
snap's `grade:` is `stable` since 3.0.0 (the development builds before it had `devel`).

Neither the Flatpak nor the snap contains SRS's GPU service (`srs-burnerd`, a root service): inside
a sandbox SRS Burner shows the card's values and changes nothing (`build-flatpak.sh` fails if
`lib/srs/srs-burnerd` is in the app).

**Flathub and the Snap Store are not set up.** Both need the author's own account and decisions:

- Flathub: read `flatpak/SUBMIT.md` first. Flathub does not accept manifests written with AI help
  (this one was), the app id does not pass Flathub's check as it is, and Flathub may decline
  system utilities. The file lists the honest options, including not going to Flathub.
- Snap Store: `snap/SETUP.md` (account, `snapcraft register`, the `snap-store` environment with a
  required reviewer and the login secret in it, the forum request for the interfaces). The snap recipe has **not been built or run yet**; the first workflow run
  is its first test.

**The workflow's four store jobs have not run yet either.** They were checked for YAML syntax
only. Try them with "Run workflow" on a branch before the next tag (step 6 of
[Making a release](#making-a-release)).

## Checks on every push (CI)

`.github/workflows/ci.yml` (4.2.1) runs on every push to a branch, on every pull request and from the "Run workflow"
button. Tags do not run it (they run `release.yml`). It builds nothing for a release and uploads nothing. Two jobs, each on a
fresh `ubuntu-24.04` runner:

- **Build and headless tests:**
  - `make -B native CFLAGS="-O2 -Werror"`: no compiler warning is allowed.
  - `make check-licence check-items check-guide test-power test-packaging test-reports cpu-cli test-cpu-see test-search
    test-bootcheck test-bootend test-busy test-bench-cmp test-x3d test-bench-colour` (15 make targets).
  - `appstreamcli validate --no-net` on the metainfo.
- **AddressSanitizer + UBSan:** `make test-asan`.

Every step calls `packaging/ci.sh` (`deps`, `build`, `gates`, `asan`). `gates` runs every test even after one fails, so
one run lists every problem; the job then fails and names each failed gate. A gate that had to skip a check (it printed
a line starting with `  skip  `) is not counted as passed: the summary names it as SKIPPED (`15 gates passed, 1 skipped:
make test-bench-colour (1 skipped: no xvfb-run)` instead of `all 16 gates passed`), and when the skipped gate is
`test-bench-colour` the run fails (`make test-bench-colour did not run: the gates are not passed`), because without
xvfb-run the colour test would not have run at all.

**What the tests use.** They run on made-up hardware: `fake-sysfs.so`, made-up `/sys` folders and stand-in programs, with
`SRS_TESTING=1`. Windows open under Xvfb on a private D-Bus bus. A runner has no graphics card, so the Vulkan driver is
**lavapipe** (Mesa's CPU driver, `mesa-vulkan-drivers`). `ci.sh` unsets `VK_LOADER_DRIVERS_DISABLE` so the loader finds it.

**Left out on purpose:**
- tests that need real hardware, a desktop or a window manager (perf-view's xdotool step);
- the load and stress tests;
- the package builds (that is `release.yml`).

**Supply chain:**
- the actions are pinned by full commit SHA (the same `actions/checkout` as `release.yml`);
- `permissions: contents: read`, no secrets, `persist-credentials: false`;
- a newer push to the same branch or pull request cancels the older run.

`zizmor` and `actionlint` report nothing for either workflow.

**On your own PC**, the same run in a fresh container (Docker), as a normal user like the runner:

```
docker run --rm -v "$PWD:/src:ro" ubuntu:24.04 bash -c '
  cp -a /src /work && cd /work && packaging/ci.sh deps && useradd -m ci && chown -R ci /work &&
  su ci -c "cd /work && packaging/ci.sh build && packaging/ci.sh gates"'
```

With **podman** instead of Docker, the container may lack the `/dev/stdin` and `/dev/stderr` links that one
`test-cpu-see` row uses; add them first (`ln -s /proc/self/fd/0 /dev/stdin; ln -s /proc/self/fd/2 /dev/stderr`).

## Fedora Copr

**Status: prepared, not enabled.** No Copr project exists yet. The source has what Copr needs:

- `.copr/Makefile` with the `srpm` target, for Copr's **make_srpm** build method. Copr runs
  `make -f .copr/Makefile srpm outdir=DIR spec=SPEC` in its clone of the repository, as root, in a throw-away Fedora chroot.
- `packaging/copr-srpm.sh` (called by the Makefile) makes the source package the way `build-rpm.sh` does:
  - `git archive` of the commit;
  - the man pages;
  - `rpm/srs-sysinfo.spec`, with the version from `srs.h` and the date from `CHANGELOG.md` written in.

  On the commit of the tag `vVER` the package is `VER-1`. On any other commit it is a snapshot, `VER-0.1.YYYYMMDDgitHASH`,
  which sorts below `VER-1`.
- Copr then builds the binary packages from that SRPM in each chroot and installs the spec's `BuildRequires` there.

To try it on your own PC (needs `git` and `rpmbuild`; the result is the `.src.rpm`):

```
make -f .copr/Makefile srpm outdir=/tmp/srpm
```

**The author's one-time steps** (nothing here is automatic; each needs the author's own accounts):

1. **Account and project.**
   - Make a Fedora account (FAS) at `accounts.fedoraproject.org` and log in to `copr.fedorainfracloud.org` with it.
   - Choose **New Project**. Name: `srs-sysinfo`.
   - Chroots: `fedora-rawhide-x86_64`, `fedora-44-x86_64`, `fedora-43-x86_64`, `fedora-42-x86_64` (44 is the Fedora the
     release workflow builds its `.rpm` on). SRS is x86-64 only: the spec has
     `ExclusiveArch: x86_64`.
   - Description and instructions: copy them from the top of `README.md`.
2. **Build source.** In the project, go to **Packages**, then **New package**, then **SCM**:
   - Package name: `srs-sysinfo`
   - Clone URL: `https://github.com/eugenesflanagin-spec/srs-sysinfo.git`
   - Committish: empty (the default branch)
   - Spec file: `packaging/rpm/srs-sysinfo.spec`
   - Type: git
   - SRPM build method: **make_srpm**
   - Tick the package's **auto-rebuild** option (Copr's documentation: "Make sure the package auto-rebuild option is checked").

   Save, then run **Rebuild** once by hand to check that all four chroots build.
3. **GitHub webhook.**
   - In Copr, open the project's **Settings** tab, then **Integrations**. Copy the GitHub webhook URL:
     `https://copr.fedorainfracloud.org/webhooks/github/<ID>/<UUID>/`.
   - SRS's tags are only a version (`v4.2.1`), not `PKGNAME-VERSION`, so Copr cannot tell from the tag which package to
     build. Add the package name to the end of the URL: `https://copr.fedorainfracloud.org/webhooks/github/<ID>/<UUID>/srs-sysinfo/`.
   - On GitHub, go to the repository's **Settings**, then **Webhooks**, then **Add webhook**:
     - Payload URL: the URL above;
     - Content type: `application/json`;
     - Events: **Let me select individual events**, then tick **Branch or tag creation** (a release tag) and **Pushes**
       (snapshots of each commit; leave this out for release builds only).
   - Push a test tag or commit, then check that a Copr build starts.
4. **Tell users.** Put the line below in the release notes, `README.md` and the User Guide 3.9, in place of "coming",
   with the account name in place of `<owner>`:

   ```
   sudo dnf copr enable <owner>/srs-sysinfo
   sudo dnf install srs-sysinfo
   ```

Copr's own instructions (current wording, screens) are in its user documentation:
`docs.copr.fedorainfracloud.org/user_documentation.html` (sections "make_srpm" and "Webhooks").
The release workflow's own Fedora package (`fedora-44` in `release.yml`) stays as it is. Copr is an extra way to install it.

## Troubleshooting

- **"tag v1.2.0 does not match SRS_VERSION"**: the tag and `srs.h` disagree.
  Delete the tag (`git tag -d v1.2.0; git push origin :refs/tags/v1.2.0`),
  fix `srs.h`, commit, and tag again.
- **"CHANGELOG.md has no '## 1.2.0 - DATE' section"**: add it (step 2) and re-tag as above.
- **A build fails**: open the failed job on the Actions page and read the log of
  the "Build" step, or run `packaging/build-all.sh <distro>` locally and read
  `dist/release-<version>/<distro>/build.log`. Distros update their images
  often, so a package name may have changed in `debian/control` or
  `rpm/srs-sysinfo.spec`.
- **An install test fails**: the log shows lines starting with `FAIL:`. Run it
  locally with `packaging/build-all.sh <distro>` and read `<distro>/test.log`.
- **"release v1.2.0 is already published"**: the workflow never replaces files
  of a published release. Delete the release on GitHub (or `gh release delete
  v1.2.0`, keeping the tag) and re-run the workflow from the Actions page.
  A *draft* left over from a half-finished run is completed automatically.
- **Re-running only the failed jobs** is fine: on the run's page use
  "Re-run failed jobs".
- **The AppImage build fails in "linuxdeploy" or "appimagetool"**: read
  `dist/release-<version>/appimage.log`. A failed sha256 check means a pinned
  download changed: check the release on GitHub before changing the sum.
- **The AppImage test fails**: `appimage-test.log` shows which check failed (`FAIL:`)
  and the GUI's messages. Run one image with a screenshot:
  `packaging/test-appimage.sh -s shots/ path/to.AppImage VER debian:12`.
- **The `flatpak` job fails in "Install flatpak"**: a package name changed on the runner's Ubuntu
  (`flatpak`, `flatpak-builder`, `appstream-compose`). **In the build**: read `build.log` in the
  run's `flatpak` artifact. "bwrap: ... Permission denied" means the runner forbids user
  namespaces; the `sysctl` line in that job is there for this.
- **The `snap` job fails**: read the snapcraft log in the job. The recipe is untested; likely
  places are the `stage-packages` names and the `gnome` extension.
- **The `snap-publish` job waits ("Review pending")**: that is the approval; open the run and
  approve it. **It fails with a login error**: the store login in the environment secret has
  expired or the secret is missing in the `snap-store` environment (`snap/SETUP.md`, steps 3, 4).
- **A test that starts the GUI stops with "refusing to run ... real runtime dir"**: it was started
  with `SRS_TEST_PRIVATE_BUS` already set but without a private `XDG_RUNTIME_DIR`. Start it plainly;
  `tests/private-bus.sh` makes both.
- **The release has no `.flatpak`**: the `flatpak` job failed or is still running. "Re-run failed
  jobs" builds and attaches it; the rest of the release is not touched.
- **Docker permission errors on your PC**: your user must be in the `docker`
  group, or the Docker service is not running (`systemctl start docker`).
