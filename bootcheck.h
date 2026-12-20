/* bootcheck.h - Boot Check (SRS 4.3): after a BIOS flash or an unexpected restart, what changed since the user's good
 * settings and how the last start-up ended. One snapshot per boot ID (srs-root's root part, the user's part, the ending),
 * compared with the good settings; a desktop notification once per change. Read only on the hardware; the only files
 * written are Boot Check's own, in the user's cache, data and config folders.
 *
 * Items are named by key ("mem.fclk", "cpu.co.3", "bios.version", ...); each has a kind (setting, identity, software,
 * measured) and a tolerance (0 = exact). An item that could not be read keeps "why not" as its value (ok 0) and is never
 * a change.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BOOTCHECK_H
#define SRS_BOOTCHECK_H

#include <stddef.h>
#include <stdio.h>
#include "bootend.h"
struct srs_out;
#define BC_FORMAT 1
#define BC_HISTORY_MAX 30
#define BC_SETTLE_MAX_S 120
#define BC_ECLK_TOL_MHZ 0.5
#define BC_FABRIC_TOL_MHZ 1.0
#define BC_MAX_ITEMS 256
#define BC_KEY 48
#define BC_VAL 160
enum { BC_SETTING, BC_IDENTITY, BC_SOFTWARE, BC_MEASURED };
enum { BC_PART_ROOT = 1, BC_PART_USER = 2, BC_PART_END = 4 };
typedef struct { char key[BC_KEY]; int kind, part, ok; char val[BC_VAL]; } bc_item;   /* ok 0: val = why not readable */
typedef struct {
    int format, seq;            /* seq: storage order, 1, 2, 3 ... (never a clock) */
    char boot_id[33];           /* 32 lower-case hex, no dashes */
    long long t_root, t_user;   /* when each part was read (unix s, display only; 0 = not yet) */
    int parts;                  /* BC_PART_* present */
    int n; bc_item it[BC_MAX_ITEMS];
    be_result end;              /* valid when parts & BC_PART_END */
} bc_snap;
enum { BC_D_CHANGED, BC_D_ADDED, BC_D_REMOVED };
typedef struct { char key[BC_KEY]; int kind, state; char was[BC_VAL], now[BC_VAL]; } bc_diff;
typedef struct { int n; bc_diff d[BC_MAX_ITEMS]; int unreadable; } bc_diffs;   /* unreadable: items not compared */
typedef struct { int notify_clean, notify_software; } bc_opts;
/* items (bootcheck_snap.c) */
int  bc_kind_of(const char *key);                       /* from the item table; -1 = unknown key */
double bc_tol_of(const char *key);                      /* 0 = exact */
void bc_label(const char *key, char *out, size_t n);    /* "Curve Optimizer core 3", "Memory interleaving", "BIOS version" */
int  bc_snap_set(bc_snap *s, const char *key, int part, int ok, const char *val);   /* add or replace; -1 = full / bad key */
const bc_item *bc_snap_get(const bc_snap *s, const char *key);
int  bc_snap_write(const char *path, const bc_snap *s); /* temp file + fsync + rename; 0 ok */
int  bc_snap_read(const char *path, bc_snap *s);        /* 0 ok, -1 missing or not a format-1 snapshot */
int  bc_same(const bc_item *a, const bc_item *b);       /* tolerance-aware; both must be ok */
int  bc_compare(const bc_snap *base, const bc_snap *now, bc_diffs *out);   /* number of diffs */
/* state (bootcheck_state.c) */
int  bc_dirs(char *cache, size_t cn, char *data, size_t dn);   /* $XDG_CACHE_HOME/srs/boot-check, $XDG_DATA_HOME/srs/boot-check, 0700 */
int  bc_boot_id(char id[33]);                           /* /proc/sys/kernel/random/boot_id; test: SRS_TEST_BOOTCHECK_BOOT_ID */
int  bc_update(bc_snap *now, int want, char *why, size_t wn);   /* returns now->parts; see Task 6 */
int  bc_good(bc_snap *good);                            /* 0 = a baseline exists */
int  bc_accept_all(const bc_snap *now);                 /* "These are my good settings" */
int  bc_keep(const bc_snap *now, const char *const *keys, int nkeys);   /* "Keep this change" */
int  bc_history(bc_snap *out, int max);                 /* stored boots, newest (highest seq) first */
int  bc_prev(const bc_snap *now, bc_snap *prev);        /* highest seq below now's; -1 = none */
int  bc_snap_for_boot(const char *boot_id, bc_snap *out);   /* -1 = no snapshot for that boot */
int  bc_setting_changes(const bc_snap *then, const bc_snap *now, char *out, size_t n);   /* "FCLK, CO"; count */
const char *bc_short(const char *key);  /* the short names below */
/* bc_short: mem.fclk FCLK, mem.uclk UCLK, mem.mclk MCLK, mem.mts "memory speed", mem.ratio "UCLK:MCLK", mem.expo EXPO,
 * mem.timing.* "memory timings", mem.interleave interleaving, mem.dimms DIMMs, cpu.co.* CO, cpu.pbo.* PBO, cpu.eclk eCLK,
 * cpu.boost boost, cpu.fmax Fmax, cpu.epp EPP, cpu.pstate_driver "CPU driver", gpu*.od.* "GPU tuning", gpu*.power_cap_w
 * "GPU power limit", gpu*.vbios VBIOS, bios.* BIOS, board board, cpu.model CPU, os.x3d_mode "X3D switch". Any other key (the software items, an
 * unknown key) gives the key itself; NULL gives "". Never NULL. */
int  bc_due(const bc_snap *now, const bc_diffs *vs_good, const bc_opts *o, bc_diffs *due);
int  bc_end_due(const bc_snap *now, const bc_opts *o);  /* the ending notifies and was not notified for this boot */
int  bc_mark_notified(const bc_snap *now, const bc_diffs *due, int end);
int  bc_opts_load(bc_opts *o); int bc_opts_save(const bc_opts *o);   /* $XDG_CONFIG_HOME/srs/boot-check.conf */
/* reading (bootcheck_collect.c, bootcheck_il.c) */
void bc_collect_root(const char *root_cache, bc_snap *s);
void bc_collect_user(bc_snap *s);
int  bc_settle(int max_s, char *why, size_t wn);        /* seconds waited; read-only */
enum { BC_IL_UNKNOWN, BC_IL_ON, BC_IL_OFF };
int  bc_il_decode(const char *df_txt, int family, int model, int *checked, char *why, size_t wn);
/* words (bootcheck_render.c) */
void bc_notify_text(const bc_snap *now, const bc_diffs *due, int end, char *title, size_t tn, char *body, size_t bn);
void bc_render(struct srs_out *o, const bc_snap *now, const bc_snap *good, const bc_snap *prev, const bc_opts *op);
void bc_json(FILE *f, const bc_snap *now, const bc_snap *good, const bc_snap *prev);

#endif
