/* tests/pd_bd_stub.c - a stand-in for gpu_tune.c's gtune_bd_send, for the tests that link perf_data.c (the sampler asks
 * srs-burnerd for the NVMe power states, 4.2.2: perf_data.c -> cpu_hwread_client.c -> gtune_bd_send) without linking gpu_tune.c
 * (as tests/cpu_mon_unit.c does). It counts the asks and answers with the text of $PDH_STUB_REPLY (unset = "no socket", as
 * gtune_bd_send's -1). The real service is never reached.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply);
int pd_stub_asks;
char pd_stub_req[200];

int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply)
{
    const char *r = getenv("PDH_STUB_REPLY");
    (void)wait_ms;
    pd_stub_asks++;
    snprintf(pd_stub_req, sizeof pd_stub_req, "%s %s", sock, req);
    *reply = r ? strdup(r) : NULL;
    return r ? 0 : -1;
}
