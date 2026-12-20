Boot Check: srs-gui's page and its Overview row (4.3 part A, Task 9). Read only on the hardware.

### CHANGELOG (for `## 4.3.0`)

- **New: the Boot Check page in srs-gui** (Operating system > Boot Check; the notification's **Open Boot Check** opens
  it, as does `srs-gui --gui-open=bootcheck`). How the last start-up ended (its last warnings fold out), what changed
  since your good settings as a table (Setting, Good settings, This start-up, **Keep**), what changed since the previous
  start-up, and everything this start-up has. **These are my good settings** (**Mark as my good settings?** while there
  are none) and **Keep** store this start-up and mark it, with the same sentences as `sysreport-search boot-check
  --accept` / `--keep`; marking is refused while only the ending is known. When srs-root's data arrives after the page
  was read, the buttons read it as they store, so it is not left out. **Show older boots...** compares any stored
  start-up with the one before it. Two options: **Also tell me after a normal shutdown** and **Also tell me about kernel
  and boot-option changes**. When **Refresh root data at boot** is off, the page says what that leaves out.
- Opening the page stores nothing, makes no folder and never counts as being told; its reading runs in the background
  (up to a minute when the system journal has to be read) and the buttons wait for it. Identifiers are masked; boot IDs
  are never shown.
- **The Overview's "Is my PC OK?" list has a Boot Check line** once this start-up is stored and good settings are
  marked: "No changes" or "N settings changed since your good settings", and whether the last start-up ended normally
  (without good settings, only when it did not). It uses only what is stored.
- The command line, the `[bootcheck]` report item and the page now share one copy of the reading and the sentences.

### Release notes

- Boot Check has its own page in srs-gui, and a line on the Overview. It has been tested on made-up start-ups only; on
  hardware the author has not tried it may have bugs: please report them.
