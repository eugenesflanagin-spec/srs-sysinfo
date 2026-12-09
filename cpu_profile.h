/* cpu_profile.h - CPU profiles (4.0 chain D, Task 9): the .srscpu user files that hold Curve Optimizer values, PBO limits, boost, EPP and
 * per-core highest clocks. PURE CODE: it parses, checks, formats and files profiles and plans their apply order. It never sends a request,
 * never reads /sys and never writes a CPU setting. The service never stores a profile and nothing applies one at start-up (Q4a, R-15):
 * a profile is applied only when the user chooses Apply, and that is the caller's job.
 *
 * A profile is user-editable input that later drives CPU writes, so: strict parsing (unknown keys, unknown sections, duplicates, long lines,
 * control bytes and junk are refused), every value range-checked with the SAME limits the service uses (cs_lim_arg for PPT / TDC / EDC / Tctl,
 * CO -50 .. 0 and never above 0, a highest clock 100 .. 10000 MHz, the four concrete EPP words only), names by bpf_name_ok, files 0600 in a
 * 0700 folder, never through a link. The same check runs when a profile is written, so a bad value cannot enter a file either.
 *
 * Folder: $XDG_CONFIG_HOME/srs/cpu-profiles (else ~/.config/srs/cpu-profiles): the base rule of bpf_dir.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_PROFILE_H
#define SRS_CPU_PROFILE_H

#include <stddef.h>

#include "cpu_tune.h"

#define CPW_PROF_MAX_FILE 65536     /* a profile file or text above this is refused */
#define CPW_PROF_MAX_LINE 200       /* a line above this is refused */
#define CPW_PROF_MAX 200            /* cpw_prof_list reads at most this many files */
#define CPW_PROF_EXT ".srscpu"

typedef struct {
    char name[64], cpu[96], saved[32];
    int codename, ncores;           /* codename -1 / ncores 0 = not recorded (such a profile does not fit any CPU) */
    ctune_values v;                 /* CS_CO_NONE / -1 / "" = left out */
    char notes[512];                /* comment lines written under [Curve Optimizer] ("# core5: ..."), one per line, each starting with '#'; the parser
                                       does not read them back. Set by cpw_prof_from_values */
} cpw_profile;

/* text -> p. 0 = fine; -1 = refused (why, with the line number). p is always set to a defined empty profile first. */
int  cpw_prof_parse(const char *text, cpw_profile *p, char *why, size_t n);
/* p -> the file's text. 0 = fine; -1 = the profile is not valid (why: the same check as the parser's) or n is too small. */
int  cpw_prof_format(const cpw_profile *p, char *out, size_t n);
/* the folder. make = 1 creates it (0700) and makes sure it is a real folder of yours, not a link; NULL = it cannot be used. make = 0 only
   builds the path (b is always filled) and returns b. */
const char *cpw_prof_dir(char *b, size_t n, int make);
/* every valid profile of the folder, sorted by name; *out is calloc'd (free it). *broken counts the files that cannot be used. 0 = fine
   (a missing folder is 0 profiles); -1 = the folder cannot be used (why) */
int  cpw_prof_list(cpw_profile **out, int *n, int *broken, char *why, size_t wn);
int  cpw_prof_load(const char *name, cpw_profile *p, char *why, size_t n);
/* replace = 0: refuse a name that exists. Needs at least one value and the CPU it was made on (cpu, ncores). Sets `saved` when empty. */
int  cpw_prof_save(cpw_profile *p, int replace, char *why, size_t n);
int  cpw_prof_rename(const char *old, const char *newname, char *why, size_t n);
int  cpw_prof_delete(const char *name, char *why, size_t n);
/* 1 = the profile was made on this CPU (model string, codename and core count all equal); else 0 with why, e.g.
   "made on another CPU (AMD Ryzen 9 7950X, 16 cores)". A profile that does not say which CPU it is for never fits. */
int  cpw_prof_fits(const cpw_profile *p, const char *cpu, int codename, int ncores, char *why, size_t n);
/* values (the start values for "Save BIOS values...", or now) -> p->v and p->ncores. A CO above 0 (or outside -50 .. 0) is saved as "not set"
   with a comment line in p->notes and a sentence in note ("core5: BIOS CO +3 is not saved (SRS never sets a CO above 0)"; several are joined
   with "; "). name / cpu / codename / saved are left to the caller. Returns the number of CO values not saved. */
int  cpw_prof_from_values(const ctune_values *v, cpw_profile *p, char *note, size_t n);

enum { CPW_STEP_CO, CPW_STEP_LIM, CPW_STEP_BOOST, CPW_STEP_EPP, CPW_STEP_MAX };
typedef struct { int kind, idx, value; char epp[CPW_EPP_MAX]; } cpw_step;     /* idx: core index or CS_LIM_*; -1 for boost / EPP */
/* The apply order (R-9), safe first: 1 CO moving toward 0, 2 limits being lowered, 3 CO moving away from 0, 4 limits being raised,
   5 boost, then EPP, then the highest clock per core. A value equal to `now` gives no step; a `now` value that is not known counts as
   "away" / "raised" (the careful side). Returns the number of steps; -1 = more than max; -2 = the profile holds a value that is not allowed
   (nothing is planned). Sends nothing. */
/* cpw_prof_dir: NULL when no folder can be found (HOME unset and no absolute XDG_CONFIG_HOME): never a path relative to the current folder.
   cpw_prof_save: refuses a name whose file is another name's ("A b" vs "A-b"): "a profile with a similar name exists: NAME", even with replace = 1. */
int  cpw_prof_plan(const cpw_profile *p, const ctune_values *now, cpw_step *s, int max, char *why, size_t wn);   /* why (may be NULL): the reason for -1 / -2 */
/* the comparison table: Setting | Profile | BIOS (the start values) | Now, for every value the profile sets. start / now may be NULL. */
void cpw_prof_compare_text(const cpw_profile *p, const ctune_values *start, const ctune_values *now, char *b, size_t n);
/* (Task 15) one planned step in words, as the window's and the client's own words name it: "Core 3 CO -12", "PPT 70 W", "boost off",
   "EPP power", "Core 0's highest clock 4500 MHz" */
void cpw_step_text(const cpw_step *s, char *b, size_t n);
/* (Task 15) the plan in words: "The plan (safe steps first): N steps." (the command line's line), then one numbered line per step */
void cpw_plan_text(const cpw_step *s, int n, char *b, size_t bn);

#endif
