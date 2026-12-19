/* bootcheck_state.c - Boot Check's per-boot store, good settings and once-per-change state (SRS 4.3). See bootcheck.h.
 *
 * Task 1 (the shared scaffold): bc_short is complete (stream D's tests need it); the rest are stubs that compile and do
 * nothing useful. Stream A fills them in (Task 6); bc_boot_id is complete (Task 5: bc_collect_* and bc_settle need it).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* the short names of the settings, identity and measured items, for "settings changed since that run: FCLK, CO" */
const char *bc_short(const char *key)
{
    static const struct { const char *key, *name; } exact[] = {
        { "mem.fclk", "FCLK" }, { "mem.uclk", "UCLK" }, { "mem.mclk", "MCLK" }, { "mem.mts", "memory speed" },
        { "mem.ratio", "UCLK:MCLK" }, { "mem.expo", "EXPO" }, { "mem.interleave", "interleaving" }, { "mem.dimms", "DIMMs" },
        { "cpu.eclk", "eCLK" }, { "cpu.boost", "boost" }, { "cpu.fmax", "Fmax" }, { "cpu.epp", "EPP" },
        { "cpu.pstate_driver", "CPU driver" }, { "board", "board" }, { "cpu.model", "CPU" },
    };
    static const struct { const char *prefix, *name; } prefix[] = {   /* "<prefix><something>" */
        { "mem.timing.", "memory timings" }, { "cpu.co.", "CO" }, { "cpu.pbo.", "PBO" }, { "bios.", "BIOS" },
    };
    if (!key) return "";
    for (size_t i = 0; i < sizeof exact / sizeof *exact; i++)
        if (!strcmp(key, exact[i].key)) return exact[i].name;
    for (size_t i = 0; i < sizeof prefix / sizeof *prefix; i++) {
        size_t l = strlen(prefix[i].prefix);
        if (!strncmp(key, prefix[i].prefix, l) && key[l]) return prefix[i].name;
    }
    if (!strncmp(key, "gpu", 3)) {   /* gpu<n>.od.*, gpu<n>.power_cap_w, gpu<n>.vbios */
        const char *dot = strchr(key + 3, '.');
        if (dot) {
            if (!strncmp(dot + 1, "od.", 3) && dot[4]) return "GPU tuning";
            if (!strcmp(dot + 1, "power_cap_w")) return "GPU power limit";
            if (!strcmp(dot + 1, "vbios")) return "VBIOS";
        }
    }
    return key;
}

int bc_dirs(char *cache, size_t cn, char *data, size_t dn)
{
    if (cache && cn) cache[0] = 0;
    if (data && dn) data[0] = 0;
    return -1;
}

/* the kernel's boot ID without dashes, lower case; exactly 32 hex digits or -1. Test hook (SRS_TESTING=1 only):
   SRS_TEST_BOOTCHECK_BOOT_ID stands in for /proc/sys/kernel/random/boot_id (same rules) */
int bc_boot_id(char id[33])
{
    const char *t = getenv("SRS_TESTING"), *e = getenv("SRS_TEST_BOOTCHECK_BOOT_ID");
    char raw[128] = "";
    int n = 0;
    if (!id) return -1;
    id[0] = 0;
    if (t && !strcmp(t, "1") && e && *e) snprintf(raw, sizeof raw, "%s", e);
    else {
        FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");
        if (!f) return -1;
        if (!fgets(raw, sizeof raw, f)) raw[0] = 0;
        fclose(f);
    }
    for (const char *p = raw; *p && *p != '\n'; p++) {
        if (*p == '-') continue;
        if (!isxdigit((unsigned char)*p) || n >= 32) { id[0] = 0; return -1; }
        id[n++] = (char)tolower((unsigned char)*p);
    }
    id[n] = 0;
    if (n != 32) { id[0] = 0; return -1; }
    return 0;
}

int bc_update(bc_snap *now, int want, char *why, size_t wn)
{
    (void)want;
    if (why && wn) snprintf(why, wn, "not built yet");
    return now ? now->parts : 0;
}

int bc_good(bc_snap *good)
{
    (void)good;
    return -1;
}

int bc_accept_all(const bc_snap *now)
{
    (void)now;
    return -1;
}

int bc_keep(const bc_snap *now, const char *const *keys, int nkeys)
{
    (void)now; (void)keys; (void)nkeys;
    return -1;
}

int bc_history(bc_snap *out, int max)
{
    (void)out; (void)max;
    return 0;
}

int bc_prev(const bc_snap *now, bc_snap *prev)
{
    (void)now; (void)prev;
    return -1;
}

int bc_snap_for_boot(const char *boot_id, bc_snap *out)
{
    (void)boot_id; (void)out;
    return -1;
}

int bc_setting_changes(const bc_snap *then, const bc_snap *now, char *out, size_t n)
{
    (void)then; (void)now;
    if (out && n) out[0] = 0;
    return 0;
}

int bc_due(const bc_snap *now, const bc_diffs *vs_good, const bc_opts *o, bc_diffs *due)
{
    (void)now; (void)vs_good; (void)o;
    if (due) memset(due, 0, sizeof *due);
    return 0;
}

int bc_end_due(const bc_snap *now, const bc_opts *o)
{
    (void)now; (void)o;
    return 0;
}

int bc_mark_notified(const bc_snap *now, const bc_diffs *due, int end)
{
    (void)now; (void)due; (void)end;
    return -1;
}

int bc_opts_load(bc_opts *o)
{
    if (o) memset(o, 0, sizeof *o);
    return -1;
}

int bc_opts_save(const bc_opts *o)
{
    (void)o;
    return -1;
}
