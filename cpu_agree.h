/* cpu_agree.h - SRS's CPU agreement (3.3, 4.0 chain A, Task 6): ONE text, shown by "srs-burnerd --cpu-agreement"
 * and "srs-burnerd --setup" and, from the later tasks, by the CO Search window. It mirrors burner_agree.h (the GPU agreement).
 *
 * APPROVED: the owner approved these words as version 1 on 2026-12-08 (plan 3.3, Task 16 Step 0, owner Q2 / F27). They are
 * frozen: any change of the words bumps CPU_AGREEMENT_VERSION, and every user and administrator then accepts again.
 * (owner ruling 2026-12-10, 4.0 release) a FACTUAL update of what was checked on the real PC (the "Tested on one PC." paragraph,
 * after the owner's CPU-write checks on the Ryzen 7 7800X3D) is not a new agreement: acceptance is keyed to the version number
 * only (SRSDEF.ini and cpu.conf keep the number, never the text), so it stays version 2 and nobody accepts again.
 * (owner approved 2026-12-11, 4.0 release) the same holds for the "What was tested." paragraph: it now names what ran on the
 * Ryzen 7 7800X3D and what only on made-up hardware (the owner's real-hardware checks of 2026-12-10); still version 2.
 *
 * Two acceptances use it, kept apart on purpose, as the GPU agreement's two:
 *   - the user's own, per user, in SRSDEF.ini (written by the CO Search window, a later task);
 *   - the administrator's, in /etc/srs-burner/cpu.conf ("cpu_agreement = <version>", written only by pkexec srs-burnerd
 *     --setup --accept-cpu-agreement=<version>): without it the service refuses every CPU write.
 * Accepting it switches NOTHING off (the GPU set-up stops Tux Burner's service; this one stops no program: you stop other
 * SMU programs yourself - the window warns you if one runs).
 *
 * The version lives here and nowhere else: srs_burnerd.c checks it against BD_CPU_AGREEMENT_VERSION (burnerd_api.h), and every
 * text that names the option is built from CPU_ACCEPT_OPT, never typed with a number.
 *
 * Text only: no code, no I/O.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef CPU_AGREE_H
#define CPU_AGREE_H

#define CPU_AGREEMENT_VERSION 2
#define CPU_STR_(x) #x
#define CPU_STR(x) CPU_STR_(x)
/* the administrator's option, built from the version above, for every text that names it */
#define CPU_ACCEPT_OPT "--accept-cpu-agreement=" CPU_STR(CPU_AGREEMENT_VERSION)
/* (owner 2026-12-10) the title names the CPU's settings (the agreement covers the limits, boost, EPP and highest clocks too since version 2);
   text only: acceptance is keyed to the version number, so it stays version 2 and nobody accepts again */
#define CPU_AGREEMENT_TITLE "Changing the CPU's settings is at your own risk"
#define CPU_AGREEMENT_WORDS "I ACCEPT"      /* what the user types to unlock */

/* the paragraphs: a bold lead-in (may be "") and the text. NULL-terminated. Only in the files that show it (they define
   CPU_AGREE_TEXT first) */
#ifdef CPU_AGREE_TEXT
static const struct { const char *head, *text; } cpu_agreement[] = {
    { "", "The CO Search changes the Curve Optimizer (CO) of your processor, core by core, through its "
          "System Management Unit (SMU), to find how far each core can be undervolted. The change lasts until it is undone or "
          "the PC restarts." },
    { "What can go wrong.", "A core that gets too little voltage can make programs crash, freeze the PC or restart it, and "
          "unsaved work can be lost. Data being written to a disk at that moment can be damaged. Results of calculations can be "
          "wrong without any error message. A value that passes SRS's tests can still fail under another load, on another day, "
          "or when the processor is hotter." },
    { "Warranty.", "The maker of your processor or motherboard may refuse warranty for damage or faults caused by running the "
          "processor outside its factory settings." },
    { "Your responsibility.", "SRS is free software and comes with no warranty of any kind (GNU General Public License "
          "version 3, sections 15 and 16). You decide to use this, and you alone are responsible for what happens. Other "
          "programs that change the same processor settings can disturb a search: stop them yourself first; SRS warns you "
          "when it sees one running, and it leaves the choice to you." },
    { "How to undo.", "When a search ends, or the SRS window it was started from closes, SRS's service puts every core back to "
          "the value it had when the search began. If a value cannot be put back as it was, SRS says so. Nothing is kept "
          "across a restart: a full restart of the PC brings back the values of your BIOS." },
    { "Tested on one PC.", "Reading the CO and changing it were checked by its author on one PC (a Ryzen 7 7800X3D): one core "
          "moved one step and back, and several cores set by hand, each read back and put back to its start value at the end. A "
          "full search of all cores has not yet run there. SRS writes only to "
          "the processors it knows how to write to, and shows the others read-only. Yours may behave differently." },
    /* ==== chain D (4.0 CPU writes, Task 5): version 2 widens the text. The paragraphs below are appended; the owner approves the
       whole text at step D-1. No paragraph about fans. ==== */
    { "What this covers from version 2.", "Besides the Curve Optimizer, this agreement now covers the other CPU controls SRS can "
          "change: Curve Optimizer values you set by hand, the power, current and temperature limits (PPT, TDC, EDC and Tctl), "
          "boost on or off, the energy preference, the highest clock the CPU may use, and saved profiles of these. They change "
          "how your processor behaves, through the same System Management Unit (SMU) and the same Linux settings files. An "
          "acceptance of the older text (version 1) does not cover them: you accept this text again." },
    { "Limits and boost.", "A lower limit makes the CPU slower, because it has less power, current or heat to work with. A "
          "higher limit lets it use more, and that makes more heat: a cooler that cannot keep up makes the CPU slow itself down "
          "or, in the worst case, switch the PC off to protect itself. SRS never raises a voltage, a boost clock or the scalar. "
          "Switching boost off or setting a lower highest clock only makes the CPU slower." },
    { "Back after a restart.", "After a full restart of the PC (switched off, or a reset that restarts the processor) the power, "
          "current and temperature limits and the Curve Optimizer are the ones your BIOS sets. A restart that does not reset the "
          "processor (kexec or a soft reboot) does not bring them back. Boost, the energy preference and the highest clock are "
          "kept by Linux, so after a restart they are what Linux and your own start-up settings or tools give them. SRS's service "
          "also puts the start values back when the session ends or the SRS window closes; if a value cannot be put back, SRS "
          "says so." },
    { "Profiles.", "A saved profile is applied only when you press Apply. It is never applied at start-up and never by itself." },
    { "What was tested.", "These controls were tested on one PC (Ryzen 7 7800X3D): the Curve Optimizer, lowering the limits, "
          "boost and the highest clock, and applying a profile from the command line. The energy preference, raising a limit and "
          "the window's Profiles tab were tested only on made-up hardware. Another processor may behave differently, and SRS "
          "shows the ones it does not know how to write to as read-only." },
    { NULL, NULL }
};
#endif

#endif
