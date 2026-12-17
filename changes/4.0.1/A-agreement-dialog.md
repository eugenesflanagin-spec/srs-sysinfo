### Fixed

- **The agreement window fits the screen.** The CPU agreement (the first Apply in CPU Tuning, and the CO Search tab) was
  about 1,090 pixels tall and did not scroll, so on a 1080-pixel screen its **Cancel** and **Unlock CPU changes** buttons sat
  below the bottom edge, and on a 768- or 900-pixel screen the tick box and the `I ACCEPT` field too (a known limit of
  4.0.0). Now the agreement's text scrolls (up and down only) and is never taller than the screen the SRS window is on
  allows; the tick box, the field and the buttons stay below the text, always in view. A scroll bar shows when the text
  does not fit, and Page Up / Page Down scroll it from anywhere in the window. On a screen tall enough for all of it the
  window looks as before, with no scroll bar. The GPU tuning agreement (**Unlock GPU tuning...**) uses the same window and
  is fixed too. Nothing else changes: **Cancel** is still the default, Escape still cancels, and Enter in the field still
  goes ahead only when the box is ticked and `I ACCEPT` is typed.
- A clean build again with `-O3 -march=znver4`, LTO and `_FORTIFY_SOURCE=3` (the author's PC's packaging flags): the one
  "may be used uninitialized" warning (the Curve Optimizer page of CPU Tuning, a false alarm) is gone. Nothing changes in
  what SRS does.
