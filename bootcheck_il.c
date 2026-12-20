/* bootcheck_il.c - Boot Check's memory interleaving: the decode of srs-root's df.txt (SRS 4.3). See bootcheck.h.
 * Read only. There is no read-only way to read the register on any CPU (it sits behind a PCI config write), so srs-root
 * writes "not-read <why>" and this always says "unknown, not checked"; nothing here is validated against a real CPU.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

#include <string.h>

int bc_il_decode(const char *df_txt, int family, int model, int *checked, char *why, size_t wn)
{
    (void)family; (void)model;
    if (checked) *checked = 0;
    if (why && wn) {
        const char *w = "not read";
        if (df_txt && *df_txt) {
            if (!strncmp(df_txt, "not-read ", 9)) {
                w = df_txt + 9;
                size_t n = strcspn(w, "\n");
                if (n >= wn) n = wn - 1;
                memcpy(why, w, n); why[n] = 0;
                return BC_IL_UNKNOWN;
            }
            w = "not checked on this CPU family";
        }
        snprintf(why, wn, "%s", w);
    }
    return BC_IL_UNKNOWN;
}
