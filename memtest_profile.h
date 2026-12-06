/* memtest_profile.h - Memory Test (SRS 4.0) profiles: one INI reader, the .srsmt format and the five built-in profiles.
 * Pure parsing: no memory is tested here, nothing is opened except by the caller. The TM5 import uses the same
 * reader (mtini_read_lenient).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_PROFILE_H
#define SRS_MEMTEST_PROFILE_H
#include <stddef.h>

enum { MT_OWN_ADDRESS, MT_WALKING, MT_PATTERN, MT_MARCH, MT_MOVING_INV, MT_RANDOM, MT_RANDOM_INV,
       MT_BLOCK_MOVE, MT_WIDE_MOVE, MT_SCATTER, MT_STRIDE, MT_FADE, MT_NTESTS };
#define MT_NONE (-1)
extern const char *const mtest_test_id[MT_NTESTS];    /* "own-address" ... "fade" (spec 5.2 IDs) */
extern const char *const mtest_test_name[MT_NTESTS];  /* "Own address" ... "Refresh hold" */
enum { MTK_BUILTIN, MTK_SRS, MTK_TM5 };                /* profile kind */
enum { MTM_MAPPED, MTM_APPROX, MTM_UNUSED };           /* how a TM5 setting maps (Task 2) */
#define MTP_MAX_STEPS 64
#define MTP_MAX_SEQ 256
#define MTP_MAX_NOTES 48
#define MTP_MAX_FILE (256 * 1024)                      /* a profile file is at most 256 KiB ... */
#define MTP_MAX_LINE 4096                              /* ... and a line at most 4096 bytes */
#define MTEST_FADE_WAIT_DEFAULT_S 60                   /* a refresh hold's Wait when a step gives none (spec 5.2), seconds */

typedef struct {                            /* plain data, no pointers: it travels in mtk_msg (Task 6) */
    int num, test, enabled, time_pct;       /* num = [StepN]/[TestN]; test MT_* or MT_NONE */
    long chunk_mb;                          /* 0 = whole area */
    unsigned long long seed, pattern; int have_pattern;
    int rot, reverse_verify, cross, isa;    /* isa: CM_ISA_* (bench_cachemem.h), CM_ISA_AUTO default */
    long shift_k;                           /* 64-byte lines; 0 = mirrored */
    int start_bit, rounds, stride_s, wait_s;
    char unavailable[96];                   /* "" = runnable; else why ("TM5 test 'XYZ' has no SRS version") */
    char test_id[64];                       /* the Test= id as written when SRS does not know it ("" otherwise): round trip */
    char src_line[160], srs_line[160];      /* TM5 setting as written / what SRS runs (import sheet) */
    int mapping;                            /* MTM_* */
} mtest_step;
typedef struct {
    int kind;
    char name[160], author[64], desc[256], source[512];   /* source: built-in id or file path */
    int cycles, time_pct, workers;          /* workers 0 = one per allowed CPU */
    int seq[MTP_MAX_SEQ], nseq;             /* effective sequence: step indices into step[] */
    mtest_step step[MTP_MAX_STEPS]; int nstep;
    long per_worker_max_mb, headroom_mb, lock_gran_mb; int lock, huge;
    char note[MTP_MAX_NOTES][160]; int nnote;   /* unknown keys, clamps, skipped entries, junk ... (shown) */
    char *text; size_t textlen;             /* the file as read (malloc'd): embedded in the run record */
    unsigned long long hash;                /* FNV-1a 64 of text */
} mtest_profile;

/* Parse .srsmt text (n bytes; need not end in NUL). 0 = ok (p filled, free it with mtp_free), -1 = error: why holds the
 * reason (it names the key and value, or the line) and p holds nothing to free. */
int  mtp_parse_srs(const char *text, size_t n, const char *source, mtest_profile *p, char *why, size_t wn); /* 0 / -1 */
int  mtp_builtin(const char *id, mtest_profile *p);   /* "quick" "light" "standard" "heavy" "extreme": 0 / -1 */
int  mtp_builtin_ids(const char *const **ids);        /* 5, in drop-down order */
int  mtp_runnable(const mtest_profile *p);            /* sequence entries whose step is runnable */
char *mtp_to_srs(const mtest_profile *p);             /* malloc'd .srsmt text ("Save as SRS profile...", Duplicate) */
void mtp_free(mtest_profile *p);

/* The INI reader (both formats). CRLF or LF, BOM skipped, "[Name]" sections, "Key=Value" (keys may hold spaces), comments
 * with ';' or '#' at the start of a line or ';' after whitespace. Events go to cb in file order. cb returns 0 to go on or
 * non-zero to stop (it has then set its own error text; the reader returns -1). The reader's own errors (not a text file,
 * file or line too long, a line that is no section/Key=Value) fill why and return -1. Keys before any section arrive with
 * section "" (the caller decides). */
enum { MTI_SECTION, MTI_KEY, MTI_NOTE };              /* MTI_NOTE: value = the note, e.g. "line 4: junk after section name" */
typedef int (*mtini_cb)(void *ud, int what, int line, const char *section, const char *key, const char *value);
int  mtini_read(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn);   /* strict: the .srsmt path */
/* The same reader for hand-edited third-party text (TM5): a line that is no section or Key=Value, an unclosed "[", an
 * empty key or an empty section is not an error. It is reported to cb as MTI_NOTE ("line N: ..., skipped"; section = the
 * section it fell in, "" before the first one; "?" for a skipped section line itself) and the reader goes on. Keys after a
 * skipped section line arrive with section "?" (never the previous section). Hard errors stay: NUL byte, file or line too long. */
int  mtini_read_lenient(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn);

/* ---- TestMem5 .cfg import (SRS's own reading of the layout; spec 6.3-6.5) ---- */
int  mtp_parse_tm5(const char *text, size_t n, const char *path, mtest_profile *p, char *why, size_t wn);   /* 0 / -1 */
int  mtp_load(const char *path, mtest_profile *p, char *why, size_t wn);   /* TM5 or .srsmt, chosen from the content */
int  mtp_summary(const mtest_profile *p, int cpus_allowed, const char *isa_name, char *b, size_t n);  /* the import sheet; bytes written */
void mtp_ranges(const unsigned char *flag, int n, char *d, size_t dn);   /* "0, 2-3, 7" of the set flags; cut with "..." */
/* mtest_mix64 (TM5 seeds), mtest_fade_wait_s (the hold) and mtest_resolve_isa (the sheet's ISA note) come from
 * memtest_algo.h: a program linking memtest_profile.c links memtest_algo.c too. */

/* The user folder and the lists around it. */
int  mtp_user_dir(char *b, size_t n, int mk);                /* $XDG_CONFIG_HOME/srs/memtest (or ~/.config/...); mk = create, 0700; 0 / -1 */
int  mtp_user_list(char (*paths)[512], int max);             /* *.srsmt there, sorted; the count */
int  mtp_recent_push(char (*list)[512], int n, int max, const char *path);   /* newest first, no duplicates, <= max; the new n */
int  mtp_recent_prune(char (*list)[512], int n);             /* drops files that no longer exist; the new n */

#endif
