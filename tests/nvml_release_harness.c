/* tests/nvml_release_harness.c - SRS 3.0 phase 11 triple check: burner_nvml.c built the RELEASE way (test_build 0: NVML is
 * found by its soname through the loader's search path, as srs-burnerd's release build does it), but with a soname of its
 * own (-DBN_NVML_SONAME="libsrs-test-nvml.so.1"), so that even a search that went wrong could never reach a system
 * library: no file of that name exists outside the test's scratch folder. tests/burnerd-nvidia-test.sh builds it with the
 * stand-in (tests/nvml_stub.c) copied to that name in a scratch folder named by LD_LIBRARY_PATH.
 *
 *   nvml-release-harness ROOT        (ROOT: the made-up /sys/module/nvidia/version; the library's owner = this user)
 *
 * Prints the card's NVML fields as the service would see them, and every mapped file whose name holds nvml, nvidia or
 * cuda ("map: PATH"), so the test can check that only the scratch copy was loaded. Test code only; never installed.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner_nvml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    bc_card c;
    char line[600];
    FILE *f;
    if (argc != 2) { fprintf(stderr, "usage: %s ROOT\n", argv[0]); return 2; }
    bn_configure(0, NULL, NULL);
    bn_set_env(argv[1], (long)getuid());
    memset(&c, 0, sizeof c);
    bc_nv_clear(&c);
    c.cap_w = c.cap_min_w = c.cap_max_w = c.cap_default_w = BC_NONE;
    c.cap_uw = -1;
    snprintf(c.pci, sizeof c.pci, "0000:01:00.0");
    c.vendor = "nvidia";
    c.vendor_id = 0x10de; c.device_id = 0x2684; c.sub_vendor = 0x1eae; c.sub_device = 0x8811;
    bn_fill(&c);
    printf("nv %d\nwhy %s\ncore %d %d %d\npower %d default %d default_mw %lld\n", c.nv, c.nv_why, c.nv_core_off, c.nv_r_core[0], c.nv_r_core[1],
           c.cap_w, c.cap_default_w, c.nv_default_mw);
    if ((f = fopen("/proc/self/maps", "re"))) {
        while (fgets(line, sizeof line, f)) {
            char *p = strchr(line, '/');
            if (p && (strstr(p, "nvml") || strstr(p, "nvidia") || strstr(p, "cuda"))) { p[strcspn(p, "\n")] = 0; printf("map: %s\n", p); }
        }
        fclose(f);
    }
    return 0;
}
