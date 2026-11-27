/* tests/burner_expert_unit.c - SRS Burner's expert pages (burner_expert.c), the pure parts alone: the firmware version,
 * the firmware file's name (and the kicker rule), the VRM label rule, the firmware date and the November 2025 line, srs-root's
 * list of the debug folder, the debug folder's name file, the made-up root only with SRS_TESTING=1, and the VRM warning's
 * text. No card, no file, no device.
 *
 *   tests/burner_expert_unit
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_expert.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* gpu_top.c (linked for the gpu_metrics decoder) names the PCI ids list of lists.c: none here */
const char *srs_ids_path(const char *file, char *out, size_t n, const char **src);
const char *srs_ids_path(const char *file, char *out, size_t n, const char **src) { (void)file; if (n) out[0] = 0; if (src) *src = NULL; return NULL; }

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok    %s\n", what); else { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

int main(void)
{
    char raw[24], ver[24], b[200], pci[16];
    int ip[3], a, m, i;
    const char *h, *t;

    CHECK(!be_fw_decode("0x00685000\n", raw, sizeof raw, ver, sizeof ver) && !strcmp(raw, "0x00685000") && !strcmp(ver, "104.80.0"),
          "firmware 0x00685000 = 104.80.0 (an RX 9070 XT's firmware)");
    CHECK(!be_fw_decode("  0x004e5300 \n", raw, sizeof raw, ver, sizeof ver) && !strcmp(ver, "78.83.0"), "blanks around it");
    CHECK(be_fw_decode("", raw, sizeof raw, ver, sizeof ver) && !raw[0] && !ver[0], "empty: not a version");
    CHECK(be_fw_decode("-1", raw, sizeof raw, ver, sizeof ver), "a negative number: not a version");
    CHECK(be_fw_decode("0x1ffffffff", raw, sizeof raw, ver, sizeof ver), "more than 32 bits: not a version");
    CHECK(be_fw_decode("0x68z", raw, sizeof raw, ver, sizeof ver) && be_fw_decode("abc", raw, sizeof raw, ver, sizeof ver), "not a number");
    CHECK(be_fw_decode(NULL, raw, sizeof raw, ver, sizeof ver), "NULL");

    ip[0] = 14; ip[1] = 0; ip[2] = 3;
    be_fw_name(ip, 0x7550, 0xc0, b, sizeof b); CHECK(!strcmp(b, "amdgpu/smu_14_0_3.bin"), "RX 9070 series (0x7550 rev c0): smu_14_0_3.bin");
    be_fw_name(ip, 0x7551, 0xc8, b, sizeof b); CHECK(!strcmp(b, "amdgpu/smu_14_0_3_kicker.bin"), "0x7551 rev c8: the kicker file");
    be_fw_name(ip, 0x7551, 0xc0, b, sizeof b); CHECK(!strcmp(b, "amdgpu/smu_14_0_3.bin"), "0x7551 another revision: the plain file");
    ip[0] = 13; ip[1] = 0; ip[2] = 0;
    be_fw_name(ip, 0x744b, 0x00, b, sizeof b); CHECK(!strcmp(b, "amdgpu/smu_13_0_0_kicker.bin"), "0x744b rev 00: smu_13_0_0_kicker.bin");
    ip[0] = -1;
    be_fw_name(ip, 0x7550, 0xc0, b, sizeof b); CHECK(!b[0], "no IP version: no name");
    ip[0] = 100; ip[1] = 0; ip[2] = 0;
    be_fw_name(ip, 0x7550, 0xc0, b, sizeof b); CHECK(!b[0], "an IP version out of range: no name");

    CHECK(be_label_vrm("VRM") && be_label_vrm("VRM HS") && be_label_vrm("vrm east") && be_label_vrm("CPU VRM"), "labels with VRM, any case");
    CHECK(!be_label_vrm("VR MOS") && !be_label_vrm("CPU") && !be_label_vrm("") && !be_label_vrm(NULL) && !be_label_vrm("VR"), "other labels");

    CHECK(be_fw_date(1763510399, b, sizeof b) == 0 && !strcmp(b, "2025-11-18"), "2025-11-18 23:59:59 UTC: before the change");
    CHECK(be_fw_date(1763510400, b, sizeof b) == 1 && !strcmp(b, "2025-11-19"), "2025-11-19 00:00:00 UTC: on the day of the change");
    CHECK(be_fw_date(1792627200, b, sizeof b) == 1 && !strcmp(b, "2026-10-22"), "2026-10-22: after");

    CHECK(be_debugfs_parse("# x\n0000:03:00.0 amdgpu_soft_min_sclk\n0000:03:00.0 amdgpu_soft_min_max_sclk\n", "0000:03:00.0", &a, &m) == 1 && a == 1 && m == 1,
          "srs-root's list: both files");
    CHECK(be_debugfs_parse("0000:03:00.0 -\n", "0000:03:00.0", &a, &m) == 1 && !a && !m, "looked, none there");
    CHECK(be_debugfs_parse("0000:0B:00.0 amdgpu_soft_min_sclk\r\n", "0000:0b:00.0", &a, &m) == 1 && a == 1 && !m, "upper-case address, CR LF");
    CHECK(be_debugfs_parse("0000:03:00.0 amdgpu_soft_min_sclkX\n0000:03:00.0  amdgpu_soft_min_max_sclk  \n", "0000:03:00.0", &a, &m) == 1 && !a && m == 1,
          "a longer name does not count; blanks around a name do");
    CHECK(be_debugfs_parse("# 0000:03:00.0 amdgpu_soft_min_sclk\n0000:04:00.0 amdgpu_soft_min_sclk\n", "0000:03:00.0", &a, &m) == 0 && !a && !m,
          "a note line and another card: not looked at");
    CHECK(be_debugfs_parse("", "0000:03:00.0", &a, &m) == 0 && be_debugfs_parse(NULL, "0000:03:00.0", &a, &m) == 0, "empty or none");

    CHECK(!be_dri_name_pci("amdgpu dev=0000:03:00.0 unique=0000:03:00.0\n", pci, sizeof pci) && !strcmp(pci, "0000:03:00.0"), "the debug folder's name file");
    CHECK(be_dri_name_pci("amdgpu dev=03:00.0 unique=x", pci, sizeof pci) && !pci[0], "a short address: none");
    CHECK(be_dri_name_pci("dev=", pci, sizeof pci) && be_dri_name_pci(NULL, pci, sizeof pci), "nothing after dev=");

    unsetenv("SRS_TESTING");
    setenv("SRS_TEST_SYSFS_ROOT", "/tmp/made-up", 1);
    CHECK(!strcmp(be_root(), ""), "without SRS_TESTING=1 the made-up root is ignored");
    setenv("SRS_TESTING", "1", 1);
    CHECK(!strcmp(be_root(), "/tmp/made-up"), "with SRS_TESTING=1 it is used");
    setenv("SRS_TEST_SYSFS_ROOT", "relative/root", 1);
    CHECK(!strcmp(be_root(), ""), "a relative root is ignored");
    setenv("SRS_TESTING", "yes", 1);
    setenv("SRS_TEST_SYSFS_ROOT", "/tmp/made-up", 1);
    CHECK(!strcmp(be_root(), ""), "SRS_TESTING must be exactly 1");

    for (i = 0, a = 0; (t = be_warn_par(i, &h)); i++) {
        a += strstr(t, "I2C") != NULL;
        CHECK(h && h[0] && strlen(t) > 80, "a warning paragraph with its lead-in");
    }
    CHECK(i == 5 && a >= 1, "five paragraphs; I2C named");
    CHECK(be_warn_par(-1, &h) == NULL && be_warn_par(99, &h) == NULL, "out of range: none");
    {
        char *buf = NULL;
        size_t n = 0;
        FILE *f = open_memstream(&buf, &n);
        be_warn_print(f);
        fclose(f);
        CHECK(buf && !strncmp(buf, "==== " BE_WARN_TITLE " ====\n", strlen(BE_WARN_TITLE) + 11), "the printed warning starts with its title");
        CHECK(buf && strstr(buf, "SMBus") && strstr(buf, "Warranty.") && strstr(buf, "every time you open this page"), "  ... SMBus, warranty, every time");
        CHECK(buf && !strstr(buf, "show again") && !strstr(buf, "remember"), "  ... no \"don't show again\"");
        free(buf);
    }
    CHECK(be_expert_par(&h) && !strcmp(h, "The expert pages."), "the expert setting's one more paragraph");

    printf(fails ? "SOME FAILED (%d)\n" : "ALL OK\n", fails);
    return fails != 0;
}
