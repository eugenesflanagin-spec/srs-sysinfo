/* burnerd_boot.h - srs-burnerd's start-up profile (SRS 3.0, design 2.8, table 2.9 row "start-up replay guards").
 *
 * The user may choose ONE checked profile to be applied again after the PC starts. The service keeps it: the card
 * (PCI address and the four PCI ids), the values (resolved numbers, never a file name), the profile's name (shown
 * only) and who chose it, in its state folder (/var/lib/srs-burnerd/boot-profile, root's only). It is applied:
 *
 *   - NEVER by the service on its own, and never while the PC starts: only when the user who chose it asks
 *     (apply_boot_profile), which SRS does from the user's desktop session after login (an autostart entry that SRS
 *     writes when the start-up profile is turned on and removes when it is turned off), so the desktop is up first;
 *   - at most ONCE per boot; as an ordinary change through every check of the service (the agreement, the limits, the
 *     driver's ranges, the LACT gate WITHOUT "test anyway", no typed confirmation implied: a value past a rated limit
 *     cannot be a start-up value at all, a sleeping card is not woken, an open tuning session holds its card);
 *   - only when these guards pass:
 *       1. LACT: while LACT's service runs, or is enabled to start (a lactd.service link under /etc/systemd/system),
 *          the start-up profile is SKIPPED ("lact-skipped"), never applied with "test anyway";
 *       2. unclean shutdown: the service notes, before its first write of a boot, that it changed a card in this
 *          boot ("tuned", with the boot's id), and notes a clean stop when systemd stops it. A note of an EARLIER boot
 *          without a clean stop means the PC went down without shutting down while SRS had changed a card: the
 *          start-up profile is TURNED OFF (until the user turns it on again) and the reason is shown;
 *       3. a start-up apply that began and never ended (the service noted "applying" before its first write; a
 *          crash, a hang, a hard reset in the middle) TURNS IT OFF too, and so does an apply that failed or a
 *          refusal that will not pass by itself (a value outside the limits now, another card, a value of another
 *          program in the card's table); a refusal that passes (busy, a GPU reset a moment ago, the card asleep,
 *          LACT, another GPU tool) only skips this time;
 *       4. the card: a card whose four PCI ids differ from the record (or no card at that address) is never written:
 *          turned off.
 *   "Checked only" (design 2.8 guard 3) is the client's rule: only a profile that passed SRS's final check can be
 *   chosen (the service cannot see how a value was found); the service refuses a voltage offset deeper than the
 *   suggested floor (-110 mV) and every value that would need a typed confirmation (a power limit above factory, a
 *   clock offset above the suggested cap).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_BOOT_H
#define BURNERD_BOOT_H

#include "burnerd_api.h"
#include "burnerd_req.h"

/* at the service's start (after bs_configure): reads the "tuned" note and the start-up profile; an earlier boot that
   did not stop cleanly while SRS had changed a card, or an apply that never ended, turns the start-up profile off */
void bb_load(void);
/* at a clean stop (systemd's SIGTERM): notes it, so the next boot knows this one shut down cleanly */
void bb_clean_stop(void);
/* bd_write, right before the first write of a change: the card is changed in this boot (written once per boot) */
void bb_note_tuned(void);
/* set_boot_profile / clear_boot_profile / apply_boot_profile */
void bb_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* status: ,"boot_profile":{..}|null,"unclean_shutdown":{..}|null */
void bb_status_json(bd_buf *o, unsigned uid);
/* srs-burnerd --remove: the start-up profile goes with the settings. 0 = gone (or there was none) */
int  bb_remove(void);
/* the fuzz target and the unit test: is text a start-up profile record the service would use? 0 = yes; -1 = no (why) */
int  bb_record_ok(const char *text, char *why, size_t n);
/* tests only: forget what is in memory */
void bb_forget_all(void);

#endif
