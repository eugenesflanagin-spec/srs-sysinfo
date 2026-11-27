/* burner_live.h - SRS Burner's read-only comfort features (SRS 3.0): the live strip's values, "limited by", the CSV
 * export of live values and of a search's run, the sample sets the voltage / clock chart compares, and the
 * launch-option helper's text. NOTHING here writes to a graphics card or to the GPU service: it reads the kernel's
 * files (never waking a card that is asleep), the user's own run records, and writes only the user's own files (a CSV
 * the user asked for, a sample set under ~/.local/share/srs/burner-samples), always as NEW files (O_EXCL). No GTK, no
 * GLib: the window, the command line and the tests share it.
 *
 * "Limited by" comes from the driver's gpu_metrics file (its indep_throttle_status, decoded by gpu_top.c as
 * amdgpu_top does): the firmware's throttler bits of amdgpu_smu.h, put into four plain words - power (PPT0..3, SPL,
 * FPPT, SPPT, SPPT_APU), current (TDC_*, EDC_*, APCC), temperature (TEMP_*, VRHOT*, PROCHOT_*) and other (PPM, FIT,
 * bits SRS does not know). None of them on = "nothing holds it back"; no gpu_metrics, a layout SRS does not know or
 * one without that field = "not reported" (never "nothing").
 *
 * The launch-option helper only BUILDS TEXT for the user to copy (Steam's launch options, or a wrapper for another
 * launcher): "sysreport-search burner profile apply 'NAME' --until-exit --yes -- %command%". It never edits a file of
 * Steam or of any launcher.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_LIVE_H
#define BURNER_LIVE_H

#include <stddef.h>
#include <stdio.h>

#define BL_MAXS 3600                /* the chart keeps the last hour of samples (one per second) */
#define BL_SET_NAME 48              /* a sample set's name: letters, digits, space and - _ . + ( ) */
#define BL_MAX_ROWS 4096            /* a run record's steps that burner csv writes at most (more: refused, nothing written) */

typedef struct {
    double t_s;                     /* seconds since the first sample of the strip / export */
    double clock_mhz, vddgfx_mv, junction_c, edge_c, mem_c, power_w, fan_rpm;   /* -1 = not reported */
    int fan_pct;                    /* hwmon pwm1 as a percent of pwm1_max (-1 = not reported) */
    int asleep;                     /* the card is powered down: nothing was read (and it was not woken) */
    char limited[80];               /* "power", "power, temperature", "nothing holds it back", "not reported", ... */
    char reasons[200];              /* the firmware's own names of what is on ("PPT0, TEMP_HOTSPOT"), "" = none / not reported */
} bl_sample;

/* one sample of the card at pci under root ("" = the real system): that card alone, its sensors only (no OverDrive table,
   no other card's sensors); a reading outside what a sensor can mean is not reported. 0 = read (s->asleep may be set);
   -1 = no such card */
int bl_read(const char *root, const char *pci, bl_sample *s);
/* the live strip's sleep rule (3.0 phase 10 triple check; the Big Top's can_sleep): 0 = sample as often as asked; else the
   card may sleep (power/control "auto", no screen on it), and samples must be at least this many ms apart (its
   autosuspend delay + 1 s), so an idle card does fall asleep between two of them - and once asleep it is not read */
int bl_sleep_gap_ms(const char *root, const char *pci);
/* "limited by" from a gpu_metrics blob (pure): words (see the head of this file) and the firmware's names; a blob whose
   header size is not len is "not reported" */
void bl_limited(const unsigned char *buf, size_t len, char *words, size_t wn, char *names, size_t nn);
/* CSV: a header line and one line per sample (comma separated, a dot for decimals, empty = not reported) */
void bl_csv_header(FILE *f);
void bl_csv_row(FILE *f, const bl_sample *s);
/* a search's run record (~/.local/state/srs/burner-runs/RUN.json, the JSON text) as CSV, one line per step and per load
   of the final check. 0 = written; -1 = not a run record (why) */
int bl_csv_run(const char *json, FILE *out, char *why, size_t wn);
/* a field of CSV made safe: quoted when it holds a comma, a quote or a line break (line breaks and tabs become spaces),
   and a text that starts with = + - @, a tab or a CR (a formula in a spreadsheet) gets a ' in front. out gets at most
   n - 1 bytes, cut so that a quoted field always keeps its closing quote */
void bl_csv_text(const char *s, char *out, size_t n);
/* open a NEW file for writing (O_CREAT | O_EXCL, 0600; an existing file or a link is never written over). NULL = not
   (errno) */
FILE *bl_create(const char *path);
/* open a file to READ that must be a plain file (no pipe, no device, no folder, no link: O_NONBLOCK | O_NOFOLLOW, then
   fstat). NULL = why */
FILE *bl_open_read(const char *path, char *why, size_t wn);

/* the voltage / clock chart's saved sample sets: ~/.local/share/srs/burner-samples/NAME.csv (CSV as above) */
typedef struct { int n; float mhz[BL_MAXS], mv[BL_MAXS]; } bl_set;
/* is name a sample set's (or a profile's, for the launch helper) name SRS takes? 1 = yes */
int bl_name_ok(const char *name);
/* the samples s[0..n) as a NEW set named name in dir (made 0700 when missing); path gets the file. 0 = kept; -1 = why */
int bl_set_save(const char *dir, const char *name, const bl_sample *s, int n, char *path, size_t pn, char *why, size_t wn);
/* a set back (only its clock and voltage columns; samples without both are left out; a plain file only). 0 = read; -1 = why */
int bl_set_load(const char *path, bl_set *set, char *why, size_t wn);
/* the same from an open file (path only for the words) */
int bl_set_read(FILE *f, const char *path, bl_set *set, char *why, size_t wn);
/* the names of the sets in dir, sorted (at most max); returns how many */
int bl_set_list(const char *dir, char names[][BL_SET_NAME + 1], int max);

/* the launch-option helper: the text for Steam's launch options (steam) and for a launcher's wrapper / command prefix
   (wrap), for profile name, with the program exe ("sysreport-search", or an AppImage's own path). 0 = built; -1 = why
   (a name the text could not quote safely) */
int bl_launch_text(const char *exe, const char *name, char *steam, size_t sn, char *wrap, size_t wn, char *why, size_t yn);
/* the program a launch line should start: $APPIMAGE when SRS runs as THAT AppImage (an absolute path that is a file, and
   this program's own file inside $APPDIR), else "sysreport-search" (found on PATH by the launcher). The line single-quotes
   a path that is not a plain word */
const char *bl_launch_exe(char *b, size_t n);

#endif
