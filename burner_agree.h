/* burner_agree.h - SRS Burner's one-time GPU tuning agreement (design 4.3): ONE text, shown by the window's "Unlock GPU
 * tuning..." dialog, by "sysreport-search burner agree" and by "srs-burnerd --setup" / "--agreement".
 *
 * Two acceptances use it, kept apart on purpose:
 *   - the user's own, per user, in SRSDEF.ini ("GPU Tuning Agreement = <version>, <date>"): the window and the command
 *     line show no tuning control until it is there (gpu_tune.c gtune_agreement_get / _set);
 *   - the administrator's, in srs-burnerd's settings file ("agreement = <version>", written only by pkexec srs-burnerd
 *     --setup --accept-agreement=<version>): without it the service refuses every write ("no-agreement").
 * A changed text gets a new version number, and both are asked again. The text is frozen at version 1 as of the phase 4
 * review (nothing with an older wording was released): any later change of its words bumps BURNER_AGREEMENT_VERSION.
 *
 * Text only: no code, no I/O.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_AGREE_H
#define BURNER_AGREE_H

#include <stddef.h>

#define BURNER_AGREEMENT_VERSION 1
/* the administrator's option, built from the version above (now "--accept-agreement=1"), for every text that names it */
#define BURNER_STR_(x) #x
#define BURNER_STR(x) BURNER_STR_(x)
#define BURNER_ACCEPT_OPT "--accept-agreement=" BURNER_STR(BURNER_AGREEMENT_VERSION)
#define BURNER_AGREEMENT_TITLE "GPU tuning is at your own risk"
#define BURNER_AGREEMENT_WORDS "I ACCEPT"      /* what the user types to unlock (design 4.3, owner's answer 13) */

/* the paragraphs: a bold lead-in (may be "") and the text. NULL-terminated. Only in the two files that show it (they
   define BURNER_AGREE_TEXT first): gpu_tune.c (gtune_agreement_par, for the window and the CLI) and srs_burnerd.c */
#ifdef BURNER_AGREE_TEXT
static const struct { const char *head, *text; } burner_agreement[] = {
    { "", "These controls change how your graphics card runs: its voltage, its clock speeds, its fans and how much power "
          "it may draw." },
    { "What can go wrong.", "The screen can freeze, programs and games can crash, the PC can restart, and unsaved work can "
          "be lost. Results of calculations can be wrong without any error message. A raised power limit, or any setting "
          "that makes the card draw more power or run hotter, can overheat or permanently damage the graphics card, its "
          "power cables and connectors, and the power supply." },
    { "Warranty.", "The maker of your card may refuse warranty for damage caused by running it outside its factory "
          "settings." },
    { "Your responsibility.", "SRS is free software and comes with no warranty of any kind (GNU General Public License "
          "version 3, sections 15 and 16). You decide to use these controls, and you alone are responsible for what "
          "happens." },
    { "How to undo.", "Nothing changes until you press Apply. \"Go back to factory settings\" asks the card's driver for "
          "its own defaults. \"Go back to how it was\" puts back the values the card had right before SRS's first change "
          "since the PC started: until SRS has made a change there is nothing to go back to, and a value outside SRS's "
          "limits (for example an undervolt deeper than SRS's floor that another program set) cannot be put back. While "
          "LACT runs, SRS's GPU service refuses both, unless the administrator allowed tests while LACT runs. Switching "
          "the PC fully off and on returns the card to factory settings, unless you chose a start-up profile or another "
          "program (such as LACT) applies its own." },
    { NULL, NULL }
};
#endif

#endif
