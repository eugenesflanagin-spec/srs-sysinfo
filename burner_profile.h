/* burner_profile.h - SRS Burner's profiles (SRS 3.0, design 4.7 and 6.3): a named set of values for one graphics card,
 * kept as one small JSON file each under ~/.config/srs/gpu-profiles/ (format "srs-burner-profile" 1). No GTK, no
 * GPU service: this file reads and writes the user's own files only, so the fuzz target and the unit test link it.
 *
 *   - a profile = a name, the card it is for (PCI address and the four PCI ids), the values it sets (any of voltage
 *     offset, core clock offset, highest memory clock, power limit; a value it does not name is left as the card has
 *     it), a tier label (Efficiency / Balanced / Performance, or none), and how it was checked: "checked" only when
 *     it passed SRS's own final check (a Find a safe undervolt result), else "not checked" with where it came from;
 *   - made from: the card's current values, values typed by hand, a search result record
 *     (~/.local/share/srs/burner-results/RUN.json, format "srs-burner-result" 1: only the value the search found is
 *     taken - the other values the card had during the search are NOT, so a profile never carries a raised power
 *     limit SRS did not check), or a Tux Burner AMD profile (read only, facts only: its "amd" block; never "checked");
 *   - "Save for LACT": a LACT profile entry for this card as a NEW file in SRS's own folder
 *     (~/.local/share/srs/lact-export/), never LACT's own file; a name LACT's file already has is refused.
 *
 * Applying a profile and the start-up profile are not done here: a profile is applied as an ordinary change through
 * SRS's GPU service (cli.c / gpu_tune_gui.c, with every warning and typed confirmation), and the start-up profile is
 * kept and guarded by the service itself (burnerd_boot.c).
 *
 * Tux Burner (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek, GPL-3.0-or-later): only the shape
 * of its saved AMD profiles (profiles/uv/profile_store.py, drivers/amdgpu/plan.py) and of the LACT settings it wrote
 * (integrations/lact/export.py) were read; no code was copied.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_PROFILE_H
#define BURNER_PROFILE_H

#include <limits.h>
#include <stddef.h>

#define BPF_NONE INT_MIN            /* a value the profile does not set (the same as gpu_tune.h's GTN_NONE) */
#define BPF_NAME_MAX 48             /* the longest profile name */
#define BPF_MAX_FILE (64 * 1024)    /* the longest profile, result record or Tux Burner file read */
#define BPF_MAX 200                 /* at most this many profiles are listed */
/* the values, in the same order as gpu_tune.h's GTV_*: voltage offset mV, core clock offset MHz, highest memory clock
   MHz, power limit W */
enum { BPV_VO, BPV_SCLK, BPV_MCLK, BPV_POWER, BPV_N };
enum { BPT_NONE, BPT_EFFICIENCY, BPT_BALANCED, BPT_PERFORMANCE };

typedef struct {
    char name[BPF_NAME_MAX + 1];
    char file[512];                 /* where it is kept (set by bpf_load / bpf_list / bpf_save) */
    char pci[16];                   /* the card: 0000:03:00.0 */
    unsigned vid, did, svid, sdid;  /* its four PCI ids */
    char card_name[128];
    int v[BPV_N];                  /* BPF_NONE = not set by this profile */
    int tier;                       /* BPT_* */
    int checked;                    /* 1 = it passed SRS's own final check (a Find a safe undervolt result) */
    char checked_by[300];           /* how: the test, seconds per step, the final check; or "not checked (...)" */
    char source[16];                /* "search", "typed", "card", "tux-burner" */
    char origin[512];               /* the result record or Tux Burner file it came from ("" = none) */
    char created[40], srs_version[24];
    char note[400];                 /* what the import left out, Tux Burner's own label, ... ("" = nothing) */
    /* 3.0 phase 8 triple check: "checked with" - the other values the card had during the search that checked it (a
       search result's other_values_during_search; key "checked_with" in the file). The checked label holds only for
       them: bpf_checked_for. with_have 0 = not recorded (a profile of an earlier test build, or not from a search) */
    int with[BPV_N];                /* BPF_NONE = not known, or the profile's own value */
    int with_have;
} bpf_profile;

/* a name a profile may have: 1 to 48 characters, letters, digits, space and - _ . + ( ), not starting or ending with a
   space. 1 = fine; 0 = not (why says why) */
int  bpf_name_ok(const char *name, char *why, size_t n);
/* the file name for a name: lower case, every other character a '-' (two names with the same file name are the same
   profile) */
void bpf_slug(const char *name, char *out, size_t n);
const char *bpf_tier_word(int tier);      /* "efficiency", ... "" for none */
const char *bpf_tier_label(int tier);     /* "Efficiency", ... "-" for none */
int  bpf_tier_parse(const char *s);       /* BPT_*, or -1 */
/* one line: "voltage offset -90 mV, power limit 250 W" ("no values" when it sets none) */
void bpf_values_text(const bpf_profile *p, char *b, size_t n);
int  bpf_count(const bpf_profile *p);     /* how many values it sets */

/* read / write the JSON text of a profile. parse: 0 = read; -1 = not a profile SRS can use (why) */
int  bpf_parse(const char *text, bpf_profile *p, char *why, size_t n);
/* 0 = written into out; -1 = too long */
int  bpf_format(const bpf_profile *p, char *out, size_t n);

/* the folders: ~/.config/srs/gpu-profiles (XDG_CONFIG_HOME), ~/.local/share/srs/lact-export (XDG_DATA_HOME). make = 1
   creates them (mode 0700) */
const char *bpf_dir(char *b, size_t n, int make);
const char *bpf_cfg_path(char *b, size_t n, const char *sub);   /* $XDG_CONFIG_HOME (or ~/.config)/srs/SUB, by bpf_dir's rule; never creates it */
const char *bpf_lact_dir(char *b, size_t n, int make);
/* every profile, sorted by name (*out is malloc'ed; free it). broken (may be NULL) = how many files could not be read.
   0 = read (also none); -1 = the folder cannot be read (why) */
int  bpf_list(bpf_profile **out, int *n, int *broken, char *why, size_t wn);
/* after bpf_list: how many profile files beyond the first BPF_MAX were not read (the callers say so) */
int  bpf_list_more(void);
/* is there a file for a profile of that name (1 / 0)? do two names give the same file (1 / 0)? */
int  bpf_exists(const char *name);
int  bpf_same_file(const char *a, const char *b);
/* the profile of that name (by its file name: bpf_slug). 0 = found; -1 = not (why) */
int  bpf_load(const char *name, bpf_profile *p, char *why, size_t n);
/* write it (whole, synced, renamed over; 0600 in a 0700 folder). replace 0 = refused when a profile of that name
   exists. 0 = written (p->file set); -1 = not (why) */
int  bpf_save(bpf_profile *p, int replace, char *why, size_t n);
int  bpf_rename(const char *old, const char *newname, char *why, size_t n);
int  bpf_delete(const char *name, char *why, size_t n);

/* "checked with" as text: "voltage offset 0 mV, memory clock 1375 MHz, power limit 290 W" ("not recorded" when the
   profile does not say) */
void bpf_with_text(const bpf_profile *p, char *b, size_t n);
/* does a CHECKED profile's "checked" hold for this apply? card = the values the card will have beside the profile's own
   (the values it has now; for the start-up, the factory values), BPF_NONE = not readable; skip = bit (1 << BPV_*) set:
   that value is not compared. It holds when the profile is checked, says what it was checked with, and every value it
   does not name is as safe as then: the voltage offset NOT LOWER (no deeper undervolt), the core clock offset and the
   memory clock NOT HIGHER, the power limit THE SAME. 1 = it holds; 0 = it does not (why says why, in plain words) */
int  bpf_checked_for(const bpf_profile *p, const int card[BPV_N], unsigned skip, char *why, size_t n);
/* RTM review M21: "checked" for a hand-over to another program (the LACT entry), where SRS cannot compare the card's
   other values: "<checked by> - only together with: <checked with>; with other values it is not checked", or "no (...)"
   when it is not checked or does not say what it was checked with */
void bpf_checked_text(const bpf_profile *p, char *b, size_t n);
/* a search result record (srs-burner-result 1) -> a profile named name: ONLY the value the search found (the voltage
   offset of an undervolt search, the core clock offset of an overclock search - above the suggested cap only when the
   record says the number was typed at its pause - or the power limit of an efficiency search, which must be below the
   limit the card had and at or below its factory limit); checked as the record says. 0 = read; -1 = not a result SRS can use (why) */
int  bpf_from_result(const char *text, const char *name, bpf_profile *p, char *why, size_t n);
/* 3.0: a result of "Find best efficiency" names a power limit. factory_w = the factory power limit of the card the
   profile is for, read from the card now (BPF_NONE = that card is not here, or does not report it). 1 = fine (also: the
   profile names no power limit); 0 = not imported (why): SRS cannot check it, or it is above factory - SRS never
   suggests more power */
int  bpf_result_power_ok(const bpf_profile *p, int factory_w, char *why, size_t n);
/* a Tux Burner saved profile (~/.config/TuxBurner/auto-uv-profiles/NAME.json) -> an SRS profile: its "amd" block (the
   voltage offset, a core clock offset other than 0, the highest memory clock), its tier, its PCI address, its own
   verification words as a note; NEVER "checked" (SRS did not check it), its power limit only into the note, never as a
   value (SRS never proposes more power). Numbers with a fraction are cut toward 0 (never to a deeper undervolt); a
   positive voltage offset is refused (1). Tux Burner's file names the card model (gpu_identity.pci_device_id,
   "0x75501002" = device 7550 of vendor 1002): it is left in p->did / p->vid (0 = the file does not say) for
   bpf_tux_model_ok; the caller then binds the profile to the card at its PCI address. 0 = an AMD profile; 1 = a
   profile SRS cannot import (why: an NVIDIA curve profile, ...); -1 = not a Tux Burner profile (why) */
int  bpf_from_tux(const char *text, bpf_profile *p, char *why, size_t n);
/* before binding: was the Tux Burner profile p (as bpf_from_tux read it) made for the card model that is at its PCI
   address now (its PCI vendor and device id)? 1 = yes; 0 = another model, or the file does not say (why): it is
   skipped, never bound to another card. The card's NAME is not compared: Tux Burner writes the PCI database's name
   ("AMD Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]"), SRS the driver's ("Radeon RX 9070 XT") - they never match */
int  bpf_tux_model_ok(const bpf_profile *p, unsigned vid, unsigned did, char *why, size_t n);
/* the power limit a Tux Burner profile names (W), BPF_NONE = none */
int  bpf_tux_power(const char *text);
/* the folders Tux Burner keeps its profiles in, under the home folder: ~/.config/TuxBurner/auto-uv-profiles and the
   older ~/.config/PenguinBurner/auto-uv-profiles. i = 0, 1; NULL after the last */
const char *bpf_tux_dir(int i, char *b, size_t n);

/* every NAME.json in a Tux Burner folder (sorted by file name): ok = 1 an AMD profile SRS can import (p: not yet bound
   to the card's four ids), else why says why it is skipped. Returns how many items; -1 = the folder cannot be read
   (errno). Nothing in the folder is changed */
typedef struct { char file[256]; int ok; char why[300]; bpf_profile p; } bpf_tux_item;
int  bpf_tux_scan(const char *dir, bpf_tux_item *out, int max);
/* how many .json files the last bpf_tux_scan left out because the folder holds more than max (the first max by name
   are read; RTM review L76) */
int  bpf_tux_more(void);
/* a name for p that no saved profile and none of batch[0..nb) has ("NAME", "NAME 2" .. "NAME 9"): 0 = p->name set;
   1 = imported before (a saved profile has the same origin file; *had = its name); -1 = no free name */
int  bpf_unique_name(bpf_profile *p, const bpf_profile *batch, int nb, char *had, size_t hn);
/* the warning shown before a profile is used at start-up (paragraphs split by an empty line; the first is the title) */
const char *bpf_startup_warning(void);

/* LACT's settings file (YAML as LACT writes it, read only): has its top-level "profiles:" one named name (NULL = only
   the key is wanted)? gpu_key: LACT's own spelling of the "gpus:" key want (bpf_lact_key: the card's four ids and its
   PCI address; compared whole, any case), "" when it has none; *other (may be NULL) = 1 when LACT's file has a key with
   the same PCI address but other ids (an earlier card in that slot: never used, RTM review L74). 1 = yes; 0 = no;
   -1 = SRS cannot tell, so nothing must be written: not LACT's file, or YAML that LACT does not write and this small
   reader could misread (Windows line ends, tabs, flow style, several documents, escapes or anchors in a key, a line
   too long). Every name is compared, however many there are */
int  bpf_lact_has(const char *yaml, const char *name, const char *want, char *gpu_key, size_t kn, int *other);
/* LACT's key for a card: "1002:7550-1EAE:8811-0000:03:00.0" (as LACT writes it) */
void bpf_lact_key(const bpf_profile *p, char *b, size_t n);
/* a LACT name SRS offers: "srs-<slug of the profile>-<YYYYMMDD>" */
void bpf_lact_default_name(const bpf_profile *p, const char *yyyymmdd, char *b, size_t n);
/* is this a name SRS writes into a LACT entry: 1 to 64 of a-z A-Z 0-9 - _ . (it is written in single quotes, so a name
   like "true", "null" or "123" stays text for LACT) */
int  bpf_lact_name_ok(const char *name);
/* the text of the new file: comments (what it is, how to use it, that SRS changed nothing of LACT's) and a
   "profiles:" entry named lact_name with this card's values, after the fan block fan (bpf_lact_fan_block; NULL or ""
   = none, and the comment says LACT then leaves the fan to the card). 0 = written; -1 = too long or no value */
int  bpf_lact_fragment(const bpf_profile *p, const char *lact_name, const char *gpu_key, const char *fan, const char *when, char *out, size_t n);
/* the owner's decision of 2026-11-28: the fan block of the card's entry in LACT's MAIN "gpus:" (the key want, compared
   whole, any case): its fan_control_enabled, fan_control_settings and pmfw_options lines EXACTLY as found, at the
   indentation of the new entry (8 spaces), for bpf_lact_fragment's fan. SRS never makes up fan values. 1 = copied;
   0 = that entry has none (or there is no entry); -1 = SRS cannot tell (YAML this reader could misread, too long) */
int  bpf_lact_fan_block(const char *yaml, const char *want, char *out, size_t n);

/* the start-up profile's autostart entry (~/.config/autostart/srs-burner-startup.desktop, XDG_CONFIG_HOME): SRS writes
   it when the start-up profile is turned on and removes it when it is turned off. At login it runs
   "PROGRAM burner startup run --delay S", which asks SRS's GPU service to apply the start-up profile once (the service
   holds every guard). exe = the program's own path (srs-gui: sysreport-search beside it is used when it is there).
   write: 0 = written; -1 = not (why). remove: 0 = gone (or was not there). exists: 1 / 0 */
const char *bpf_autostart_path(char *b, size_t n);
int  bpf_autostart_write(const char *exe, int delay_s, char *why, size_t n);
int  bpf_autostart_remove(void);
int  bpf_autostart_exists(void);

/* small file helpers, shared with the start-up profile's client part: the whole file (at most max bytes, NUL ended,
   malloc'ed) or NULL; write whole, synced, renamed over (mode 0600). excl = 1: refuse an existing file */
char *bpf_slurp(const char *path, size_t max, size_t *len);
int  bpf_write_file(const char *path, const char *body, int excl);

#endif
