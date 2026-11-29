/* tests/burner_expert_unit.c - SRS Burner's expert pages (burner_expert.c), the pure parts alone: the firmware version,
 * the firmware file's name (and the kicker rule), the VRM label rule, the firmware date against the November 2025 change
 * (3.0 phase 12 triple check: the line is 2025-12-01, the day it was put back; the days in between, and a date no such file
 * can have, give no before / after), srs-root's list of the debug folder, the debug folder's folder names, an I2C bus in a
 * sysfs path, kernel text made safe (UTF-8, no C0 / C1 controls), the made-up root only with SRS_TESTING=1, and the VRM
 * warning's text. No card, no file, no device.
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
    CHECK(be_sensor_elsewhere("/sys/devices/pci0000:00/0000:00:14.0/usb1/1-4/1-4:1.0/0003:1B1C:1C08.0001/hwmon/hwmon5", "x") &&
          be_sensor_elsewhere("/sys/devices/platform/nct6775.656/hwmon/hwmon2", "corsairpsu"), "a USB device (by its path) and a power supply's driver: another device (L45)");
    CHECK(!be_sensor_elsewhere("/sys/devices/platform/asus-ec-sensors/hwmon/hwmon7", "asusec") && !be_sensor_elsewhere("/sys/devices/usbx/hwmon/hwmon1", "x") &&
          !be_sensor_elsewhere("/sys/devices/platform/usb/hwmon/hwmon1", "nct6799") && !be_sensor_elsewhere(NULL, NULL), "the board's chips (and no USB bus folder): the board's");
    CHECK(!be_label_vrm("VR MOS") && !be_label_vrm("CPU") && !be_label_vrm("") && !be_label_vrm(NULL) && !be_label_vrm("VR"), "other labels");

    {
        time_t now = 1795737600;   /* 2026-11-27 */
        CHECK(be_fw_date(1763510399, now, b, sizeof b) == BE_FW_BEFORE && !strcmp(b, "2025-11-18"), "2025-11-18 23:59:59 UTC: before the change");
        CHECK(be_fw_date(1763510400, now, b, sizeof b) == BE_FW_WINDOW && !strcmp(b, "2025-11-19"), "2025-11-19 00:00:00 UTC (the change): not known - undone and put back later");
        CHECK(be_fw_date(1764028800, now, b, sizeof b) == BE_FW_WINDOW && !strcmp(b, "2025-11-25"), "2025-11-25 (linux-firmware 20251125, the undo window): not known");
        CHECK(be_fw_date(1764547199, now, b, sizeof b) == BE_FW_WINDOW && !strcmp(b, "2025-11-30"), "2025-11-30 23:59:59: still not known");
        CHECK(be_fw_date(1764547200, now, b, sizeof b) == BE_FW_AFTER && !strcmp(b, "2025-12-01"), "2025-12-01 00:00:00 UTC (put back): after");
        CHECK(be_fw_date(1792627200, now, b, sizeof b) == BE_FW_AFTER && !strcmp(b, "2026-10-22"), "2026-10-22: after");
        CHECK(be_fw_date(0, now, b, sizeof b) == BE_FW_NODATE && !strcmp(b, "1970-01-01"), "the clock's zero (1970-01-01): no usable date");
        CHECK(be_fw_date(1, now, b, sizeof b) == BE_FW_NODATE, "1970-01-01 00:00:01: no usable date");
        CHECK(be_fw_date(1735689599, now, b, sizeof b) == BE_FW_NODATE && !strcmp(b, "2024-12-31"), "2024-12-31: before 2025, no usable date");
        CHECK(be_fw_date(1735689600, now, b, sizeof b) == BE_FW_BEFORE && !strcmp(b, "2025-01-01"), "2025-01-01: a usable date, before");
        CHECK(be_fw_date(4070908800, now, b, sizeof b) == BE_FW_NODATE && !strcmp(b, "2099-01-01"), "2099-01-01 (in the future): no usable date");
        CHECK(be_fw_date(now + 86400, now, b, sizeof b) == BE_FW_AFTER && be_fw_date(now + 86401, now, b, sizeof b) == BE_FW_NODATE, "up to a day ahead of the clock: still usable");
        CHECK(be_fw_date(-5, now, b, sizeof b) == BE_FW_NODATE, "a date before 1970: no usable date");
    }

    CHECK(be_debugfs_parse("# x\n0000:03:00.0 amdgpu_soft_min_sclk\n0000:03:00.0 amdgpu_soft_min_max_sclk\n", "0000:03:00.0", &a, &m) == 1 && a == 1 && m == 1,
          "srs-root's list: both files");
    CHECK(be_debugfs_parse("0000:03:00.0 -\n", "0000:03:00.0", &a, &m) == 1 && !a && !m, "looked, none there");
    CHECK(be_debugfs_parse("0000:0B:00.0 amdgpu_soft_min_sclk\r\n", "0000:0b:00.0", &a, &m) == 1 && a == 1 && !m, "upper-case address, CR LF");
    CHECK(be_debugfs_parse("0000:03:00.0 amdgpu_soft_min_sclkX\n0000:03:00.0  amdgpu_soft_min_max_sclk  \n", "0000:03:00.0", &a, &m) == 1 && !a && m == 1,
          "a longer name does not count; blanks around a name do");
    CHECK(be_debugfs_parse("# 0000:03:00.0 amdgpu_soft_min_sclk\n0000:04:00.0 amdgpu_soft_min_sclk\n", "0000:03:00.0", &a, &m) == 0 && !a && !m,
          "a note line and another card: not looked at");
    CHECK(be_debugfs_parse("", "0000:03:00.0", &a, &m) == 0 && be_debugfs_parse(NULL, "0000:03:00.0", &a, &m) == 0, "empty or none");

    {
        char drm[16];
        CHECK(!be_dri_folder("0", drm, sizeof drm, pci, sizeof pci) && !strcmp(drm, "card0") && !pci[0], "debug folder 0: card0 (its minor number)");
        CHECK(!be_dri_folder("63", drm, sizeof drm, pci, sizeof pci) && !strcmp(drm, "card63"), "63: card63");
        CHECK(be_dri_folder("64", drm, sizeof drm, pci, sizeof pci) && !drm[0], "64: neither (no primary or render minor)");
        CHECK(!be_dri_folder("128", drm, sizeof drm, pci, sizeof pci) && !strcmp(drm, "renderD128"), "128: renderD128");
        CHECK(be_dri_folder("192", drm, sizeof drm, pci, sizeof pci) && be_dri_folder("1000", drm, sizeof drm, pci, sizeof pci), "192, 1000: neither");
        CHECK(!be_dri_folder("0000:03:00.0", drm, sizeof drm, pci, sizeof pci) && !strcmp(pci, "0000:03:00.0") && !drm[0], "a PCI address folder");
        CHECK(be_dri_folder("zz:zz:zz.z", drm, sizeof drm, pci, sizeof pci) && be_dri_folder("`id`:11:11.1", drm, sizeof drm, pci, sizeof pci) &&
              be_dri_folder("", drm, sizeof drm, pci, sizeof pci) && be_dri_folder(NULL, drm, sizeof drm, pci, sizeof pci) && be_dri_folder("-1", drm, sizeof drm, pci, sizeof pci),
              "not hex, a command, empty, NULL, a sign: neither");
    }
    {
        char ad[48];
        CHECK(be_i2c_path("/sys/devices/pci0000:00/0000:00:14.0/i2c-0/0-0040/hwmon/hwmon9", ad, sizeof ad) && !strcmp(ad, "i2c-0"), "a chip under i2c-0: on an I2C bus");
        CHECK(be_i2c_path("/sys/devices/pci0000:00/0000:00:01.1/0000:03:00.0/i2c-12/12-0020/hwmon/hwmon4", ad, sizeof ad) && !strcmp(ad, "i2c-12"), "under a card's i2c-12");
        CHECK(!be_i2c_path("/sys/devices/platform/asus-ec-sensors/hwmon/hwmon7", ad, sizeof ad) && !ad[0], "a platform (EC) chip: not on I2C");
        CHECK(!be_i2c_path("/sys/devices/platform/i2c-designware.0/hwmon/hwmon1", ad, sizeof ad) && !be_i2c_path("/sys/devices/x/i2c-/hwmon", ad, sizeof ad) &&
              !be_i2c_path(NULL, ad, sizeof ad), "i2c-designware.0, i2c- alone, NULL: not an adapter folder");
        CHECK(be_i2c_path("/x/i2c-3", ad, sizeof ad) && !strcmp(ad, "i2c-3"), "an adapter folder at the end");
    }
    {
        char t1[64] = "VRM \x1b[31mred\x7f", t2[64] = "a\xc2\x9b" "b\xc2\x85" "c", t3[64] = "ok \xc3\xa9t\xc3\xa9", t4[64] = "bad \xff\xe9 \xed\xa0\x80 \xc0\xaf \xe2\x82";
        be_clean_text(t1); be_clean_text(t2); be_clean_text(t3); be_clean_text(t4);
        CHECK(!strcmp(t1, "VRM ?[31mred?"), "C0 controls and DEL: '?'");
        CHECK(!strcmp(t2, "a?b?c"), "C1 controls (U+009B, U+0085): '?'");
        CHECK(!strcmp(t3, "ok \xc3\xa9t\xc3\xa9"), "real UTF-8 (été) stays");
        CHECK(!strcmp(t4, "bad ?? ??? ?? ??"), "not UTF-8 (stray bytes, a surrogate, overlong, cut short): '?' each");
        be_clean_text(NULL);
    }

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
