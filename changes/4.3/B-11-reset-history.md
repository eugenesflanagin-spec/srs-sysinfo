Reset history learns "shutdown finished" and "shutdown hung" (4.3 part B, Task 11). Still read only.

### CHANGELOG (for `## 4.3.0`)

- **Reset history can now tell a shutdown that finished from one that hung.** A clean row now needs the shutdown to have
  finished. After the shutdown line, SRS looks for a disk unmounted or swap turned off, a final shutdown target reached, or
  the journal stopped. A shutdown line followed by a service whose stop timed out, with nothing finished after it, reads
  "Shutdown started but did not finish (waiting for <unit>)". On a PC whose earlier shutdowns logged those finishing lines,
  a shutdown line with nothing at all after it reads the same, without a unit: the system froze while shutting down. On a
  PC that never logs them (systemd at notice level), it stays clean and reads "<kind> (no 'finished' line logged)". The
  summary counts "N where a shutdown did not finish".

### Docs to fold

**docs/SECTIONS/linux-os.md, "Reset history":**

- In **What you see**, `How they ended`: add "or a shutdown that did not finish". In the `How it ended` list, add
  `Shutdown started but did not finish` (with "(waiting for <unit>)" when a stop job timed out), and say that a clean kind
  can read "<kind> (no 'finished' line logged)".
- Add to **Unusual values and what they suggest**: *Shutdown started but did not finish (waiting for X.service)*: the PC
  began to shut down and then waited on X until its stop timed out. Nothing finished after that, and what ended it is
  not in the log (often the power or reset button). X is the place to look (a service that hangs on stop). Without a unit: the shutdown was logged
  and then nothing more, though this PC's earlier shutdowns logged their finishing lines, so the system froze while
  shutting down. *Clean power off (no 'finished' line logged)*: the shutdown was logged but no line after it says it
  finished. Many PCs log at a level that leaves those lines out, so this is still counted as clean, only less certain.
  A service timeout followed by an unmount line is a finished shutdown, as on the author's PC on 12-19.
- In **Where Linux gets it**, add to the shutdown-line query: `UNIT=umount.target` among the "Reached target" units, plus
  systemd's "unit stopped" line 9d1aaa27... with `JOB_TYPE=stop` (counted only for `*.mount` / `*.swap` units, any
  result) and "unit failed" d9b373ed... with `UNIT_RESULT=timeout`. Both lines count only at or after the shutdown line,
  so a USB stick unmounted during the session or a service that timed out earlier does not count. The PC's habit comes
  from start-ups -2 to -6: did any shutdown there log a finishing line?

**docs/USER-GUIDE.md, 6.18 "Reset history", the "How it ended" list:**

- After the *Clean restart* … *Clean shutdown* item, add: "... and then that it finished (a disk unmounted or swap turned
  off, a final shutdown target, or the journal stopped). With no such line after it the row adds *(no 'finished' line
  logged)*: still clean, only less certain (many PCs log at a level that leaves those lines out)."
- New item after *Shutdown began, log ran on*: "*Shutdown started but did not finish* - a shutdown line, then a service
  whose stop timed out with nothing finishing after it (*waiting for X.service* names it), or - on a PC whose earlier
  shutdowns logged finishing lines - nothing at all after the request (the system froze while shutting down)."
- The summary line can add "N where a shutdown did not finish".

**packaging/man/sysreport-search.1, `resets`:** in "how it ended (...)", add "\fIShutdown started but did not finish\fR
when a shutdown was logged but did not complete (a stop job that timed out, or nothing after the request on a PC that
normally logs its shutdown's end)", and note that a clean end with no finishing line reads "(no 'finished' line logged)".

(docs/CLI-REFERENCE.md's `resets --boots 3` example is unchanged: C ends with "Journal stopped", so it is still
"Clean restart".)
