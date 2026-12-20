Boot Check: the Options switch and the login autostart entry (4.3 part A, Task 10). Read only on the hardware.

### CHANGELOG (for `## 4.3.0`)

- **New option: Options > Check each boot and tell me what changed.** Ticked, SRS writes
  `~/.config/autostart/srs-boot-check.desktop`, which runs Boot Check's login check (`sysreport-search boot-check
  --notify`) at login (GNOME waits about 20 seconds first); in the AppImage the entry starts the AppImage file with the
  same arguments. The entry is hidden from the application menus. Unticking removes it. The choice is saved as
  `Boot Check At Login` in `~/.config/srs/SRSDEF.ini`.
- While the option has never been set (a new install, or the first start of 4.3 after an update), it comes on by itself
  the first time SRS starts with **Refresh root data at boot** on, or when that option is turned on. After that SRS
  keeps your choice and never writes the entry back by itself, also when you delete the file by hand. Without the boot
  unit it stays off until you tick it.
- Inside a Flatpak or Snap sandbox the option is greyed out ("needs a session with root data") and nothing is written.

### Release notes

- Boot Check can run at each login and tell you, in one notification, what changed since your good settings: Options >
  Check each boot and tell me what changed. It comes on by itself only where Refresh root data at boot is on, also after
  an update from an older SRS. It has been tested with made-up start-ups only; on hardware the author has not tried it
  may have bugs: please report them.
