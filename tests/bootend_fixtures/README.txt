Made-up journals for tests/bootend_unit.c (SRS 4.3, how the last start-up ended). Every boot ID, host (MYPC), user (MYUSER)
and line here is made up.

<case>/boot-check/   srs-root's boot-check files (the root cache's layout); <case>/dmesg.txt this start-up's kernel lines
live_*/              be_from_live's stand-in data: files that win over a case's (see journalctl-standin.sh)
                       live_habit_done   start-ups -3 .. 0; -2's shutdown logged a good unmount after it (this PC's habit: 1)
                       live_habit_early  the same, but -2's only unmount came before its shutdown line (habit: 0)
                       live_habit_failed_mix  start-ups -6 .. 0; -6 .. -2 logged 0, 0, 3, 4, 4 "Failed unmounting" lines after
                                         their shutdown lines and no line that proves a good shutdown is logged (habit: 0);
                                         -1 is an ordinary power off: a shutdown line and nothing after it
                       live_habit_one_done    the same, and -4 logged one good unmount (JOB_RESULT=done) too (habit: 1)
                       live_journal_stop_only -1 ended with journald's final "Journal stopped" alone (no shutdown line)
                       live_no_access    the user's own journal only: no kernel lines, no system lines
journalctl-standin.sh  the stand-in journalctl (SRS_TEST_RESETS_JOURNALCTL), answers by its arguments

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
