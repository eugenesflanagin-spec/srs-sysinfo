How the last start-up ended: where SRS reads it and the one sentence it shows (4.3 part B, Task 13). Still read only.

### CHANGELOG (for `## 4.3.0`)

- **Boot Check says how the last start-up ended, in one plain sentence.** For example: "The last start-up ended
  normally: Plasma's Shut Down at 08:37.", "The last shutdown started at 08:37 but did not finish: the last thing it was
  waiting for was X.service (last entry 08:39:02).", or "The PC lost power or froze: no shutdown was recorded (last entry 14:49:08). A
  power cut, a tripped breaker, a freeze or a hard reset look the same from here." SRS reads srs-root's boot data when it
  belongs to this start-up. Without it, SRS reads the journal as you, which needs an account that may read the system
  journal (the systemd-journal, adm or wheel group). If yours may not, the sentence says so and no notification is sent.
  Times are local: "08:37" for today, "Sat 08:37" for another day.

### Docs to fold

**docs/USER-GUIDE.md, the Boot Check section: a new part, "How the last start-up ended".**

Intro text:

> Boot Check also says how the start-up before this one ended: one sentence at the top of the page, and the same sentence
> in the login notification when it is worth one. SRS reads the boot data that srs-root saved at this start-up (the boot
> unit, or "Run as root"), but only when that data belongs to this start-up. Otherwise SRS reads the journal itself, as
> you; that needs an account that may read the system journal (members of the systemd-journal, adm or wheel group, or
> root). Times are your local time: "08:37" for today, "Sat 08:37" for another day. SRS never claims more than the log
> shows.

Table (one row per class):

| What the sentence says | What it means | Notification at login |
|---|---|---|
| *The last start-up ended normally: Plasma's Shut Down at 08:37.* (or *Plasma's Restart*, *GNOME's Power Off*, *GNOME's Restart*, *systemctl*, *a program (name)*; or just *ended normally at 08:37*) | You (or a program) shut down or restarted the PC, and the log shows the shutdown finished. The name is the program that asked for it, when the log names one. | Only if you turned on notifications for normal endings |
| *The last start-up ended normally at 08:37 (no 'finished' line was logged).* (may add *; a stop job timed out: X.service*) | A shutdown was asked for, but no line says it finished. This PC's earlier shutdowns never logged one either: many PCs log at a level that leaves those lines out. Counted as normal, only less certain. A named service timed out while stopping; worth a look, but not proof of a hang. | Only if you turned on notifications for normal endings |
| *The last shutdown started at 08:37 but did not finish: the last thing it was waiting for was X.service (last entry 08:39:02).* | The PC began to shut down and the last thing it was waiting for was that service, whose stop timed out (the service may already have been killed when the PC stopped); nothing finished after that. Something else ended it, often the power or reset button. The service is the place to look. Shown only on a PC whose earlier shutdowns logged their finishing lines. | Yes |
| *The last shutdown started at 08:37 but did not finish: the PC froze while shutting down (last entry 08:39:02).* | The same, but with no service named: the shutdown was logged and then nothing more. | Yes |
| *The last start-up ended with a kernel panic at 08:37.* | The Linux kernel stopped itself after a serious error (a panic, an Oops or a BUG line near the end), or it left a crash record in pstore. | Yes |
| *The last start-up ended with a hardware error: ...* | The CPU or chipset reported an uncorrected error near the end (a machine check, a rasdaemon record), or the chipset's reset reason names a fault such as a sync flood. The words after the colon are what the log said. | Yes |
| *The graphics card reset at 09:31; settings on the card may be back to defaults.* | The graphics driver reset the card near the end of that start-up. A card reset can undo an overclock or undervolt, so check your GPU tool's settings. | Yes |
| *The last start-up was reset by a watchdog.* | A watchdog restarted the PC: the kernel's hard-lockup watchdog, or the chipset's hardware watchdog timer. | Yes |
| *The PC lost power or froze: no shutdown was recorded (last entry 14:49:08). A power cut, a tripped breaker, a freeze or a hard reset look the same from here.* | The log just stops, with no shutdown before it. SRS cannot tell which of these it was, so it does not guess. | Yes |
| *How the last start-up ended is not known: ...* | SRS could not tell. The words after the colon say why: for example *your account cannot read the system journal*, *the journal keeps only this start-up*, or *boot data not collected*. | No |

**docs/USER-GUIDE.md, the same part, a note under the table:**

> When srs-root's boot data is from an earlier start-up (the boot unit did not run this time), SRS does not use it and
> reads the journal as you instead. Reading the journal as you can take a while on a large journal. SRS reads each part
> with a time limit, and only the newest lines of the previous start-up.
