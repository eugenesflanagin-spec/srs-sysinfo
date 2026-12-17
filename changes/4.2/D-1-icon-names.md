Separate icon names for the companion menu entries (4.2 part D), so an icon theme can draw each one differently.
Design: a short design the author approved (2026-12-14, after an EndeavourOS user asked a Plasma icon theme's designer for
SRS icons and noted that the companion entries all share one icon).

### Changed

- **The menu entries SRS Benchmark, SRS Stress & Burnin and SRS Full System Report have icon names of their own:**
  `srs-benchmark.desktop` says `Icon=srs-benchmark`, `srs-burnin.desktop` `Icon=srs-burnin` and `srs-sysreport.desktop`
  `Icon=srs-sysreport` (all three said `Icon=srs`). An icon theme can now give each entry its own picture. The main entry
  SRS System Information keeps `Icon=srs`; SRS User Guide (PDF) keeps the theme's `application-pdf`.
- **Nothing looks different without such a theme.** The packages and both Makefile installs (`make install-system`,
  `make install`) put `srs-benchmark.png`, `srs-burnin.png` and `srs-sysreport.png` in
  `share/icons/hicolor/256x256/apps/` next to `srs.png`, each as a link to `srs.png` (the same picture). No new artwork;
  the main icon and the AppStream icon are unchanged.
- **Packages:** Arch, Debian / Ubuntu and the generic tarball get the three links through `make install-system`; the
  Fedora / openSUSE package lists them in its file list (`packaging/rpm/srs-sysinfo.spec`). Removing the package removes
  them with the rest; the icon cache is refreshed by the system's own package hooks, as for `srs.png`.
- **Flatpak, snap and AppImage are unchanged:** they have only the main menu entry (the others are actions of it), so they
  drop the three links together with the companion entries. In the Flatpak they would otherwise point nowhere once
  `rename-icon` has renamed `srs.png` to the app id.

### Tests

- **`tests/menu-icons-test.sh` (`make test-menu-icons`)**: installs with `make install-system DESTDIR=<scratch folder>`
  and checks every installed menu entry: the expected `Icon=` name, that it is a theme-standard name (`application-pdf`)
  or an icon SRS installed in hicolor (a link must be a relative link to a file in the same folder), no two entries
  sharing a name other than `srs`, and `desktop-file-validate`. It also runs the icon lines of the user install
  (`make install`) with `PREFIX=<scratch folder>`, and checks that the RPM's file list names every installed icon and that
  the Flatpak manifest, the snap recipe and the AppImage build script name each companion icon where they remove its
  entry (a text check: those builds run only in their containers). It never installs into `/usr` or the home
  folder.
- **The container package test (`packaging/test.sh`)** also checks that each installed menu entry's icon is in
  `/usr/share/icons/hicolor/256x256/apps` (or is `application-pdf`).
