/* bootend.c - how the last start-up ended (SRS 4.3, Boot Check). See bootend.h.
 *
 * Task 1 (the shared scaffold): be_class_key and be_class_of_key are complete; the rest are stubs that compile and say
 * "not known (not built yet)". Stream B fills them in (Tasks 12 and 13).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootend.h"

#include <stdio.h>
#include <string.h>

static const char *const be_keys[BE_N] = {
    "not-known", "clean", "unfinished", "panic", "hardware-error", "gpu-reset", "watchdog", "no-shutdown",
};

const char *be_class_key(int cls)
{
    return cls >= 0 && cls < BE_N ? be_keys[cls] : be_keys[BE_NOT_KNOWN];
}

int be_class_of_key(const char *key)
{
    if (!key) return -1;
    for (int i = 0; i < BE_N; i++)
        if (!strcmp(key, be_keys[i])) return i;
    return -1;
}

/* the stubs' one answer: not known, and why */
static void be_not_built(be_result *r)
{
    if (!r) return;
    memset(r, 0, sizeof *r);
    r->cls = BE_NOT_KNOWN;
    snprintf(r->why, sizeof r->why, "not built yet");
}

int be_classify(const be_input *in, be_result *r)
{
    (void)in;
    be_not_built(r);
    return 0;
}

int be_from_root(const char *root_cache, be_result *r)
{
    (void)root_cache;
    be_not_built(r);
    return -1;
}

int be_from_live(be_result *r)
{
    be_not_built(r);
    return -1;
}

void be_sentence(const be_result *r, char *out, size_t n)
{
    (void)r;
    if (out && n) out[0] = 0;
}

int be_notifies(const be_result *r, int notify_clean)
{
    (void)r; (void)notify_clean;
    return 0;
}
