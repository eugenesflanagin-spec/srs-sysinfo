Reset history learns "shutdown finished" and "shutdown hung" (4.3 part B, Task 11). Still read only.

### CHANGELOG (for `## 4.3.0`)

- **Reset history can now tell a shutdown that finished from one that hung.** After a shutdown line, SRS looks for a
  line that says the shutdown finished: a disk unmounted or swap turned off, a final shutdown target reached, or the
  journal stopped. With one, at or after any stop-job timeout, the row is a clean end, certain. Without one, the PC's own
  habit decides.
  - If its earlier shutdowns logged those finishing lines, the row reads "Shutdown started but did not finish". A
    system service whose stop timed out adds "(waiting for <unit>)". With no timeout either, the system froze while
    shutting down.
  - If they never did (systemd at notice level, where a timeout is logged but a good unmount is not), the row stays clean
    and reads "<kind> (no 'finished' line logged)". A stop job that timed out is shown in the row: "<kind> (no 'finished'
    line logged; a stop job timed out: <unit>)".
  - A user session's own timeouts (systemd --user, USER_UNIT=) never count.
  - The summary counts "N where a shutdown did not finish".

### Docs to fold

**docs/SECTIONS/linux-os.md, "Reset history":**

- In **What you see**, `How they ended`: add "or a shutdown that did not finish". In the `How it ended` list, add
  `Shutdown started but did not finish` (with "(waiting for <unit>)" when a system stop job timed out). Say that a clean
  kind can read "<kind> (no 'finished' line logged)", or "<kind> (no 'finished' line logged; a stop job timed out: <unit>)".
- Add to **Unusual values and what they suggest**:
  - *Shutdown started but did not finish (waiting for X.service)*: the PC began to shut down and waited on X until its
    stop timed out. Nothing finished after that, and what ended it is not in the log (often the power or reset button).
    X is the place to look (a service that hangs on stop). This shows only on a PC whose earlier shutdowns logged their
    finishing lines, so a missing one means something.
  - *Shutdown started but did not finish* without a unit: on such a PC, the shutdown was logged and then nothing more, so
    the system froze while shutting down.
  - *Clean power off (no 'finished' line logged)*: the shutdown was logged, but no line after it says it finished. This
    PC's earlier shutdowns never logged one either; many PCs log at a level that leaves those lines out. So it is still
    counted as clean, only less certain.
  - "...; a stop job timed out: X" on such a PC: the timeout is logged, but a good unmount after it would not be, so it is
    no proof of a hang. It is still worth a look at X.
  - A service timeout followed by an unmount line is a finished shutdown, as on the author's PC on 12-19.
- In **Where Linux gets it**, add to the shutdown-line query:
  - `UNIT=umount.target` among the "Reached target" units;
  - systemd's "unit stopped" line 9d1aaa27... with `JOB_TYPE=stop`, counted only for `*.mount` / `*.swap` units, any
    result;
  - "unit failed" d9b373ed... with `UNIT_RESULT=timeout`, counted only with `UNIT=`, the system manager's. A user
    manager's unit (`USER_UNIT=`, such as a container scope at logout) never counts.

  Both lines count only at or after the shutdown line, so a USB stick unmounted during the session or a service that
  timed out earlier does not count. The PC's habit comes from start-ups -2 to -6: did any shutdown there log a finishing
  line?

**docs/USER-GUIDE.md, 6.18 "Reset history", the "How it ended" list:**

- After the *Clean restart* … *Clean shutdown* item, add: "... and then that it finished (a disk unmounted or swap turned
  off, a final shutdown target, or the journal stopped). With no such line after it, on a PC whose earlier shutdowns
  never logged one either, the row adds *(no 'finished' line logged)*, and names a service whose stop timed out if one
  did: still clean, only less certain (many PCs log at a level that leaves those lines out)."
- New item after *Shutdown began, log ran on*: "*Shutdown started but did not finish* - on a PC whose earlier shutdowns
  logged finishing lines, a shutdown line with no finishing line after it. A system service whose stop timed out is named
  (*waiting for X.service*); with none, the system froze while shutting down."
- The summary line can add "N where a shutdown did not finish".

**packaging/man/sysreport-search.1, `resets`:** in "how it ended (...)", add "\fIShutdown started but did not finish\fR
when a shutdown was logged but no line says it finished, on a PC whose earlier shutdowns logged one (a system stop job
that timed out is named)". Also note that a clean end with no finishing line, on a PC that never logs one, reads "(no
'finished' line logged)", and names a stop job that timed out.

(docs/CLI-REFERENCE.md's `resets --boots 3` example is unchanged: C ends with "Journal stopped", so it is still
"Clean restart".)
