/* tests/burner_profile_unit.c - the readers and writers of SRS Burner's profiles (burner_profile.c) and of the service's
 * start-up profile record (burnerd_boot.c bb_record_ok), on made-up text only: names, the file format both ways, a
 * search result (only the searched value), Tux Burner's AMD and NVIDIA profiles (facts of its file shape, made-up
 * values), LACT's settings file (names, the card's key), the LACT entry SRS writes. Built with ASan + UBSan.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_profile.h"
#include "burnerd_boot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, fails;
#define CHECK(c, what) do { checks++; if (!(c)) { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static const char result[] =
    "{\"format\":\"srs-burner-result\",\"format_version\":1,\"kind\":\"undervolt\",\"run\":\"undervolt-20261125-101010-w1\","
    "\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\",\"name\":\"Made-Up\"},"
    "\"values\":{\"voltage_offset_mv\":-60},\"other_values_during_search\":{\"sclk_offset_mhz\":0,\"mclk_max_mhz\":1250,\"power_limit_w\":374},"
    "\"tier\":null,\"checked\":true,\"checked_by\":{\"test\":\"SRS GPU Burnin (vulkan)\",\"seconds_per_step\":60,\"step\":10,\"margin\":20,\"final_check_s\":600,"
    "\"final_check\":\"passed (600 s)\"}}";

int main(void)
{
    bpf_profile p, q;
    char why[300], buf[8192], names[8][64], key[160];
    int n;

    /* names */
    CHECK(bpf_name_ok("uv 1124", why, sizeof why), "a plain name");
    CHECK(bpf_name_ok("Balanced (-90 mV)+", why, sizeof why), "brackets, plus, dot-free");
    CHECK(!bpf_name_ok("", why, sizeof why) && !bpf_name_ok(" a", why, sizeof why) && !bpf_name_ok("a ", why, sizeof why), "empty, leading/trailing space");
    CHECK(!bpf_name_ok("a/b", why, sizeof why) && !bpf_name_ok("a\nb", why, sizeof why) && !bpf_name_ok("..", why, sizeof why) && !bpf_name_ok("---", why, sizeof why), "slash, newline, dots, dashes only");
    CHECK(!bpf_name_ok("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", why, sizeof why), "49 characters");
    bpf_slug("Uv  1124 (B)", buf, sizeof buf);
    CHECK(!strcmp(buf, "uv-1124-b-"), "slug: lower case, runs of others one '-'");
    bpf_slug(".hidden", buf, sizeof buf);
    CHECK(buf[0] != '.', "slug never starts with a dot");

    /* a search result: only the searched value */
    CHECK(!bpf_from_result(result, NULL, &p, why, sizeof why), "the result is read");
    CHECK(p.v[BPV_VO] == -60 && p.v[BPV_POWER] == BPF_NONE && p.v[BPV_SCLK] == BPF_NONE && p.v[BPV_MCLK] == BPF_NONE, "only -60 mV, NOT the 374 W of the search");
    CHECK(p.checked && strstr(p.checked_by, "final check 10 min: passed (600 s)"), "checked, and how");
    CHECK(!strcmp(p.name, "undervolt 20261125 101010"), "the default name from the run (its date and time)");
    CHECK(!strcmp(p.pci, "0000:0c:00.0") && p.sdid == 0x5678, "the card");
    {
        char r2[sizeof result + 40];
        snprintf(r2, sizeof r2, "%s", result);
        memcpy(strstr(r2, "-60"), "-99", 3);
        CHECK(!bpf_from_result(r2, "x", &p, why, sizeof why), "-99 is read");
        memcpy(strstr(r2, "\"checked\":true"), "\"checked\":fals", 14);
        CHECK(bpf_from_result(r2, "x", &p, why, sizeof why) || !p.checked, "checked false (or broken) is not checked");
    }
    {
        char r3[sizeof result + 40];
        snprintf(r3, sizeof r3, "%s", result);
        memcpy(strstr(r3, "-60"), "-130", 3);   /* "-130" over "-60": -13 plus a broken rest is fine too */
        CHECK(bpf_from_result("{\"format\":\"srs-burner-result\",\"format_version\":1,\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                              "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-130}}", "x", &p, why, sizeof why) == -1,
              "a result deeper than -110 mV is refused");
        CHECK(bpf_from_result("{\"format\":\"srs-burner-result\",\"format_version\":1,\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                              "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-60,\"power_limit_w\":300}}", "x", &p, why, sizeof why) == -1,
              "a result with two values is refused");
        CHECK(bpf_from_result("{\"format\":\"srs-burner-result\",\"format_version\":2}", "x", &p, why, sizeof why) == -1, "another format version");
        CHECK(bpf_from_result(result, "a/b", &p, why, sizeof why) == -1, "a bad name for it");
    }

    /* the file format both ways */
    CHECK(!bpf_from_result(result, "uv found", &p, why, sizeof why), "for the round trip");
    p.tier = BPT_BALANCED;
    snprintf(p.note, sizeof p.note, "a \"quoted\" note \\ with a backslash");
    CHECK(!bpf_format(&p, buf, sizeof buf), "formatted");
    CHECK(!bpf_parse(buf, &q, why, sizeof why) && !strcmp(q.name, "uv found") && q.v[BPV_VO] == -60 && q.tier == BPT_BALANCED && q.checked && !strcmp(q.note, p.note),
          "read back the same (name, value, tier, checked, a quoted note)");
    CHECK(bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                    "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{}}", &q, why, sizeof why) == -1, "a profile with no value");
    CHECK(bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                    "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-90},\"checked\":true}", &q, why, sizeof why) == 0 && !q.checked,
          "\"checked\" without a \"checked by\" text is not believed");
    CHECK(bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0/../x\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                    "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-90}}", &q, why, sizeof why) == -1, "a PCI address with a path");
    CHECK(bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                    "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-90},\"tier\":\"turbo\"}", &q, why, sizeof why) == -1, "an unknown tier");
    CHECK(bpf_parse("{\"format\":\"srs-burner-profile\" trailing", &q, why, sizeof why) == -1, "broken JSON");

    /* Tux Burner's AMD profile (made-up values in its shape) */
    {
        static const char tb[] = "{\"format_version\": 1, \"profile_id\": \"amd-ladder-balanced\", \"display_name\": \"ladder-balanced - VDDGFX -70 mV\", "
            "\"profile_source\": \"auto-uv-final\", \"gpu_identity\": {\"name\": \"Made-Up\", \"pci_bus_id\": \"00000000:0C:00.0\"}, \"power_limit_w\": 374, "
            "\"amd\": {\"voltage_offset_mv\": -70, \"sclk_offset_mhz\": 0, \"mclk_max_mhz\": 1300}, \"final_verified\": true, "
            "\"verification_status\": \"verified (OpenCL ladder only)\", \"profile_tier\": \"balanced\"}";
        CHECK(bpf_from_tux(tb, &p, why, sizeof why) == 0, "Tux Burner AMD profile read");
        CHECK(p.v[BPV_VO] == -70 && p.v[BPV_SCLK] == BPF_NONE && p.v[BPV_MCLK] == 1300 && p.v[BPV_POWER] == BPF_NONE, "voltage, memory clock; clock offset 0 left out; power NOT a value");
        CHECK(!p.checked && strstr(p.checked_by, "not checked by SRS") && strstr(p.note, "374 W (not taken over"), "never checked; the power limit only in the note");
        CHECK(!strcmp(p.pci, "0000:0c:00.0") && p.tier == BPT_BALANCED && !strcmp(p.name, "tb amd-ladder-balanced"), "PCI address (NVML form, upper case) made plain; tier; name");
        CHECK(bpf_from_tux("{\"profile_id\": \"nv\", \"points\": [[800, 1800]], \"final_verified\": true}", &p, why, sizeof why) == 1 && strstr(why, "NVIDIA"), "an NVIDIA curve profile: cannot be imported");
        CHECK(bpf_from_tux("{\"foo\": 1}", &p, why, sizeof why) == -1, "not a Tux Burner profile");
        CHECK(bpf_from_tux("{\"profile_id\": \"x\", \"amd\": {\"voltage_offset_mv\": \"-70\"}}", &p, why, sizeof why) == 1, "a voltage offset that is not a number");
        CHECK(bpf_tux_power(tb) == 374, "its power limit, for the note");
    }

    /* LACT's settings file */
    {
        static const char y[] = "version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-0000:0c:00.0:\n    power_cap: 304.0\n"
                                "profiles:\n  Game:\n    gpus:\n      1002:7550-1234:5678-0000:0c:00.0:\n        voltage_offset: -121\n"
                                "  'quoted name':\n    gpus: {}\n  \"x:y\":\n    gpus: {}\ncurrent_profile: Game\n";
        n = bpf_lact_scan(y, "0000:0c:00.0", names, 8, key, sizeof key);
        CHECK(n == 3 && !strcmp(names[0], "Game") && !strcmp(names[1], "quoted name") && !strcmp(names[2], "x:y"), "LACT's profile names (quoted ones too)");
        CHECK(!strcmp(key, "1002:7550-1234:5678-0000:0c:00.0"), "the card's key as LACT's file has it");
        CHECK(bpf_lact_scan("profiles: {}\n", "0000:0c:00.0", names, 8, key, sizeof key) == 0, "no profiles ({})");
        CHECK(bpf_lact_scan("hello world\n", "0000:0c:00.0", names, 8, key, sizeof key) == -1, "not LACT's file");
        CHECK(bpf_lact_scan("profiles: {Game: {}}\n", "0000:0c:00.0", names, 8, key, sizeof key) == 0, "flow style: not read (no names)");
    }
    /* the LACT entry */
    CHECK(!bpf_from_result(result, "uv found", &p, why, sizeof why), "for the LACT entry");
    p.v[BPV_POWER] = 250;
    bpf_lact_key(&p, key, sizeof key);
    CHECK(!strcmp(key, "1002:7550-1234:5678-0000:0c:00.0"), "LACT's key for the card");
    CHECK(!bpf_lact_fragment(&p, "srs-uv-20261125", key, "2026-11-25 10:00", buf, sizeof buf), "the entry");
    CHECK(strstr(buf, "profiles:\n  srs-uv-20261125:\n    gpus:\n      1002:7550-1234:5678-0000:0c:00.0:\n        power_cap: 250.0\n        voltage_offset: -60\n") != NULL,
          "a profiles: entry with only the profile's values");
    CHECK(!strstr(buf, "fan_control") && !strstr(buf, "performance_level"), "no fan or performance-level setting (LACT keeps its own)");
    CHECK(bpf_lact_fragment(&p, "bad name", key, "x", buf, sizeof buf) == -1 && bpf_lact_fragment(&p, "-x", key, "x", buf, sizeof buf) == -1, "bad LACT names refused");
    CHECK(bpf_lact_fragment(&p, "ok", "a\"b", "x", buf, sizeof buf) == -1, "a key with a quote refused");
    bpf_lact_default_name(&p, "20261125", buf, sizeof buf);
    CHECK(!strcmp(buf, "srs-uv-found-20261125") && bpf_lact_name_ok(buf), "the default LACT name");

    /* the service's start-up profile record */
    {
        static const char rec[] = "# x\nuid = 1000\npci = 0000:0c:00.0\nids = 1002 7550 1234 5678\nname = uv found\nvo = -60\nsclk = -\nmclk = -\npower = -\n"
                                  "state = on\nwhy = -\ndone_boot = 0123abcd-0000-4000-8000-000000000001\napplying = -\nlast = -\nset_at = 1764000000\n";
        char r2[sizeof rec + 40];
        CHECK(!bb_record_ok(rec, why, sizeof why), "a start-up record the service writes");
        snprintf(r2, sizeof r2, "%s", rec);
        memcpy(strstr(r2, "vo = -60"), "vo = -61", 8);
        CHECK(!bb_record_ok(r2, why, sizeof why), "another value");
        CHECK(bb_record_ok("uid = 1000\n", why, sizeof why) == -1, "a key missing");
        snprintf(r2, sizeof r2, "%suid = 5\n", rec);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "a key twice");
        snprintf(r2, sizeof r2, "%s", rec);
        memcpy(strstr(r2, "state = on"), "state = ?!", 10);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "a state that is not on/off");
        snprintf(r2, sizeof r2, "%s", rec);
        memcpy(strstr(r2, "vo = -60"), "vo = -9x", 8);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "a value that is not a number");
        CHECK(bb_record_ok("uid = 1\npci = 0000:0c:00.0\nids = 1002 7550 1234 5678\nname = x\nvo = -\nsclk = -\nmclk = -\npower = -\nstate = on\n", why, sizeof why) == -1, "no value set");
    }
    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
