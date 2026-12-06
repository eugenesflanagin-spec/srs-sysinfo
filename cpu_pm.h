/* cpu_pm.h - the SMU PM table map and reader (SRS 4.0 "see everything", chain C, task 2).
 *
 * Where the PM table's numbers are, which are checked on real hardware, and how to read them from a ryzen_smu folder with
 * open() / read() (never fopen). The table is the AMD SMU's own telemetry through the ryzen_smu driver (read-only). The
 * indices are facts as listed by QTuxTimings / TuxTimings.
 *
 * Two decode groups, each with its own gate (as sec_cpu.c had them before this file):
 *   fabric clocks (FCLK / UCLK / MCLK): any 0x5401xx table, or version 0 with codename 20; no core-count gate;
 *   core fields: only 0x540104 with at most 8 cores.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_PM_H
#define SRS_CPU_PM_H

#include <stddef.h>

#define CPM_MAXC 8   /* 0x540104's per-core lists have 8 places */
/* have[] / chave[] states; sec_cpu.c shows both non-OK states as "-", as before */
enum { CPM_NOT_MAPPED, CPM_OK, CPM_OUT_OF_RANGE };
/* the enum order is the display order */
enum { CPMF_PPT_LIMIT, CPMF_PPT, CPMF_HOTSPOT, CPMF_FCLK, CPMF_UCLK, CPMF_MCLK, CPMF_VCORE, CPMF_VID, /* Task 3: */ CPMF_N };
enum { CPMC_VOLT, CPMC_TEMP, CPMC_CLK_EFF, /* Task 3: */ CPMC_N };

typedef struct { int id; const char *key, *label, *unit; int index; double lo, hi; int checked; const char *source; } cpm_field;
typedef struct { int id; const char *key, *label, *unit; int index0; double lo, hi; int checked; const char *source; } cpm_cfield;

typedef struct {
    unsigned version; int ncore;
    double v[CPMF_N]; unsigned char have[CPMF_N];   /* CPM_NOT_MAPPED, CPM_OK or CPM_OUT_OF_RANGE (one field out of range marks only that field) */
    double c[CPMC_N][CPM_MAXC]; unsigned char chave[CPMC_N][CPM_MAXC];
} cpm_vals;

const cpm_field  *cpm_fields(unsigned version, int *n);    /* NULL = layout not known */
const cpm_cfield *cpm_cfields(unsigned version, int *n);

/* core fields: 0 = decoded (*out is cleared first); -1 = why: "not known for PM table version 0x%06X (only 0x540104, Zen 4
   desktop, is checked)", "not known for %d cores with this table (its per-core lists have 8 places)", "pm_table too short",
   "PM table values out of range (layout differs)" */
int cpm_decode(unsigned version, const float *t, int nfloat, int ncore, cpm_vals *out, char *why, size_t wn);

/* fabric clocks: 0x5401xx, or version 0 with codename 20 (no core count); fills CPMF_FCLK / UCLK / MCLK of *out only. 0 / -1:
   "PM table layout not known (codename %s, version 0x%06X)", "pm_table too short", "PM table values out of range (layout differs)" */
int cpm_decode_fabric(unsigned version, int codename, const float *t, int nfloat, cpm_vals *out, char *why, size_t wn);

/* the ryzen_smu driver's codename number as a name, e.g. "20" -> "20 (Raphael: Ryzen 7000, Zen 4)"; unknown stay as they are */
void cpm_codename_text(const char *num, char *out, size_t sz);

/* read a ryzen_smu folder with open / read: 0 = *ver + *codename (-1 = none) + t[0..*n-1] (floats, at most max); -1 = why
   ("needs the ryzen_smu driver (DIR)", "pm_table not readable") and *eacces = 1 for a permission refusal (eacces may be NULL) */
int cpm_read_dir(const char *dir, unsigned *ver, int *codename, float *t, int max, int *n, int *eacces, char *why, size_t wn);

/* SRS_RSMU_DIR when set; else /sys/kernel/ryzen_smu_drv - but NULL in test mode (SRS_TESTING or any test marker) without
   SRS_RSMU_DIR, with why = "test mode: the real CPU is never read" */
const char *cpm_report_dir(char *why, size_t wn);

#endif
