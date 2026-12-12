/* cpu_pm.h - the SMU PM table map and reader (SRS 4.0 "see everything", chain C, tasks 2 and 3).
 *
 * Where the PM table's numbers are, which are checked on real hardware, and how to read them from a ryzen_smu folder with
 * open() / read() (never fopen). The table is the AMD SMU's own telemetry through the ryzen_smu driver (read-only).
 *
 * Two decode groups, each with its own gate (as sec_cpu.c had them before this file):
 *   fabric clocks (FCLK / UCLK / MCLK): any 0x5401xx table, or version 0 with codename 20; no core-count gate;
 *   core fields: only 0x540104 with at most 8 cores.
 * The gates run on the header (pm_table_version, codename) BEFORE pm_table is read: an unknown layout costs no SMU transfer
 * (every pm_table read makes the driver fetch a fresh table from the SMU).
 *
 * Three kinds of row (4.0: the project's PM table research from public sources, not in the repository; rulings C1-1/C1-6):
 *   checked:     the nine fields of 2.6.0 and, since the C-1 confirmation commit (2026-12-07, a Ryzen 7 7800X3D), PPT limit / PPT
 *                (2 / 3), TDC limit / TDC (8 / 9), EDC limit / EDC (61 / 62) and THM limit (10): prov = 0, checked = 1, the C-1 result in source;
 *   MAPPED:      both named sources agree (VDDCR_SOC 52, VDD_MISC 57, CLDO_VDDP 268); shown, checked = 0 until step C-1;
 *   PROVISIONAL: prov = 1 (none left in 0x540104 after the C-1 commit; the mechanism stays for the next table). Built, but every 4.0 view
 *                shows them "not read (waits for a check on a real CPU)": cpm_get() gives CPM_NOT_READ. A disputed index has
 *                a second candidate (alt_index); the raw values of both are kept in cpm_vals.cand[] for C-1's raw dump only.
 *                The 3.2 report keeps reading PPT limit (2) and PPT (3) through v[] / have[] as before (sec_cpu.c only).
 * The unlock is a flag in the row, changed by a commit after C-1 (task 18): per field that matched, prov = 0, the kept index
 * in index, alt_index = -1, checked = 1, and the C-1 result line (date, owner value, SRS value) in source. No configuration
 * file and no run-time switch unlocks a field on a user's PC: the map is about the table version, not one PC. Test hook only:
 * SRS_TEST_CPUSEE_CONFIRMED=key[=index],... with SRS_TESTING=1 treats the named provisional rows as confirmed at that
 * candidate (the first one without "=index"), so the 4.0 views can be tested with values.
 * Not mapped (no row, every view shows "not mapped"): (index 11, CPMF_HOTSPOT, is the SMU Tctl, labelled "THM / Tctl" at C-1, "THM (the SMU's own reading)" since 4.0.1), SoC power / current,
 * VDDIO_MEM, per-core power / C0, tjmax, fmax, pbo_scalar.
 *
 * Every 4.0 consumer (Monitor, limiter, Per core, efficiency, cpu monitor --json, [cpu-monitor], chain D) reads fields
 * ONLY through cpm_get(), never v[] directly.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_PM_H
#define SRS_CPU_PM_H

#include <stddef.h>
#include <sys/types.h>

#define CPM_MAXC 8      /* 0x540104's per-core lists have 8 places */
#define CPM_NFLOAT 426  /* 0x540104's table: 0x6A8 bytes = 426 floats; every index of the map is below this */
/* have[] / chave[] / cpm_get() states; sec_cpu.c shows both non-OK states of its fields as "-", as before.
   CPM_NOT_READ = a provisional row: built, not shown until a check on a real CPU (C-1). */
enum { CPM_NOT_MAPPED, CPM_OK, CPM_OUT_OF_RANGE, CPM_NOT_READ };
/* the enum order is the display order; the ids after CPMF_VID are task 3's, appended */
enum {
    CPMF_PPT_LIMIT, CPMF_PPT, CPMF_HOTSPOT, CPMF_FCLK, CPMF_UCLK, CPMF_MCLK, CPMF_VCORE, CPMF_VID,
    /* MAPPED */
    CPMF_VDDCR_SOC, CPMF_VDD_MISC, CPMF_CLDO_VDDP,
    /* PROVISIONAL (C1-1): built, read only through cpm_get, "not read" until a post-C-1 commit clears prov */
    CPMF_TDC_LIMIT, CPMF_TDC, CPMF_THM_LIMIT, CPMF_EDC_LIMIT, CPMF_EDC,
    CPMF_N
};
enum { CPMC_VOLT, CPMC_TEMP, CPMC_CLK_EFF, CPMC_CLK_REQ, CPMC_N };

/* prov: 1 = provisional (CPM_NOT_READ in every 4.0 view); alt_index: a disputed index's second candidate (-1 = none).
   lo / hi: the valid range, both inclusive - except the four limit rows (PPT / TDC / EDC / THM limit, IR-17): > lo. */
typedef struct { int id; const char *key, *label, *unit; int index; double lo, hi; int checked; const char *source; int prov, alt_index; } cpm_field;
typedef struct { int id; const char *key, *label, *unit; int index0; double lo, hi; int checked; const char *source; int prov, alt_index; } cpm_cfield;

typedef struct {
    unsigned version; int ncore;
    double v[CPMF_N]; unsigned char have[CPMF_N];   /* CPM_NOT_MAPPED, CPM_OK, CPM_OUT_OF_RANGE (one field out of range marks only that field) or CPM_NOT_READ */
    double cand[CPMF_N][2];                          /* provisional rows: the raw value at index (0) and at alt_index (1; NAN = none). C-1's raw dump only */
    double c[CPMC_N][CPM_MAXC]; unsigned char chave[CPMC_N][CPM_MAXC];
} cpm_vals;

const cpm_field  *cpm_fields(unsigned version, int *n);    /* NULL = layout not known */
const cpm_cfield *cpm_cfields(unsigned version, int *n);
const cpm_field  *cpm_field_by_key(unsigned version, const char *key);   /* NULL = no row for that version */
/* the same for the per-core rows (volt, temp, clk_eff; clk_req = 317+i, the busy / requested clock, and clk_eff = 325+i, the sleep-inclusive one, since C-1); NULL = no row */
const cpm_cfield *cpm_cfield_by_key(unsigned version, const char *key);

/* THE accessor for every 4.0 consumer: CPM_OK and *out, or CPM_NOT_MAPPED / CPM_OUT_OF_RANGE / CPM_NOT_READ (*out is
   written only on CPM_OK). A provisional row is CPM_NOT_READ unless the test hook confirms it. */
int cpm_get(const cpm_vals *v, int id, double *out);

/* the state cpm_get would give a field of this table version once it is decoded: CPM_OK, CPM_NOT_READ (a provisional row, not yet
   confirmed by C-1 or the test hook), CPM_NOT_MAPPED. For a caller that must know before any table is read */
int cpm_field_state(unsigned version, int id);

/* the gates, on the header alone (0 = go on; -1 = why, the words below) */
int cpm_gate(unsigned version, int ncore, char *why, size_t wn);                 /* core fields */
int cpm_gate_fabric(unsigned version, int codename, char *why, size_t wn);       /* fabric clocks */

/* core fields: 0 = decoded (*out is cleared first); -1 = why: "not known for PM table version 0x%06X (only 0x540104, Zen 4
   desktop, is checked)", "not known for %d cores with this table (its per-core lists have 8 places)", "pm_table too short",
   "PM table values out of range (layout differs)" (VCORE, PPT and hotspot all invalid at once; nothing else refuses the table) */
int cpm_decode(unsigned version, const float *t, int nfloat, int ncore, cpm_vals *out, char *why, size_t wn);

/* fabric clocks: 0x5401xx, or version 0 with codename 20 (no core count); fills CPMF_FCLK / UCLK / MCLK of *out only. 0 / -1:
   "PM table layout not known (codename %s, version 0x%06X)", "pm_table too short", "PM table values out of range (layout differs)" */
int cpm_decode_fabric(unsigned version, int codename, const float *t, int nfloat, cpm_vals *out, char *why, size_t wn);

/* the ryzen_smu driver's codename number as a name, e.g. "20" -> "20 (Raphael: Ryzen 7000, Zen 4)"; unknown stay as they are */
void cpm_codename_text(const char *num, char *out, size_t sz);

/* the header of a ryzen_smu folder: 0 = *ver (0 = none) + *codename (-1 = none); -1 = "needs the ryzen_smu driver (DIR)" when
   DIR/pm_table does not exist (stat only: pm_table is never opened here) */
int cpm_read_header(const char *dir, unsigned *ver, int *codename, char *why, size_t wn);
/* DIR/pm_table with open / read: 0 = t[0..*n-1] (floats, at most max); -1 = "needs the ryzen_smu driver (DIR)" or
   "pm_table not readable", and *eacces = 1 for a permission refusal (eacces may be NULL) */
int cpm_read_table(const char *dir, float *t, int max, int *n, int *eacces, char *why, size_t wn);
/* TEST / RAW-DUMP ONLY: header + table, the table is read even for an unknown layout (an SMU transfer on the real driver). Report and
   monitor code uses cpm_load / cpm_load_fabric or the gated header -> gate -> table sequence instead. */
int cpm_read_dir(const char *dir, unsigned *ver, int *codename, float *t, int max, int *n, int *eacces, char *why, size_t wn);
/* up to cap bytes of DIR/NAME with open / read: the byte count (a read error ends the file there, as fread did), or -1 with
   errno when it cannot be opened. NAME "pm_table" goes through the PLATYPUS limiter below */
ssize_t cpm_read_file(const char *dir, const char *name, void *buf, size_t cap);

/* PLATYPUS (owner rule): SRS reads the PM table at most once a second PER USER, across processes. Every pm_table read goes through
   one limiter in cpu_pm.c (cpm_read_file(dir, "pm_table", ...), so cpm_read_table, cpm_load, cpm_load_fabric, cpm_sample_read and the
   3.2 report pages all obey it). Two layers: (1) in the process, per folder (8 folders kept; a slot is reused only after its
   second is over): a mutex, the time of the last real read and the raw table it gave (up to CPM_CACHE_BYTES, or its error);
   (2) between processes: a state file per folder in $XDG_RUNTIME_DIR/srs/ (0700 folder, 0600 file, O_NOFOLLOW, held under flock
   for the whole real read), so the CPU Tuning window, `cpu monitor`, a report and a CPU check of one user make one real read a
   second together. A call less than CPM_READ_MIN_S after the last real read of the same folder, by any of that user's SRS
   processes, gets that copy with its age; it never reads again. If another process holds the lock for ~3 s the call fails with
   EBUSY (it never reads faster). If the runtime folder cannot be used (not set, not the user's, others can write, a symlink) the
   limiter keeps layer (1) alone, says so (cpm_limiter_mode(); once on stderr with SRS_DEBUG_PM=1) and still never reads faster
   inside the process. Not covered, by nature: a program that reads the 0444 pm_table directly (cat), and the service (srs-burnerd)
   in another user's name: it keeps its own once-a-second cache per user.
   Test hooks (SRS_TESTING=1 only): SRS_TEST_CPUSEE_PM_MIN_MS=<0..1000> replaces the 1 s (never for a folder under /sys), and
   SRS_TEST_PM_LIMIT_DIR=<folder> is the runtime folder the shared state goes in (in test mode nothing else is used, so a test
   never writes into the real $XDG_RUNTIME_DIR) */
#define CPM_READ_MIN_S 1.0
#define CPM_CACHE_BYTES 65536
/* pm_table as cpm_read_file, and *age_s (may be NULL): 0 = read now, else the seconds since the real read it comes from */
ssize_t cpm_read_pm(const char *dir, void *buf, size_t cap, double *age_s);
/* cpm_read_table, and *age_s as cpm_read_pm */
int cpm_read_table_aged(const char *dir, float *t, int max, int *n, int *eacces, char *why, size_t wn, double *age_s);
/* seconds until the limiter allows a real read of dir's table (0 = now; dir NULL = cpm_report_dir()) */
double cpm_read_wait_s(const char *dir);
/* review M-13: the test switches (SRS_TEST_CPUSEE_CONFIRMED, SRS_TEST_CPUSEE_EFF_LAX, and a test-mode SRS_RSMU_DIR) refuse to work when
   SRS_RSMU_DIR or SRS_TEST_SYSFS_ROOT names (or, through a link, resolves to) the REAL /sys, or when the test root is "/": 0 = safe,
   -1 = refused, with the reason in why (and said once on stderr). They fail closed: a hook that would unlock a provisional row stays off */
int cpm_test_roots_safe(char *why, size_t wn);
/* which limiter is in force: "" before the first read, "shared (...)" = one real read a second for the user across processes, or
   "per process only (why)" when the user's runtime folder cannot be used (set SRS_DEBUG_PM=1 to see that said once on stderr) */
const char *cpm_limiter_mode(void);
/* tests: the shared state file of dir's table (0 = path given; -1 = no shared folder is in use) */
int cpm_limit_state_path(const char *dir, char *out, size_t n);
/* tests only (the PM-map unit): stand in for a crash of the writer: after n of the state file's writes the rest are not done
   (the store reports failure); 0 = off. Never called by SRS itself */
void cpm_test_store_stop_after(int n);
/* test mode only (SRS_TESTING=1): forget the cached table and the time of the last read; a no-op otherwise */
void cpm_read_limit_reset(void);

/* header -> gate -> table -> decode: the order that sends no SMU transfer for an unknown layout (same words as above);
   *out is cleared first */
int cpm_load(const char *dir, int ncore, cpm_vals *out, char *why, size_t wn);
int cpm_load_fabric(const char *dir, cpm_vals *out, char *why, size_t wn);

/* SRS_RSMU_DIR when set; else /sys/kernel/ryzen_smu_drv - but NULL in test mode (SRS_TESTING or any test marker) without
   SRS_RSMU_DIR, with why = "test mode: the real CPU is never read" */
const char *cpm_report_dir(char *why, size_t wn);

#endif
