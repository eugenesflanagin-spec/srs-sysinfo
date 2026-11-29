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
and checked by `test.sh` (programs start, version is right, user guide is
installed, menu entries are valid, the GPU service `srs-burnerd` is installed but
not switched on, and removing the package runs its hook without an error). The AppImage is built in an Ubuntu 22.04
container and started in fresh Debian 12 and Fedora 44 containers (see
[The AppImage](#the-appimage) below).

## Making a release

1. **Set the version.** Change `SRS_VERSION` in `srs.h` (for example to `1.2.0`).
   That is the only place the version is written. The Debian changelog, the
   RPM spec and the man pages get it automatically at build time.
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
   **For 3.0.0 also** (places that name the development version 2.99.x or say
   "unreleased" on purpose until then): remove the 2.99.x paragraph under the
   CHANGELOG heading; re-paste the `--version` transcript and the JSON example in
   `docs/CLI-REFERENCE.md` and the version line in `docs/SECTIONS/tools.md`
   (they show 2.99.0); add the 3.0.0 `<release>` entry to the AppStream
   metainfo; set the Flatpak manifest's source (tag and sum, now a placeholder)
   and the snap's grade (`devel` now); keep the README's `.flatpak` promise only
   if that workflow job has run once; decide on the older sample output that shows
   V2.6.0 (the saved-report example in `docs/USER-GUIDE.md`, two in `docs/CLI-REFERENCE.md`, three
   in `docs/SECTIONS/srs-items.md`, one in `docs/SECTIONS/tools.md`): re-paste it
   from 3.0.0 or leave it on purpose as an example; then `make guide` for the PDF
   and HTML. The man pages get the version and month at build time.
4. **Commit and push** to `main`.
5. **Push the tag:**
   ```sh
   git tag v1.2.0
   git push origin v1.2.0
   ```
6. **Watch it run:** on GitHub, open the **Actions** tab and click the
   "Release packages" run (or `gh run watch`). It takes about 10 to 15 minutes.
   If the tag does not match `SRS_VERSION`, it stops in the first step.
7. **Check the release** on the **Releases** page: 5 packages, the
   `-linux-x86_64.tar.gz`, the `-x86_64.AppImage` and its `.AppImage.zsync`,
   `SRS-User-Guide.pdf` and `SHA256SUMS` (10 files).
   The release is only created if every build and every install test passed.
   A few minutes later the `flatpak-release` job adds two more files, `-x86_64.flatpak` and its
   `.flatpak.sha256` (12 files then; `SHA256SUMS` lists only the first 9). If the `flatpak` job
   failed, the release is complete without them and the run shows red.
8. **Update the AUR package** (`~/aur/srs-sysinfo`; the workflow does not touch
   the AUR). `packaging/arch/PKGBUILD` is the CI copy of the AUR file: everything
   except `source=`, `pkgver` and the checksum must be the same. Since 3.0 that is
   more than a new `pkgver`:
   - copy the changed lines of `packaging/arch/PKGBUILD` into the AUR `PKGBUILD`:
     the `license=` array (`'GPL-3.0-or-later' 'MIT' '0BSD' 'CC-BY-4.0'`), the
     `optdepends` texts (polkit and the GPU service), `install=srs-sysinfo.install`
     and the `package()` lines (all five man pages with their version stamp, `CREDITS.md`);
   - copy `packaging/arch/srs-sysinfo.install` into `~/aur/srs-sysinfo/` and
     `git add` it: without it, removing the package would leave the GPU service's
     socket switched on and its settings and NVIDIA drop-in behind;
   - set the new `pkgver` and `pkgrel=1`, run `updpkgsums`, then
     `makepkg --printsrcinfo > .SRCINFO`;
   - before you push, check `.SRCINFO`: it must say `license = GPL-3.0-or-later`
     and `install = srs-sysinfo.install`, and `git status` must list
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
| `make-tarball.sh`, `INSTALL.txt.in` | The generic Linux tarball and its INSTALL.txt |
| `build-appimage.sh` | The AppImage and its `.zsync` (Ubuntu 22.04 container, pinned tools) |
| `test-appimage.sh` | Starts the AppImage in fresh containers of other distros (CLI + window under Xvfb) |
| `appimage/AppRun` | The AppImage's start script (GUI, or the command-line programs by name) |
| `appimage/*.metainfo.xml` | AppStream metadata (name, description, screenshots) for software centres |
| `appimage/SUBMIT.md` | Ready-made text for listing the AppImage in AppImageHub and AM |
| `build-flatpak.sh` | The Flatpak bundle and its `.sha256`, from the manifest in `flatpak/` (flatpak-builder, no Docker) |
| `flatpak/*.yml`, `flatpak/flathub.json` | The Flatpak manifest (permissions with their reasons) and the "x86-64 only" note for Flathub |
| `flatpak/SUBMIT.md` | Where SRS stands with Flathub, the permissions, what is limited in the sandbox |
| `snap/SETUP.md` | The owner's one-time steps for the Snap Store (the recipe itself is `snap/snapcraft.yaml` in the top folder) |
| `release-info.sh` | Reads the version, checks the tag, prints the release notes |
| `lib-version.sh` | Writes the version into the Debian changelog, spec and man pages |
| `build-all.sh` | Runs all of the above on your PC |
| `arch/PKGBUILD`, `arch/makepkg.conf` | Arch build (a copy of the AUR PKGBUILD that builds from the local source) with generic x86-64 flags |
| `debian/`, `rpm/`, `man/` | Debian/Ubuntu and Fedora/openSUSE packaging, man pages (`debian/srs-sysinfo.prerm` and `.postrm`, `arch/srs-sysinfo.install` and the spec's `%preun` switch SRS's GPU service off when the package is removed; `apt purge` also deletes its folders) |
| `release-notes/` | Release notes per tag |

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
   The boot-time unit and the extra menu entries are left out; the man pages,
   the user guide (PDF + HTML), the icon, `srs-gui.desktop` and the AppStream
   file `appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml` go in.
2. `pci.ids`, `usb.ids` and `pnp.ids` from the hwdata project (pinned) go into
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
| `flatpak` | every run | `build-flatpak.sh`: builds the manifest from this run's source tarball, starts `sysreport-search --version` inside the sandbox, checks the files, makes `srs-sysinfo-VER-x86_64.flatpak` |
| `flatpak-release` | version tags, after `release` | `gh release upload`: adds the bundle and its `.sha256` to the GitHub release |
| `snap` | every run | `snapcore/action-build`: builds `snap/snapcraft.yaml` with snapcraft; the `.snap` is the run's `snap` artifact |
| `snap-publish` | version tags, after `release`, **only** with the repository variable `SNAP_PUBLISH` = `true` and after a person approved the run (environment `snap-store`) | uploads the snap to the Snap Store's **edge** channel (fixed in the workflow, no variable changes it); stable is a manual `snapcraft release`. Otherwise the job is skipped |

**The Flatpak on your own PC** (needs `flatpak` and `flatpak-builder`; the GNOME runtime and SDK,
about 1 GB, are installed for your user from Flathub the first time):

```sh
VER=$(packaging/release-info.sh version)                                 # 2.99.x on the 3.0 development line
git archive --format=tar.gz --prefix=srs-sysinfo-$VER/ -o /tmp/srs-sysinfo-$VER.tar.gz HEAD
packaging/build-flatpak.sh /tmp/srs-sysinfo-$VER.tar.gz out/flatpak     # out/flatpak: new, empty, or from an earlier run
flatpak install --user out/flatpak/srs-sysinfo-$VER-x86_64.flatpak      # the version is the tarball's
flatpak run io.github.eugenesflanagin_spec.srs_sysinfo
```

The manifest in the repository names a *released* tarball (address and sha256), which is what
Flathub would build. On the 3.0 development line that is a placeholder, **set at the 3.0
release**: the address of the `v3.0.0` tag and a sum of 64 zeros (there was no 2.7.1 release; the
sandbox notice and this packaging came into 3.0). `build-flatpak.sh` builds a copy whose source is
the tarball you give it; a tag cannot contain the sha256 of its own tarball. After the release, put
the tag's sum in `sha256:` (`curl -sL <url> | sha256sum`), or leave it: only a direct
`flatpak-builder` call uses it. The snap's `grade:` is `devel` until then (`stable` at 3.0.0).

Neither the Flatpak nor the snap contains SRS's GPU service (`srs-burnerd`, a root service): inside
a sandbox SRS Burner shows the card's values and changes nothing (`build-flatpak.sh` fails if
`lib/srs/srs-burnerd` is in the app).

**Flathub and the Snap Store are not set up.** Both need the owner's own account and decisions:

- Flathub: read `flatpak/SUBMIT.md` first. Flathub does not accept manifests written with AI help
  (this one was), the app id does not pass Flathub's check as it is, and Flathub may decline
  system utilities. The file lists the honest options, including not going to Flathub.
- Snap Store: `snap/SETUP.md` (account, `snapcraft register`, the `snap-store` environment with a
  required reviewer and the login secret in it, the forum request for the interfaces). The snap recipe has **not been built or run yet**; the first workflow run
  is its first test.

**The workflow's four store jobs have not run yet either.** They were checked for YAML syntax
only. Try them with "Run workflow" on a branch before the next tag.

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
