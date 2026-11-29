/* tests/burner_profile_unit.c - the readers and writers of SRS Burner's profiles (burner_profile.c) and of the service's
 * start-up profile record (burnerd_boot.c bb_record_ok), on made-up text only: names, the file format both ways, a
 * search result (only the searched value), Tux Burner's AMD and NVIDIA profiles (facts of its file shape, made-up
 * values), LACT's settings file (names, the card's key), the LACT entry SRS writes. Built with ASan + UBSan.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_profile.h"
#include "burnerd_boot.h"

#include <locale.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int checks, fails;
#define CHECK(c, what) do { checks++; if (!(c)) { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

/* a copy of text with the first "old" replaced by "new" of the same length (for one broken field in a good file) */
static const char *swap(const char *text, const char *old, const char *new)
{
    static char two[2][4096];   /* two in turn: swap(swap(...)) reads one and writes the other */
    static int k;
    char *b = two[k ^= 1], *at;
    snprintf(b, sizeof two[0], "%s", text);
    if (strlen(old) != strlen(new) || !(at = strstr(b, old))) { printf("  FAIL  the test's own text: \"%s\" not found\n", old); fails++; return b; }
    memcpy(at, new, strlen(new));
    return b;
}

static const char result[] =
    "{\"format\":\"srs-burner-result\",\"format_version\":1,\"kind\":\"undervolt\",\"run\":\"undervolt-20261125-101010-w1\","
    "\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\",\"name\":\"Made-Up\"},"
    "\"values\":{\"voltage_offset_mv\":-60},\"other_values_during_search\":{\"sclk_offset_mhz\":0,\"mclk_max_mhz\":1250,\"power_limit_w\":374},"
    "\"tier\":null,\"checked\":true,\"checked_by\":{\"test\":\"SRS GPU Burnin (vulkan)\",\"seconds_per_step\":60,\"step\":10,\"margin\":20,\"final_check_s\":600,"
    "\"final_check\":\"passed (600 s)\"}}";

int main(void)
{
    bpf_profile p, q;
    char why[300], buf[8192], key[200];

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
    {   /* the locale must not matter: the window runs in the user's (gtk_init calls setlocale), the command line in "C".
           A Turkish locale lowers "I" to a dotless i with <ctype.h>; an ISO 8859 one takes bytes above 0x7f as letters */
        static const char *const loc[] = { "tr_TR.UTF-8", "tr_TR.utf8", "tr_TR", "et_EE.iso885915", "de_DE.iso88591", "en_US.iso88591", NULL };
        int i, tried = 0;
        for (i = 0; loc[i]; i++) {
            if (!setlocale(LC_ALL, loc[i])) continue;
            tried++;
            bpf_slug("MINE", buf, sizeof buf);
            CHECK(!strcmp(buf, "mine"), "slug of MINE is mine in every locale");
            CHECK(!bpf_name_ok("caf\xe9", why, sizeof why) && !bpf_name_ok("\xc4\xb1x", why, sizeof why), "bytes above 0x7f are no name characters in any locale");
            CHECK(bpf_tier_parse("EFFICIENCY") == BPT_EFFICIENCY && bpf_tier_parse("BALANCED") == BPT_BALANCED, "tier words in capitals in every locale");
        }
        setlocale(LC_ALL, "C");
        if (!tried) printf("  skip  no Turkish or ISO 8859 locale is installed here: the locale checks ran in \"C\" only\n");
        else printf("  (the locale checks ran in %d locale%s)\n", tried, tried == 1 ? "" : "s");
        bpf_slug("MINE", buf, sizeof buf);
        CHECK(!strcmp(buf, "mine") && !bpf_name_ok("caf\xe9", why, sizeof why), "the same in \"C\"");
        CHECK(bpf_same_file("Card Now", "card now") && !bpf_same_file("a", "b"), "names that differ only in case are the same file");
    }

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
        CHECK(bpf_from_result("{\"format\":\"srs-burner-result\",\"format_version\":1,\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                              "\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"power_limit_w\":250},\"checked\":true}", "x", &p, why, sizeof why) == -1,
              "a result that names only a power limit is refused (no search of SRS finds one)");
        CHECK(bpf_from_result(result, "a/b", &p, why, sizeof why) == -1, "a bad name for it");
        /* Gemini p4 G2: a name given for the result is checked as given, never first cut to 48 characters (the window's
           name field takes 64) */
        CHECK(bpf_from_result(result, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &p, why, sizeof why) == -1 && strstr(why, "at most 48 characters"),
              "a given name of 49 characters is refused (before: saved cut to 48)");
        CHECK(bpf_from_result(result, "Undervolt found on the made-up card, checked 600 s, margin 20", &p, why, sizeof why) == -1 && strstr(why, "at most 48 characters"),
              "a given name of 61 characters is refused, and says why");
        CHECK(!bpf_from_result(result, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab", &p, why, sizeof why) && strlen(p.name) == 48 && p.name[47] == 'b',
              "a given name of 48 characters is kept whole");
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
    {   /* Gemini p4 G1: a PCI address and the four ids are hex digits in every place (sscanf %x and strtoul let spaces,
           + and - signs and a second 0x through), in a profile file and in a search result alike */
        static const char prof[] = "{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\","
                                   "\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-90}}";
        static const char *const badpci[] = { "-001:-1:-1.0", "+000:+c:+0.0", "0x00:0c:00.0", " 000: c:00.0", "0000:0c:0 .0", "0000:0g:00.0", "0000-0c:00.0", NULL };
        static const char *const badid[] = { "0x+123", "0x-000", "0x  12", "0x 123", "0x0x12", "0x12 3", "0x12g3", "0X1002", NULL };
        char m[120];
        int i;
        CHECK(!bpf_parse(prof, &q, why, sizeof why) && !bpf_from_result(result, "x", &p, why, sizeof why), "the two good texts these checks break one field of");
        for (i = 0; badpci[i]; i++) {
            snprintf(m, sizeof m, "the PCI address \"%s\" is refused, in a profile and in a result", badpci[i]);
            CHECK(bpf_parse(swap(prof, "0000:0c:00.0", badpci[i]), &q, why, sizeof why) == -1 && strstr(why, "PCI address is missing or wrong") &&
                  bpf_from_result(swap(result, "0000:0c:00.0", badpci[i]), "x", &p, why, sizeof why) == -1 && strstr(why, "PCI address is missing or wrong"), m);
        }
        for (i = 0; badid[i]; i++) {
            snprintf(m, sizeof m, "the PCI id \"%s\" is refused, in a profile and in a result", badid[i]);
            CHECK(bpf_parse(swap(prof, "0x7550", badid[i]), &q, why, sizeof why) == -1 && strstr(why, "four PCI ids are missing or wrong") &&
                  bpf_from_result(swap(result, "0x7550", badid[i]), "x", &p, why, sizeof why) == -1 && strstr(why, "four PCI ids are missing or wrong"), m);
        }
        CHECK(!bpf_parse(swap(swap(prof, "0000:0c:00.0", "00AB:0C:1F.7"), "0x7550", "0x75Ff"), &q, why, sizeof why) && !strcmp(q.pci, "00AB:0C:1F.7") && q.did == 0x75ff,
              "upper-case hex digits are still read (as before)");
    }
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
        CHECK(p.did == 0 && !bpf_tux_model_ok(&p, 0x1002, 0x7550, why, sizeof why) && strstr(why, "does not say"), "no pci_device_id: the model is unknown, so it is skipped");
        {   /* the card model: Tux Burner writes device and vendor id in one ("0x75501002"); the plain device id is read too */
            static const char *const ids[] = { "\"0x75501002\"", "\"0x7550\"", "\"0x744c1002\"", "\"0x744c\"", "\"0x75501234\"", "\"zz\"", "30032", NULL };
            static const int want[] = { 1, 1, 0, 0, 0, 0, 1 };
            int i;
            for (i = 0; ids[i]; i++) {
                char t2[900];
                snprintf(t2, sizeof t2, "{\"profile_id\": \"m\", \"gpu_identity\": {\"name\": \"Radeon RX 7900 XTX\", \"pci_bus_id\": \"0000:0c:00.0\", "
                                        "\"pci_device_id\": %s}, \"amd\": {\"voltage_offset_mv\": -100}}", ids[i]);
                CHECK(bpf_from_tux(t2, &p, why, sizeof why) == 0 && bpf_tux_model_ok(&p, 0x1002, 0x7550, why, sizeof why) == want[i], ids[i]);
            }
        }
        CHECK(bpf_from_tux("{\"profile_id\": \"x\", \"amd\": {\"voltage_offset_mv\": 50}}", &p, why, sizeof why) == 1 && strstr(why, "positive"), "a positive voltage offset (a raised voltage) is refused");
        CHECK(bpf_from_tux("{\"profile_id\": \"x\", \"amd\": {\"voltage_offset_mv\": -50.9, \"sclk_offset_mhz\": 99.9, \"mclk_max_mhz\": 1300.7}}", &p, why, sizeof why) == 0 &&
              p.v[BPV_VO] == -50 && p.v[BPV_SCLK] == 99 && p.v[BPV_MCLK] == 1300, "fractions are cut toward 0: -50.9 mV is -50, never -51");
        CHECK(bpf_from_tux("{\"profile_id\": \"x\", \"amd\": {\"voltage_offset_mv\": 0.9}}", &p, why, sizeof why) == 0 && p.v[BPV_VO] == 0, "+0.9 mV is 0");
    }

    /* LACT's settings file */
    {
        static const char y[] = "version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-0000:0c:00.0:\n    power_cap: 304.0\n"
                                "profiles:\n  Game:\n    gpus:\n      1002:7550-1234:5678-0000:0c:00.0:\n        voltage_offset: -121\n"
                                "  'quoted name':\n    gpus: {}\n  \"x:y\":\n    gpus: {}\ncurrent_profile: Game\n";
        CHECK(bpf_lact_has(y, "Game", "1002:7550-1234:5678-0000:0c:00.0", key, sizeof key, NULL) == 1 && bpf_lact_has(y, "quoted name", NULL, NULL, 0, NULL) == 1 &&
              bpf_lact_has(y, "x:y", NULL, NULL, 0, NULL) == 1, "LACT's profile names are found (quoted ones too)");
        CHECK(bpf_lact_has(y, "game", NULL, NULL, 0, NULL) == 0 && bpf_lact_has(y, "gpus", NULL, NULL, 0, NULL) == 0 && bpf_lact_has(y, "power_cap", NULL, NULL, 0, NULL) == 0 &&
              bpf_lact_has(y, "current_profile", NULL, NULL, 0, NULL) == 0, "another case, and keys that are not profile names: not found");
        CHECK(bpf_lact_has(y, NULL, "1002:7550-1234:5678-0000:0c:00.0", key, sizeof key, NULL) == 0 && !strcmp(key, "1002:7550-1234:5678-0000:0c:00.0"), "the card's key as LACT's file has it");
        {   /* RTM review L74: LACT never removes an entry - an earlier card of another model in the same slot */
            static const char y2[] = "version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:744C-1234:5678-0000:0c:00.0:\n    power_cap: 300.0\n"
                                     "  1002:7550-1234:5678-0000:0C:00.0:\n    power_cap: 304.0\n  1002:7480-1234:5678-0000:0c:00.0:\n    power_cap: 200.0\nprofiles:\n  A:\n    gpus: {}\n";
            int other = 0;
            CHECK(bpf_lact_has(y2, NULL, "1002:7550-1234:5678-0000:0c:00.0", key, sizeof key, &other) == 0 && !strcmp(key, "1002:7550-1234:5678-0000:0C:00.0") && other,
                  "only this card's own key (all four ids, any case), never the last key with the same address; the other card's is noted");
            CHECK(bpf_lact_has(y2, NULL, "1002:7551-1234:5678-0000:0c:00.0", key, sizeof key, &other) == 0 && !key[0] && other,
                  "  ... a card LACT has no key for: none taken (SRS writes its own), the other cards noted");
            CHECK(bpf_lact_has(y2, NULL, "1002:7550-1234:5678-0000:0d:00.0", key, sizeof key, &other) == 0 && !key[0] && !other, "  ... another address: nothing");
        }
        {   /* the owner's decision of 2026-11-28: the fan block of LACT's MAIN settings for this card, copied unchanged */
            static const char y3[] =
                "version: 7\ndaemon:\n  log_level: info\ngpus:\n"
                "  1002:744C-1234:5678-0000:0c:00.0:\n    fan_control_enabled: true\n    fan_control_settings:\n      mode: static\n      static_speed: 0.9\n"
                "  1002:7550-1234:5678-0000:0c:00.0:\n    fan_control_enabled: true\n    fan_control_settings:\n      mode: curve\n      temperature_key: junction\n"
                "      curve:\n        25: 0.15\n        80: 1.0\n      spindown_delay_ms: 4000\n    pmfw_options:\n      minimum_pwm: 15\n      zero_rpm: true\n"
                "      zero_rpm_threshold: 30\n    power_cap: 374.0\n    voltage_offset: -125\n    custom_power_profile_mode_hueristics:\n    - - 0\n      - 1\n"
                "profiles:\n  Game:\n    gpus:\n      1002:7550-1234:5678-0000:0c:00.0:\n        fan_control_enabled: false\n";
            static const char want[] =
                "        fan_control_enabled: true\n        fan_control_settings:\n          mode: curve\n          temperature_key: junction\n          curve:\n"
                "            25: 0.15\n            80: 1.0\n          spindown_delay_ms: 4000\n        pmfw_options:\n          minimum_pwm: 15\n          zero_rpm: true\n"
                "          zero_rpm_threshold: 30\n";
            char fan[4000], fr[8192];
            CHECK(bpf_lact_fan_block(y3, "1002:7550-1234:5678-0000:0C:00.0", fan, sizeof fan) == 1 && !strcmp(fan, want),
                  "the fan block of THIS card's entry in the main settings: fan_control_enabled, fan_control_settings (curve, mode), pmfw_options (zero-RPM), exactly as found");
            CHECK(!strstr(fan, "static_speed") && !strstr(fan, "power_cap") && !strstr(fan, "hueristics") && !strstr(fan, "false"),
                  "  ... never another card's block, never a non-fan value, never a profile's");
            CHECK(bpf_lact_fan_block(y3, "1002:7551-1234:5678-0000:0c:00.0", fan, sizeof fan) == 0 && !fan[0], "no entry for the card: nothing (SRS never makes up fan values)");
            CHECK(bpf_lact_fan_block("version: 7\ndaemon:\n  x: 1\ngpus:\n  1002:7550-1234:5678-0000:0c:00.0:\n    power_cap: 300.0\n", "1002:7550-1234:5678-0000:0c:00.0",
                                     fan, sizeof fan) == 0, "an entry without fan settings: nothing");
            CHECK(bpf_lact_fan_block("daemon:\n  x: 1\ngpus:\n\t1002:7550:\n", "1002:7550", fan, sizeof fan) == -1, "YAML the reader could misread: cannot tell");
            CHECK(bpf_lact_fan_block(y3, "1002:7550-1234:5678-0000:0c:00.0", fan, sizeof fan) == 1 && !bpf_from_result(result, "cw", &p, why, sizeof why) &&
                  !bpf_lact_fragment(&p, "srs-fan", "1002:7550-1234:5678-0000:0c:00.0", fan, "now", fr, sizeof fr) &&
                  strstr(fr, "      1002:7550-1234:5678-0000:0c:00.0:\n        fan_control_enabled: true\n        fan_control_settings:\n          mode: curve\n") &&
                  strstr(fr, "          zero_rpm_threshold: 30\n        voltage_offset: -60\n") && strstr(fr, "copied\n# unchanged from LACT's main settings") &&
                  bpf_lact_has(fr, "srs-fan", NULL, NULL, 0, NULL) == 1, "  ... the entry: the fan block first, then the profile's values; its comment says so; read back");
            CHECK(!bpf_lact_fragment(&p, "srs-fan", "1002:7550-1234:5678-0000:0c:00.0", NULL, "now", fr, sizeof fr) && strstr(fr, "have no fan settings for this card") &&
                  !strstr(strstr(fr, "\nprofiles:\n"), "fan_control"), "  ... without one: no fan line, and the comment says LACT then leaves the fan to the card");
        }
        CHECK(bpf_lact_has("profiles: {}\n", "Game", "1002:7550-1234:5678-0000:0c:00.0", key, sizeof key, NULL) == 0, "no profiles ({})");
        CHECK(bpf_lact_has("version: 5\ndaemon:\n  x: 1\n", "Game", NULL, NULL, 0, NULL) == 0, "LACT's file without profiles: none");
        CHECK(bpf_lact_has("hello world\n", "Game", "1002:7550-1234:5678-0000:0c:00.0", key, sizeof key, NULL) == -1, "not LACT's file");
        /* fail closed: YAML LACT does not write and this reader could misread */
        CHECK(bpf_lact_has("profiles: {Game: {}}\n", "Game", NULL, NULL, 0, NULL) == -1, "flow style: cannot tell");
        CHECK(bpf_lact_has("version: 5\r\ndaemon:\r\n  x: 1\r\nprofiles:\r\n  Game:\r\n    gpus: {}\r\n", "Game", NULL, NULL, 0, NULL) == -1, "Windows line ends: cannot tell");
        CHECK(bpf_lact_has("daemon:\n  x: 1\nprofiles:\n\tGame:\n", "Game", NULL, NULL, 0, NULL) == -1, "a tab as indentation: cannot tell");
        CHECK(bpf_lact_has("---\ndaemon:\n  x: 1\nprofiles:\n  A:\n    gpus: {}\n", "Game", NULL, NULL, 0, NULL) == -1, "a document marker: cannot tell");
        CHECK(bpf_lact_has("daemon:\n  x: 1\nprofiles:\n  \"Ga\\x6de\":\n    gpus: {}\n", "Game", NULL, NULL, 0, NULL) == -1, "an escape in a quoted key: cannot tell");
        CHECK(bpf_lact_has("daemon:\n  x: 1\nprofiles:\n  ? Game\n  : {}\n", "Game", NULL, NULL, 0, NULL) == -1, "a complex key: cannot tell");
        CHECK(bpf_lact_has("daemon:\n  x: 1\nprofiles: *p\n", "Game", NULL, NULL, 0, NULL) == -1, "an alias: cannot tell");
        CHECK(bpf_lact_has("daemon:\n  x: 1\nprofiles:\n    A:\n      gpus: {}\n  Game:\n", "Game", NULL, NULL, 0, NULL) == -1, "indentation that goes back: cannot tell");
        {   /* no cap on how many names are compared (it was 64), and a name of 64 characters is found whole */
            static char big[20000], n64[65];
            size_t o = (size_t)snprintf(big, sizeof big, "daemon:\n  x: 1\nprofiles:\n");
            int i;
            for (i = 0; i < 150; i++) o += (size_t)snprintf(big + o, sizeof big - o, "  p%03d:\n    gpus: {}\n", i);
            memset(n64, 'n', 64);
            n64[64] = 0;
            o += (size_t)snprintf(big + o, sizeof big - o, "  %s:\n    gpus: {}\n", n64);
            CHECK(bpf_lact_has(big, "p149", NULL, NULL, 0, NULL) == 1 && bpf_lact_has(big, n64, NULL, NULL, 0, NULL) == 1 && bpf_lact_has(big, "p150", NULL, NULL, 0, NULL) == 0,
                  "the 150th profile and a 64-character name are found");
            memset(big, 'a', 700);
            big[700] = 0;
            CHECK(bpf_lact_has(big, "Game", NULL, NULL, 0, NULL) == -1, "a line too long to read: cannot tell");
        }
    }
    /* the LACT entry */
    CHECK(!bpf_from_result(result, "uv found", &p, why, sizeof why), "for the LACT entry");
    p.v[BPV_POWER] = 250;
    bpf_lact_key(&p, key, sizeof key);
    CHECK(!strcmp(key, "1002:7550-1234:5678-0000:0c:00.0"), "LACT's key for the card");
    CHECK(!bpf_lact_fragment(&p, "srs-uv-20261125", key, NULL, "2026-11-25 10:00", buf, sizeof buf), "the entry");
    CHECK(strstr(buf, "profiles:\n  'srs-uv-20261125':\n    gpus:\n      1002:7550-1234:5678-0000:0c:00.0:\n        power_cap: 250.0\n        voltage_offset: -60\n") != NULL,
          "a profiles: entry with only the profile's values");
    CHECK(strstr(buf, "\nprofiles:\n") && !strstr(strstr(buf, "\nprofiles:\n"), "fan_control") && !strstr(buf, "performance_level"),
          "no fan or performance-level setting in the entry (its comment says LACT then leaves the fan to the card)");
    CHECK(bpf_lact_fragment(&p, "bad name", key, NULL, "x", buf, sizeof buf) == -1 && bpf_lact_fragment(&p, "-x", key, NULL, "x", buf, sizeof buf) == -1, "bad LACT names refused");
    CHECK(bpf_lact_fragment(&p, "ok", "a\"b", NULL, "x", buf, sizeof buf) == -1, "a key with a quote refused");
    CHECK(!bpf_lact_fragment(&p, "true", key, NULL, "x", buf, sizeof buf) && strstr(buf, "\n  'true':\n") && !bpf_lact_fragment(&p, "123", key, NULL, "x", buf, sizeof buf) &&
          strstr(buf, "\n  '123':\n") && !bpf_lact_fragment(&p, "null", key, NULL, "x", buf, sizeof buf) && strstr(buf, "\n  'null':\n"),
          "names YAML would read as true, a number or null are written in quotes (text for LACT)");
    CHECK(!strstr(buf, "allow these values") && strstr(buf, "SRS tested these values") && strstr(buf, "Not yet tried with a real LACT"),
          "the file's comment says what was tested, and that a real LACT was not tried");
    CHECK(bpf_lact_has(buf, "null", NULL, NULL, 0, NULL) == 1, "SRS's own entry is read back by its reader");
    bpf_lact_default_name(&p, "20261125", buf, sizeof buf);
    CHECK(!strcmp(buf, "srs-uv-found-20261125") && bpf_lact_name_ok(buf), "the default LACT name");

    {   /* a temporary file left behind by an SRS that was killed mid-write and had this process number: not "exists already" */
        char dir[] = "/tmp/srs-bpf-unit.XXXXXX", path[300], tmp[340];
        FILE *f;
        struct stat st;
        if (mkdtemp(dir)) {
            snprintf(path, sizeof path, "%s/x.json", dir);
            snprintf(tmp, sizeof tmp, "%s.new%ld", path, (long)getpid());
            if ((f = fopen(tmp, "w"))) { fputs("half", f); fclose(f); }
            CHECK(!bpf_write_file(path, "whole\n", 1) && !stat(path, &st) && st.st_size == 6 && lstat(tmp, &st), "a leftover temporary file does not stop a new file (and is gone)");
            CHECK(bpf_write_file(path, "again\n", 1) == -1 && errno == EEXIST, "the same name again, exclusive: exists already");
            unlink(path);
            rmdir(dir);
        }
    }
    /* the service's start-up profile record */
    {
        static const char rec[] = "# x\nuid = 1000\npci = 0000:0c:00.0\nids = 1002 7550 1234 5678\nname = uv found\nvo = -60\nsclk = -\nmclk = -\npower = -\n"
                                  "state = on\nwhy = -\ndone_boot = 0123abcd-0000-4000-8000-000000000001\napplying = -\nlast = -\nset_at = 1764000000\n";
        char r2[sizeof rec + 80];
        CHECK(!bb_record_ok(rec, why, sizeof why), "a start-up record the service writes");
        snprintf(r2, sizeof r2, "%s", rec);
        memcpy(strstr(r2, "vo = -60"), "vo = -61", 8);
        CHECK(!bb_record_ok(r2, why, sizeof why), "another value");
        CHECK(bb_record_ok("uid = 1000\n", why, sizeof why) == -1, "a key missing");
        snprintf(r2, sizeof r2, "%sapplied_boot = 0123abcd-0000-4000-8000-000000000001\n", rec);
        CHECK(!bb_record_ok(r2, why, sizeof why), "with the boot it was applied in (a record of this SRS)");
        snprintf(r2, sizeof r2, "%sapplied_boot = ../x\n", rec);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "an applied_boot that is not a boot id");
        /* RTM review (skip once after an unclean shutdown): the boot in which the apply is skipped */
        snprintf(r2, sizeof r2, "%sskip_boot = 0123abcd-0000-4000-8000-000000000002\n", rec);
        CHECK(!bb_record_ok(r2, why, sizeof why), "with the boot in which it is skipped once (skip_boot)");
        snprintf(r2, sizeof r2, "%sskip_boot = -\n", rec);
        CHECK(!bb_record_ok(r2, why, sizeof why), "skip_boot - (no skip)");
        snprintf(r2, sizeof r2, "%sskip_boot = ../x\n", rec);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "a skip_boot that is not a boot id");
        snprintf(r2, sizeof r2, "%sskip_boot = -\nskip_boot = -\n", rec);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "skip_boot twice");
        snprintf(r2, sizeof r2, "%s", rec);
        memcpy(strstr(r2, "uid = 1000"), "uid = -100", 10);
        CHECK(bb_record_ok(r2, why, sizeof why) == -1, "a negative user id");
        CHECK(bb_record_ok("uid = 4294967294\npci = 0000:0c:00.0\nids = 1002 7550 1234 5678\nname = x\nvo = -60\nsclk = -\nmclk = -\npower = -\nstate = on\n", why, sizeof why) == 0 &&
              bb_record_ok("uid = 4294967296\npci = 0000:0c:00.0\nids = 1002 7550 1234 5678\nname = x\nvo = -60\nsclk = -\nmclk = -\npower = -\nstate = on\n", why, sizeof why) == -1,
              "the largest user id is read (also where long has 32 bits); one too large is refused");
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
    {   /* 3.0 phase 8 triple check: "checked with" - the other values during the search; "checked" holds only for them */
        bpf_profile w;
        int card[BPV_N];
        char t[8192];
        CHECK(!bpf_from_result(result, "cw", &w, why, sizeof why) && w.with_have && w.with[BPV_SCLK] == 0 && w.with[BPV_MCLK] == 1250 &&
              w.with[BPV_POWER] == 374 && w.with[BPV_VO] == BPF_NONE && w.v[BPV_POWER] == BPF_NONE, "import: the other values become \"checked with\", never values");
        CHECK(strstr(w.note, "Checked with core clock offset +0 MHz, memory clock 1250 MHz, power limit 374 W"), "  ... and the note says them");
        CHECK(!bpf_format(&w, t, sizeof t) && strstr(t, "\"checked_with\":{\"sclk_offset_mhz\":0,\"mclk_max_mhz\":1250,\"power_limit_w\":374}") &&
              !bpf_parse(t, &q, why, sizeof why) && q.with_have && !memcmp(q.with, w.with, sizeof q.with), "  ... written and read back the same");
        card[BPV_VO] = -60; card[BPV_SCLK] = 0; card[BPV_MCLK] = 1250; card[BPV_POWER] = 374;
        CHECK(bpf_checked_for(&w, card, 0, why, sizeof why), "the card as during the search: checked holds");
        card[BPV_SCLK] = 300;
        CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "core clock offset is +300 MHz") && strstr(why, "+0 MHz"),
              "a HIGHER clock offset on the card (an overclock beside it): not checked, said with both numbers");
        card[BPV_SCLK] = -50;
        CHECK(bpf_checked_for(&w, card, 0, why, sizeof why), "a lower clock offset is the safe side: still checked");
        card[BPV_SCLK] = 0; card[BPV_POWER] = 304;
        CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "power limit"), "ANOTHER power limit (304 W, the search had 374 W): not checked");
        card[BPV_POWER] = 374; card[BPV_MCLK] = 1375;
        CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "memory clock"), "a higher memory clock: not checked");
        CHECK(bpf_checked_for(&w, card, 1u << BPV_MCLK, why, sizeof why), "  ... unless the memory clock is not compared (the start-up: SRS does not know the factory one)");
        card[BPV_MCLK] = BPF_NONE;
        CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "cannot read"), "a value SRS cannot read on the card: not checked");
        {   /* an overclock profile found at 0 mV, applied on a card with an undervolt: the classic unstable pair */
            static const char oc[] =
                "{\"format\":\"srs-burner-result\",\"format_version\":1,\"kind\":\"overclock\",\"run\":\"overclock-20261126-101010-w1\","
                "\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\",\"name\":\"M\"},"
                "\"values\":{\"sclk_offset_mhz\":300},\"other_values_during_search\":{\"voltage_offset_mv\":0,\"mclk_max_mhz\":1250,\"power_limit_w\":304},"
                "\"suggested_cap_mhz\":500,\"past_cap_confirmed\":false,\"checked\":true,\"checked_by\":{\"test\":\"SRS GPU Burnin (vulkan)\",\"seconds_per_step\":60,"
                "\"step\":25,\"margin\":50,\"final_check_s\":600,\"final_check\":\"passed (600 s)\"}}";
            CHECK(!bpf_from_result(oc, "oc", &w, why, sizeof why) && w.with[BPV_VO] == 0 && w.with[BPV_SCLK] == BPF_NONE, "an overclock result: checked with 0 mV");
            card[BPV_VO] = -90; card[BPV_SCLK] = 0; card[BPV_MCLK] = 1250; card[BPV_POWER] = 304;
            CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "voltage offset is -90 mV") && strstr(why, "deeper undervolt"),
                  "  ... applied beside a -90 mV undervolt: NOT checked (a deeper undervolt than its search had)");
            card[BPV_VO] = 0;
            CHECK(bpf_checked_for(&w, card, 0, why, sizeof why), "  ... beside 0 mV: checked");
            card[BPV_VO] = 50;
            CHECK(bpf_checked_for(&w, card, 0, why, sizeof why), "  ... a higher voltage offset is the safe side: checked");
        }
        CHECK(!bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\","
                         "\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-60},"
                         "\"tier\":null,\"checked\":true,\"checked_by\":\"SRS GPU Burnin\"}", &w, why, sizeof why) && w.checked && !w.with_have,
              "a checked profile of an earlier build (no \"checked with\"): read, checked, nothing recorded");
        CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "earlier SRS"), "  ... and its \"checked\" does not hold for any apply (SRS cannot tell what it covers)");
        {   /* RTM review M21: the LACT entry's "checked" line - never an unqualified pass */
            char fr[8192];
            CHECK(!bpf_lact_fragment(&w, "srs-x", "1002:7550-1234:5678-0000:0c:00.0", NULL, "now", fr, sizeof fr) && strstr(fr, "# Passed SRS's final check: no (it does not say which other values"),
                  "  ... and the LACT entry of that profile says \"no (it does not say ...)\", not \"passed\"");
            CHECK(!bpf_from_result(result, "cw", &w, why, sizeof why) && !bpf_lact_fragment(&w, "srs-x", "1002:7550-1234:5678-0000:0c:00.0", NULL, "now", fr, sizeof fr) &&
                  strstr(fr, "only together with: core clock offset +0 MHz, memory clock 1250 MHz, power limit 374 W; with other values it is not checked"),
                  "a checked profile's LACT entry: passed ONLY together with the values it was checked with");
        }
        {   /* RTM review L75: a "checked with" value the search could not read (null) is not known - not "anything goes" */
            static const char nulls[] =
                "{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\","
                "\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-60},"
                "\"checked_with\":{\"sclk_offset_mhz\":0,\"mclk_max_mhz\":1250,\"power_limit_w\":null},\"tier\":null,\"checked\":true,\"checked_by\":\"SRS GPU Burnin\"}";
            static const char empty[] =
                "{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\","
                "\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-60},"
                "\"checked_with\":{},\"tier\":null,\"checked\":true,\"checked_by\":\"SRS GPU Burnin\"}";
            char fr[8192];
            card[BPV_VO] = -60; card[BPV_SCLK] = 0; card[BPV_MCLK] = 1250; card[BPV_POWER] = 374;
            CHECK(!bpf_parse(nulls, &w, why, sizeof why) && w.with_have && w.with[BPV_POWER] == BPF_NONE, "a power limit its search could not read (null): read");
            CHECK(!bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "could not read the card's power limit") && strstr(why, "374 W"),
                  "  ... and with a power limit the card has now: NOT checked (it could be any)");
            card[BPV_POWER] = BPF_NONE;
            CHECK(bpf_checked_for(&w, card, 0, why, sizeof why), "  ... a card that cannot show a power limit now either (no such control): checked");
            card[BPV_POWER] = 374;
            CHECK(bpf_checked_for(&w, card, 1u << BPV_POWER, why, sizeof why), "  ... a value that is not compared: checked");
            CHECK(!bpf_lact_fragment(&w, "srs-x", "1002:7550-1234:5678-0000:0c:00.0", NULL, "now", fr, sizeof fr) &&
                  strstr(fr, "only together with: core clock offset +0 MHz, memory clock 1250 MHz (the search could not read the card's power limit); with other values"),
                  "  ... its LACT entry names the value its search could not read");
            CHECK(!bpf_parse(empty, &w, why, sizeof why) && w.with_have && !bpf_checked_for(&w, card, 0, why, sizeof why) && strstr(why, "could not read"),
                  "\"checked_with\":{} on a card that shows its values: NOT checked (before: checked for every combination)");
        }
        CHECK(bpf_parse("{\"format\":\"srs-burner-profile\",\"format_version\":1,\"name\":\"x\",\"card\":{\"pci\":\"0000:0c:00.0\",\"vendor_id\":\"0x1002\","
                        "\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1234\",\"subsystem_device_id\":\"0x5678\"},\"values\":{\"voltage_offset_mv\":-60},"
                        "\"checked_with\":{\"power_limit_w\":\"lots\"},\"tier\":null,\"checked\":true,\"checked_by\":\"x\"}", &w, why, sizeof why) == -1,
              "a \"checked with\" value that is not a number: not a profile SRS uses");
    }
    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
