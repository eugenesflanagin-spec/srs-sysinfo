Report a Problem (4.2 part C): a way from SRS to the GitHub report forms, with the two hints that make a report useful.
Design: a short design the author approved (2026-12-14, after SRS was posted on the Garuda forum).

### Added

- **Report a Problem... (4.2 part C)** in the main window's Menu (between User Guide and About SRS), with a button on the
  About tab and on the classic About panel. A short window comes first: it says that GitHub's report-form page opens (a
  free GitHub account is needed to send a form) and that SRS sends nothing itself, and what the form asks for - the SRS
  version and, if you can, a saved report (Menu -> Save Report..., with Menu -> Options -> Redact on, hides serial numbers, MAC addresses
  and your PC's name; IP addresses, Wi-Fi names and folder paths, which can hold your user name, are not hidden). It shows the version line, with **Copy version** (the
  window stays open), **Cancel** and **Open the report form**, which opens
  `https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose` in the web browser the way the guide is opened
  (`xdg-open` with the desktop's own environment, also from the AppImage). Nothing about the PC is ever added to the address.
  The About tab's button has no Alt+letter (every letter of it is taken on the tab bar); the classic Menu has no free letter,
  so the entry is not there (the classic About panel has the button).
- **`sysreport-search --report-issue`** (also `srs-gui --report-issue`): prints the same address, the version line and the
  command that saves a redacted report. It only prints; it opens and sends nothing.
- **GitHub issue forms:** "Bug report" gets an optional **Saved SRS report (redacted)** box (shown as plain text; a report
  too long for it goes into "What happened?" as a file), with how to make one in the window and on the command line. "My
  hardware shows something wrong" keeps its one required report box under that name and now also says how in the window
  (Menu -> Save All Items with Options -> Redact). A `config.yml` keeps blank issues for anything else.
- `--version` and the new line share one helper (`srs_version_line`), so the version line Copy version gives is always
  `--version`'s first line. Tests: `make test-report-problem` (`tests/report-issue-test.sh`: the command line and the issue
  forms - valid YAML, the report box, version placeholders that follow `srs.h`; `tests/report-problem-gui-test.sh`: the
  Menu entry, both buttons and the dialog under Xvfb on a private bus, the address written to a file with `SRS_TESTING=1`,
  never opened - with `SRS_TESTING=1` and no such file SRS opens nothing at all).

### Decisions within the design

- **hardware_wrong.yml has one report box, not two.** It already had a required report box ("drag srs-report.txt here");
  a second, optional one would have asked for the same file twice. That box now carries the design's label and the window's
  way too, and stays required. No `render: text` on it: GitHub accepts no attached file in a rendered box, and a report with
  every item (about 52,000 lines) is far longer than an issue can hold as text. The new box in bug_report.yml has
  `render: text` as designed and says to attach a long report to "What happened?".
- **config.yml has no contact link:** the README had no support section to link to. The README now has a short
  "Reporting a problem" section; a contact link to it can be added later if wanted.
- **The version placeholders stayed at 4.1.0** until the version bump at release prep (now 4.2.0); `tests/report-issue-test.sh` fails
  if they do not follow `srs.h` - but only when `make test-report-problem` is run, so run it after the bump (it is not
  in the release workflow).
- **The address opens through `srs_open_url` in guide.c** (the guide's own way: `xdg-open`, detached, with the desktop's
  environment restored inside the AppImage), not GLib's launcher, which would hand the AppImage's libraries to the browser.
- **Placement:** the main window's Menu between User Guide and About SRS (Alt+P), the About tab's tab bar (no Alt+letter)
  and the classic About panel's button row (Alt+P; that row was Help's, now About has its own). Not in the classic Menu:
  only j, q and z are free there.

### Not done (the author's call)

- `--open` for `--report-issue` (the design allowed printing only).
- A screenshot of the dialog for the guide.
- The guide PDF / HTML are rebuilt after the 4.2 merge, not on this branch.
