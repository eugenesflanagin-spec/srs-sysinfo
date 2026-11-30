/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tests/explain_unit.c - "Problems and errors" (SRS 3.1): the explanation list, its loader, the matcher, the log readers'
 * parsers, the grouping, the device lookup and the extra masking, without a window and without this PC's logs.
 *
 *   explain-unit --check DIR     the list's own checks ("make check-explain"): every file of DIR loads (strict format,
 *                                regexes compile), every sample matches its own entry and no other, ids unique; the
 *                                list compiled into SRS (explain_data.inc) the same
 *   explain-unit                 everything else (made-up lines only; SRS_TESTING=1 is set here, so no reader can
 *                                reach /dev/kmsg, journalctl or the real root cache)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "explain.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, oks;
#define CHECK(c, ...) do { if (c) oks++; else { fails++; printf("  FAIL  "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int idx(const ex_set *s, const char *id)
{
    int i;
    for (i = 0; i < s->n; i++) if (!strcmp(s->e[i].id, id)) return i;
    return -1;
}

static int check_dir(const char *dir)
{
    ex_set s = { 0 };
    char err[400], out[8000];
    const ex_set *b;
    int bad, i, unchecked = 0;
    if (ex_load_dir(&s, dir, err, sizeof err)) { printf("FAIL  %s\n", err); return 1; }
    bad = ex_check(&s, out, sizeof out);
    if (bad) { printf("%sFAIL  %d problem(s) in the list\n", out, bad); ex_free(&s); return 1; }
    for (i = 0; i < s.n; i++) unchecked += !s.e[i].checked;
    printf("ok    %s: %d entries load, every regex compiles, every sample matches its own entry and no other\n", dir, s.n);
    printf("      %d of them not source-checked yet (checked: no)\n", unchecked);
    b = ex_builtin(err, sizeof err);
    if (!b) { printf("FAIL  the list compiled into SRS: %s\n", err); ex_free(&s); return 1; }
    if (b->n != s.n || ex_check(b, NULL, 0)) { printf("FAIL  the compiled list (%d entries) is not the files' (%d): make explain-data\n", b->n, s.n); ex_free(&s); return 1; }
    for (i = 0; i < s.n; i++)
        if (strcmp(s.e[i].id, b->e[i].id) || strcmp(s.e[i].match, b->e[i].match) || strcmp(s.e[i].plain, b->e[i].plain)) {
            printf("FAIL  the compiled entry %s differs from the file: make explain-data\n", s.e[i].id);
            ex_free(&s);
            return 1;
        }
    printf("ok    the list compiled into SRS is the same (%d entries)\n", b->n);
    ex_free(&s);
    return 0;
}

static void loader_errors(void)
{
    static const struct { const char *text, *want; } bad[] = {
        { "id: a\nmatch: x\nbogus: 1\n", "unknown key 'bogus'" },
        { "id: a\nmatch: ^a\\d$\n", "backslash before a letter or digit" },
        { "id: a\nmatch: (a)\\1\n", "backslash before a letter or digit" },
        { "id: a\nmatch: a{1,999}\n", "count above 64" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nmatters: m\nplain: p\n", "out of order" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\nmatch: y\n", "out of order" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n", "no 'sample:'" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: bad\n", "level:" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: maybe\n", "checked:" },
        { "id: a\nmatch: (x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n", "does not compile" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: {port}\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n", "{port} is not one of its parts" },
        { "id: a\nmatch: x\nparts: port=3\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n", "names group 3" },
        { "id: a\nmatch: (x)|(y)\nparts: port=1/3\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n", "names group 3" },
        { "id: a\nmatch: x\nparts: port=0\n", "name=N" },
        { "id: a\nmatch: x\nparts: port=20\n", "name=N" },
        { "id: a\nmatch: x\nparts: port=1/\n", "name=N" },
        { "id: a\nmatch: x\nparts: port=1/2/3/4/5\n", "name=N" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: ftp://x - y\n", "sources:" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nword: nothing\n", "word:" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\ndevice: floppy {x}\nsources: https://example.org - x\n", "device kind 'floppy'" },
        { "id: A b\n", "id 'A b'" },
        { "  continued\n", "no field above it" },
        { "match: x\n", "before the first 'id:'" },
        { "id: a\nmatch: x\nsource: kernel\nlevel: harmless\nsample: x\nchecked: no\nplain: p\nmatters: m\ndetail: d\ndo: t\nsources: https://example.org - x\n\nid: a\n", "used twice" },
    };
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        ex_set s = { 0 };
        char err[400] = "";
        int rc = ex_load_text(&s, "t.txt", bad[i].text, err, sizeof err);
        CHECK(rc == -1 && strstr(err, bad[i].want) && !strncmp(err, "t.txt:", 6), "bad entry %zu: want '%s', got rc %d '%s'", i, bad[i].want, rc, err);
        ex_free(&s);
    }
    {   /* a good entry with comments, a continued line and every field; then a second entry that claims the first's sample */
        const char *good =
            "# comment\n"
            "id: made-up-one\nmatch: ^widget ([0-9]+): jammed$\nparts: n=1\nsource: any\nlevel: fix-soon\nsample: widget 3: jammed\nchecked: no\n"
            "plain: Widget {n} is\n  jammed.\nmatters: m\ndetail: d {n}\ndo: one {n}\ndo: two\nword: widget = a made-up part\n"
            "sources: https://example.org/a - a\nsources: man:errno(3) - b\n\n"
            "id: made-up-two\nmatch: jammed\nsource: kernel\nlevel: harmless\nsample: gadget jammed\nchecked: yes\nplain: p\nmatters: m\ndetail: d\ndo: t\n"
            "sources: https://example.org/b - b\n";
        ex_set s = { 0 };
        char err[400] = "", out[2000], parts[EX_MAXPARTS][EX_PARTLEN], buf[200];
        int rc = ex_load_text(&s, "good.txt", good, err, sizeof err), k;
        CHECK(rc == 0 && s.n == 2, "the good file loads: %d %s", rc, err);
        if (!rc) {
            CHECK(!strcmp(s.e[0].plain, "Widget {n} is jammed."), "a continued line joins with a space: '%s'", s.e[0].plain);
            CHECK(s.e[0].ntodo == 2 && s.e[0].nsources == 2 && s.e[0].nwords == 1 && s.e[1].checked == 1, "lists and checked read");
            CHECK(ex_check(&s, out, sizeof out) == 1 && strstr(out, "also claimed by 'made-up-two'"), "a sample claimed by a second entry is found: %s", out);
            k = ex_match(&s, "widget 3: jammed", EX_FROM_ANY, parts);
            CHECK(k == 0 && !strcmp(parts[0], "3"), "the first entry matches first, its part read");
            ex_fill(&s.e[0], parts, s.e[0].todo[0], buf, sizeof buf);
            CHECK(!strcmp(buf, "one 3"), "a part filled in: '%s'", buf);
            CHECK(ex_match(&s, "gadget jammed", EX_FROM_JOURNAL, NULL) == -1, "a kernel entry does not explain a service's line");
            CHECK(ex_match(&s, "gadget jammed", EX_FROM_KERNEL, NULL) == 1, "... but a kernel line");
        }
        ex_free(&s);
    }
    {   /* a part with one group per form of the line: the group that took part is used */
        const char *two =
            "id: made-up-forms\nmatch: ^(widget ([0-9]+) jammed|jammed: widget ([0-9]+))$\nparts: n=2/3\nsource: any\nlevel: fix-soon\n"
            "sample: widget 3 jammed\nsample: jammed: widget 4\nchecked: no\nplain: Widget {n}.\nmatters: m\ndetail: d\ndo: t\n"
            "sources: https://example.org/a - a\n";
        ex_set s = { 0 };
        char err[400] = "", parts[EX_MAXPARTS][EX_PARTLEN];
        int rc = ex_load_text(&s, "forms.txt", two, err, sizeof err);
        CHECK(rc == 0 && s.e[0].partgroup[0][0] == 2 && s.e[0].partgroup[0][1] == 3 && s.e[0].partgroup[0][2] == 0, "n=2/3 loads as two groups: %d %s", rc, err);
        CHECK(!rc && ex_match(&s, "widget 3 jammed", EX_FROM_ANY, parts) == 0 && !strcmp(parts[0], "3"), "the first form fills n from group 2: '%s'", parts[0]);
        CHECK(!rc && ex_match(&s, "jammed: widget 4", EX_FROM_ANY, parts) == 0 && !strcmp(parts[0], "4"), "the second form fills n from group 3: '%s'", parts[0]);
        ex_free(&s);
    }
    {   /* "make check-explain" refuses a part (text from a log line) in a command that changes something */
        const char *risky =
            "id: made-up-risky\nmatch: ^file (/[a-z/]+) is odd$\nparts: file=1\nsource: any\nlevel: harmless\nsample: file /etc/x is odd\nchecked: no\n"
            "plain: p\nmatters: m\ndetail: d\ndo: Fix it: sudo chmod 644 {file}.\ndo: Look at it: ls -l {file} (read only).\n"
            "do: Or run systemctl edit followed by the unit's name.\nsources: https://example.org/a - a\n";
        ex_set s = { 0 };
        char err[400] = "", out[2000];
        int rc = ex_load_text(&s, "risky.txt", risky, err, sizeof err);
        CHECK(rc == 0 && ex_check(&s, out, sizeof out) == 2 && strstr(out, "do: line 1 puts a part into a command that changes something ('sudo ')")
              && strstr(out, "('chmod ')") && !strstr(out, "line 2") && !strstr(out, "line 3"),
              "sudo chmod {file} is refused; a read-only command with a part and a changing command without one are not: %s", out);
        ex_free(&s);
    }
}

static void builtin_cases(const ex_set *b)
{
    static const char *const forms[] = {
        "usb 1-2: device descriptor read/64, error -71",                                        /* the owner's boot line */
        "[    3.141592] usb 1-2: device descriptor read/64, error -71",                         /* dmesg */
        "Nov 28 10:00:00 MYPC kernel: usb 1-2: device descriptor read/64, error -71",            /* journalctl / syslog */
        "2026-11-28T10:00:00+0000 MYPC kernel: usb 1-2: device descriptor read/64, error -71",   /* journalctl -o short-iso */
        "3,1234,3141592,-;usb 1-2: device descriptor read/64, error -71",                        /* /dev/kmsg */
        "<3>[    3.141592] usb 1-2: device descriptor read/64, error -71\r\n",                   /* dmesg -r, a pasted line end */
    };
    size_t i;
    char msg[EX_MAXLINE], parts[EX_MAXPARTS][EX_PARTLEN], buf[400];
    int org, k = idx(b, "usb-descriptor-read-eproto");
    CHECK(k >= 0, "the owner's entry is in the list");
    for (i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        int m;
        ex_clean(forms[i], msg, sizeof msg, &org);
        m = ex_match(b, msg, org, parts);
        CHECK(m == k && !strcmp(parts[0], "1-2") && org == (i ? EX_FROM_KERNEL : EX_FROM_ANY), "form %zu of the owner's line: entry %d port '%s' origin %d ('%s')", i, m, parts[0], org, msg);
    }
    if (k >= 0) {
        const ex_entry *e = &b->e[k];
        CHECK(e->level == EX_LOOK && e->checked && e->nsources >= 2, "the owner's entry: Worth a look, source-checked, sources");
        ex_fill(e, parts, e->plain, buf, sizeof buf);
        CHECK(strstr(buf, "USB port 1-2") != NULL, "its plain words name the port: %s", buf);
        CHECK(strstr(e->detail, "EPROTO") && strstr(e->detail, "cable") && strstr(e->detail, "power"), "its detail: EPROTO, cable, power");
    }
    ex_clean("Nov 28 10:00:00 MYPC systemd[1]: example-backup.service: Failed with result 'exit-code'.", msg, sizeof msg, &org);
    CHECK(org == EX_FROM_JOURNAL && ex_match(b, msg, org, parts) == idx(b, "systemd-unit-failed") && !strcmp(parts[0], "example-backup.service"),
          "a service's line from syslog: '%s' origin %d", msg, org);
    CHECK(ex_match(b, "usb 1-2: device descriptor read/64, error -110", EX_FROM_KERNEL, NULL) == idx(b, "usb-descriptor-read-other-error") && idx(b, "usb-descriptor-read-other-error") != k,
          "another error number is not the -71 entry but the entry for the other error numbers");
    CHECK(ex_match(b, "usb 1-2: device descriptor read/64, error -71", EX_FROM_JOURNAL, NULL) == -1, "a kernel entry does not explain a service's line");
    /* parts that go into a command in "What you can do" (journalctl -u '{unit}') take only the characters of a unit
       name: a pasted line cannot put shell characters into them. ({file} of the permissions line no longer goes into a
       command at all; its class stays narrow.) */
    CHECK(ex_match(b, "a$(id)b.service: Failed with result 'exit-code'.", EX_FROM_JOURNAL, NULL) == -1
          && ex_match(b, "x`id`.service: Main process exited, code=exited, status=1/FAILURE", EX_FROM_JOURNAL, NULL) == -1
          && ex_match(b, "Configuration file /etc/x;id is marked executable. Please remove executable permission bits. Proceeding anyway.", EX_FROM_JOURNAL, NULL) == -1,
          "a unit name or a file with shell characters is not matched (its part would go into a command)");
    {   /* a long unit name (systemd allows 255 bytes) goes into the command whole, quoted, so the shell keeps \x2d */
        static const char fsck[] = "systemd-fsck@dev-disk-by\\x2duuid-0a1b2c3d\\x2d1111\\x2d2222\\x2d3333\\x2d444455556666.service";
        char line[EX_MAXLINE], cmd[600], want[400];
        int m, t, hit = 0;
        snprintf(line, sizeof line, "%s: Main process exited, code=exited, status=1/FAILURE", fsck);
        m = ex_match(b, line, EX_FROM_JOURNAL, parts);
        CHECK(m == idx(b, "systemd-process-exit-code") && !strcmp(parts[0], fsck) && strlen(parts[0]) > 63 && strchr(parts[0], '\\'),
              "a long escaped unit name is kept whole (%zu bytes): '%s'", strlen(parts[0]), parts[0]);
        snprintf(want, sizeof want, "journalctl -b -u '%s' (read only)", fsck);
        for (t = 0; m >= 0 && t < b->e[m].ntodo; t++) { ex_fill(&b->e[m], parts, b->e[m].todo[t], cmd, sizeof cmd); if (strstr(cmd, want)) hit = 1; }
        CHECK(hit, "its command names the whole unit, in single quotes: %s", want);
        /* longer than any unit name (a forged line): the part stays empty and shows as '?', never a shortened name */
        {
            char lng[400];
            memset(lng, 'a', 300);
            memcpy(lng + 300, ".service", 9);
            snprintf(line, sizeof line, "%s: Main process exited, code=exited, status=1/FAILURE", lng);
            m = ex_match(b, line, EX_FROM_JOURNAL, parts);
            CHECK(m == idx(b, "systemd-process-exit-code") && parts[0][0] == 0, "a 308-byte unit name is not cut (part '%.20s')", parts[0]);
            for (t = 0, hit = 0; m >= 0 && t < b->e[m].ntodo; t++) {
                ex_fill(&b->e[m], parts, b->e[m].todo[t], cmd, sizeof cmd);
                if (strstr(cmd, "journalctl -b -u '?' ") && !strstr(cmd, "aaaa")) hit = 1;
            }
            CHECK(hit, "its command shows '?', not a shortened name");
        }
    }
    {   /* a name that starts with '-' (the root mount) is not read as an option */
        char cmd[400];
        int m = ex_match(b, "-.mount: Failed with result 'exit-code'.", EX_FROM_JOURNAL, parts), t, st = 0, jc = 0;
        CHECK(m == idx(b, "systemd-unit-failed") && !strcmp(parts[0], "-.mount"), "-.mount is matched as a unit ('%s')", parts[0]);
        for (t = 0; m >= 0 && t < b->e[m].ntodo; t++) {
            ex_fill(&b->e[m], parts, b->e[m].todo[t], cmd, sizeof cmd);
            st |= strstr(cmd, "systemctl status -- '-.mount'") != NULL;
            jc |= strstr(cmd, "journalctl -b -u '-.mount'") != NULL;
        }
        CHECK(st && jc, "after -- and in quotes: systemctl status -- '-.mount', journalctl -b -u '-.mount'");
    }
    {   /* the permissions line: no command with the file's path, a-x in words, "nothing needed" for world-inaccessible */
        int k2 = idx(b, "systemd-config-permissions"), t, file = 0, ax = 0, none = 0;
        for (t = 0; k2 >= 0 && t < b->e[k2].ntodo; t++) {
            file |= strstr(b->e[k2].todo[t], "{file}") != NULL || strstr(b->e[k2].todo[t], "644") != NULL;
            ax |= strstr(b->e[k2].todo[t], "chmod a-x followed by the file's path") != NULL;
            none |= strstr(b->e[k2].todo[t], "Nothing needed for \"world-inaccessible\"") != NULL;
        }
        CHECK(k2 >= 0 && !file && ax && none && strstr(b->e[k2].detail, "WireGuard"), "systemd-config-permissions: no {file} or 644 in a command, a-x, nothing needed, keys stay private");
    }
    /* newer kernels' wording (the owner runs Linux 7.x) */
    CHECK(ex_match(b, "amdgpu 0000:03:00.0: ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3", EX_FROM_KERNEL, parts) == idx(b, "amdgpu-ring-timeout")
          && !strcmp(parts[0], "0000:03:00.0") && !strcmp(parts[1], "gfx_0.0.0"), "Linux 7.x amdgpu line without the second 'amdgpu:': pci '%s' ring '%s'", parts[0], parts[1]);
    CHECK(ex_match(b, "WARNING: drivers/gpu/drm/amd/amdgpu/amdgpu_irq.c:635 at amdgpu_irq_put+0x9a/0xb0 [amdgpu], CPU#6: kworker/6:1/1234", EX_FROM_KERNEL, parts) == idx(b, "kernel-warning")
          && !strcmp(parts[0], "6") && !strcmp(parts[1], "1234") && !strncmp(parts[2], "drivers/gpu/drm/amd/amdgpu/amdgpu_irq.c:635 at ", 47), "Linux 7.x WARNING line: cpu %s pid %s where '%s'", parts[0], parts[1], parts[2]);
    CHECK(ex_match(b, "NVRM: Xid (PCI:0000:01:00): 79, pid='<unknown>', name=<unknown>, GPU has fallen off the bus.", EX_FROM_KERNEL, NULL) == idx(b, "nvidia-fallen-off-bus")
          && ex_match(b, "NVRM: Xid (PCI:0000:01:00): 7, pid=1, name=x, y", EX_FROM_KERNEL, NULL) == idx(b, "nvidia-xid")
          && ex_match(b, "NVRM: Xid (PCI:0000:01:00): 790, pid=1, name=x, y", EX_FROM_KERNEL, NULL) == idx(b, "nvidia-xid"), "Xid 79 is 'fallen off the bus'; 7 and 790 stay Xid");
    ex_clean("6,1,2,-;   ", msg, sizeof msg, NULL);
    CHECK(msg[0] == 0, "an empty kmsg record is empty");
    {
        char big[5000];
        memset(big, 'a', sizeof big - 1);
        big[sizeof big - 1] = 0;
        ex_clean(big, msg, sizeof msg, NULL);
        CHECK(strlen(msg) == EX_MAXLINE - 1, "a long line is cut to the matcher's limit");
    }
}

static void readers(const ex_set *b)
{
    const char *kmsg =
        "3,100,2000000,-;usb 1-2: device descriptor read/64, error -71\n"
        " SUBSYSTEM=usb\n"
        " DEVICE=c189:1\n"
        "3,101,2100000,-;usb 1-2: device descriptor read/64, error -71\n"
        "3,102,2200000,-;usb 1-2: device descriptor read/64, error -71\n"
        "6,103,2300000,-;usb 1-4: USB disconnect, device number 7\n"                         /* info, harmless: not shown */
        "3,104,2400000,-;ACPI BIOS Error (bug): Could not resolve symbol [\\_SB.PCI0.XYZ], AE_NOT_FOUND (20240827/dswload2-162)\n"
        "3,105,2500000,-;ACPI BIOS Error (bug): Could not resolve symbol [\\_SB.PCI0.XYZ], AE_NOT_FOUND (20240827/dswload2-162)\n"
        "4,106,9000000,-;made-up driver: something odd happened\n"                             /* a warning nobody explains */
        "6,107,9100000,-;made-up driver: all fine\n"                                            /* info, unknown: not shown */
        "3,108,600000000,-;BTRFS warning (device sdz1): csum failed root 5 ino 2611 off 4096 csum 0x8941f998 expected csum 0x1b4e5ad3 mirror 1\n"
        "garbage line\n";
    const char *journal =
        "{\"MESSAGE\":\"example-backup.service: Failed with result 'exit-code'.\",\"PRIORITY\":\"4\",\"__REALTIME_TIMESTAMP\":\"1764000100000000\",\"_SYSTEMD_UNIT\":\"init.scope\",\"SYSLOG_IDENTIFIER\":\"systemd\"}\n"
        "{\"MESSAGE\":\"usb 1-2: device descriptor read/64, error -71\",\"PRIORITY\":\"3\",\"_TRANSPORT\":\"kernel\",\"__REALTIME_TIMESTAMP\":\"1764000002000000\"}\n"
        "{\"MESSAGE\":[104,105,10,255],\"PRIORITY\":\"3\",\"SYSLOG_IDENTIFIER\":\"bytes\"}\n"
        "{\"MESSAGE\":null,\"PRIORITY\":\"3\"}\n"
        "{\"PRIORITY\":\"3\"}\n"
        "not json\n";
    ex_report r;
    int i, usb = -1, unk = -1, svc = -1, byt = -1;
    ex_collect_text(b, kmsg, journal, 1764000000LL, EX_W_BOTH, 0, &r);
    for (i = 0; i < r.n; i++) {
        if (!strcmp(r.g[i].msg, "usb 1-2: device descriptor read/64, error -71")) usb = i;
        if (!strcmp(r.g[i].msg, "made-up driver: something odd happened")) unk = i;
        if (strstr(r.g[i].msg, "example-backup.service")) svc = i;
        if (!strcmp(r.g[i].msg, "hi")) byt = i;
    }
    CHECK(usb >= 0 && r.g[usb].count == 3 && r.g[usb].first == 1764000002LL && r.g[usb].last == 1764000002LL && r.g[usb].prio == 3,
          "three kmsg repeats are one group (count %d), times from the start-up", usb >= 0 ? r.g[usb].count : -1);
    CHECK(r.hidden_harmless == 2, "the two ACPI lines are hidden as harmless (%d)", r.hidden_harmless);
    CHECK(unk >= 0 && r.g[unk].entry == -1 && r.g[unk].prio == 4, "an unknown warning is kept, as unknown");
    CHECK(svc >= 0 && !strcmp(r.g[svc].unit, "init.scope") && r.g[svc].origin == EX_FROM_JOURNAL && r.g[svc].entry == idx(b, "systemd-unit-failed"), "a service's line from the journal");
    CHECK(byt >= 0, "a MESSAGE given as bytes is read (control and high bytes dropped)");
    CHECK(r.n == 5, "five groups (%d): the kernel's journal copy is not counted twice, info lines and broken JSON left out", r.n);
    CHECK(r.n > 0 && r.g[0].entry == idx(b, "btrfs-csum-failed"), "the serious line comes first");
    CHECK(r.n > 1 && r.g[r.n - 1].entry == -1, "unknown lines come after the known ones");
    ex_report_free(&r);
    ex_collect_text(b, kmsg, NULL, 1764000000LL, EX_W_BOTH, 1, &r);
    CHECK(r.hidden_harmless == 0 && r.n == 4, "with all: the harmless group shows (%d groups)", r.n);
    ex_report_free(&r);
    ex_collect_text(b, NULL, journal, 0, EX_W_BOTH, 0, &r);
    for (i = 0, usb = 0; i < r.n; i++) usb += r.g[i].origin == EX_FROM_KERNEL;
    CHECK(usb == 1, "without kmsg the journal's kernel lines are used");
    ex_report_free(&r);
    ex_collect_text(b, NULL, journal, 0, EX_W_SERVICES, 0, &r);
    for (i = 0, usb = 0; i < r.n; i++) usb += r.g[i].origin == EX_FROM_KERNEL;
    CHECK(usb == 0 && r.n == 2, "services only: no kernel line (%d groups)", r.n);
    ex_report_free(&r);
    ex_collect_text(b, kmsg, journal, 1764000000LL, EX_W_KERNEL, 0, &r);
    for (i = 0, usb = 0; i < r.n; i++) usb += r.g[i].origin != EX_FROM_KERNEL;
    CHECK(usb == 0, "kernel only: no service line");
    ex_report_free(&r);
}

static void mkfile(const char *dir, const char *rel, const char *text)
{
    char p[600], d[600], *s;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    snprintf(d, sizeof d, "%s", p);
    for (s = d + strlen(dir) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(d, 0700); *s = '/'; }
    f = fopen(p, "w");
    if (!f) { perror(p); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void devices(const ex_set *b)
{
    char tmpl[] = "/tmp/srs-explain-unit.XXXXXX", parts[EX_MAXPARTS][EX_PARTLEN], msg[200];
    char *dir = mkdtemp(tmpl);
    ex_device d;
    int k;
    if (!dir) { CHECK(0, "mkdtemp"); return; }
    setenv("SRS_TEST_EXPLAIN_SYS", dir, 1);
    mkfile(dir, "sys/bus/usb/devices/1-2/manufacturer", "Made-up Inc.\n");
    mkfile(dir, "sys/bus/usb/devices/1-2/product", "Test Keyboard\n");
    mkfile(dir, "sys/bus/usb/devices/1-2/idVendor", "1d6b\n");
    mkfile(dir, "sys/bus/usb/devices/1-2/idProduct", "0abc\n");
    mkfile(dir, "sys/class/block/sdz1/partition", "1\n");
    mkfile(dir, "sys/class/block/sdz/device/model", "MADE-UP DISK\n");
    snprintf(msg, sizeof msg, "usb 1-2: device descriptor read/64, error -71");
    k = ex_match(b, msg, EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && ex_device_of(&b->e[k], parts, &d) && !strcmp(d.kind, "usb-port") && !strcmp(d.item, "usb-tree") && !strcmp(d.what, "USB bus 1, port 2")
          && !strcmp(d.now, "Now: Made-up Inc. Test Keyboard (1d6b:0abc)"), "the USB port is looked up: '%s' '%s'", d.what, d.now);
    k = ex_match(b, "usb 3-1.4: device descriptor read/8, error -71", EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && ex_device_of(&b->e[k], parts, &d) && strstr(d.what, "behind a hub") && !strcmp(d.now, "No working device there right now."), "an empty port behind a hub: '%s' '%s'", d.what, d.now);
    k = ex_match(b, "usb usb1-port2: over-current condition", EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && ex_device_of(&b->e[k], parts, &d) && !strcmp(d.value, "1-2"), "over-current names bus-port 1-2 ('%s')", d.value);
    k = ex_match(b, "BTRFS warning (device sdz1): csum failed root 5 ino 1 off 0 csum 0x1 expected csum 0x2 mirror 1", EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && ex_device_of(&b->e[k], parts, &d) && !strcmp(d.now, "Now: MADE-UP DISK") && !strcmp(d.item, "volumes"), "a partition's disk model: '%s'", d.now);
    k = ex_match(b, "[drm:amdgpu_job_timedout [amdgpu]] *ERROR* ring gfx timeout, signaled seq=1, emitted seq=3", EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && !ex_device_of(&b->e[k], parts, &d), "an amdgpu line without a PCI address names no device");
    k = ex_match(b, "amdgpu 0000:03:00.0: amdgpu: ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3", EX_FROM_KERNEL, parts);
    CHECK(k >= 0 && ex_device_of(&b->e[k], parts, &d) && !strcmp(d.item, "gpu-info") && !strcmp(d.now, "Not present right now."), "a PCI device that is not there");
    {   /* a name from a log line never leaves the made-up /sys */
        ex_entry e = b->e[idx(b, "usb-descriptor-read-eproto")];
        char p2[EX_MAXPARTS][EX_PARTLEN];
        memset(p2, 0, sizeof p2);
        snprintf(p2[0], EX_PARTLEN, "../../etc");
        CHECK(ex_device_of(&e, p2, &d) && !strcmp(d.now, "Not looked up (an unusual name)."), "'..' in a device name is not looked up");
    }
    {
        char cmd[700];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
        if (system(cmd)) { /* best effort */ }
    }
}

static void redaction(void)
{
    static const struct { const char *in, *out; } t[] = {
        { "eth0: 192.168.1.20 from 10.0.0.1 (127.0.0.1 kept)", "eth0: XXX.XXX.X.XX from XX.X.X.X (127.0.0.1 kept)" },
        { "addr fe80::1a2b:3c4d:5e6f:7a8b dev wlan0", "addr XXXX::XXXX:XXXX:XXXX:XXXX dev wlan0" },
        { "2001:db8:0:1::42 and ::1", "XXXX:XXX:X:X::XX and ::1" },
        { "time 10:00:00 pci 0000:03:00.0 kernel 6.12.10", "time 10:00:00 pci 0000:03:00.0 kernel 6.12.10" },
        { "mac 00:1a:2b:3c:4d:5e stays for SRS's own rule", "mac 00:1a:2b:3c:4d:5e stays for SRS's own rule" },
        { "/home/testuser/.config by testuser, not testusers", "/home/XXXXXXXX/.config by XXXXXXXX, not testusers" },
        { "std::vector<int>", "std::vector<int>" },
    };
    size_t i;
    setenv("SRS_TEST_EXPLAIN_USER", "testuser", 1);
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        char b[200];
        snprintf(b, sizeof b, "%s", t[i].in);
        ex_redact_more(b);
        CHECK(!strcmp(b, t[i].out), "masking %zu: '%s' -> '%s' (want '%s')", i, t[i].in, b, t[i].out);
    }
}

int main(int argc, char **argv)
{
    const ex_set *b;
    char err[400];
    if (argc == 3 && !strcmp(argv[1], "--check")) return check_dir(argv[2]);
    setenv("SRS_TESTING", "1", 1);
    unsetenv("SRS_TEST_EXPLAIN_KMSG");
    unsetenv("SRS_TEST_EXPLAIN_JOURNAL");
    b = ex_builtin(err, sizeof err);
    if (!b) { printf("FAIL  the list does not load: %s\n", err); return 1; }
    loader_errors();
    builtin_cases(b);
    readers(b);
    devices(b);
    redaction();
    {   /* in a test the readers read nothing of this PC: no made-up file named, nothing read */
        ex_report r;
        ex_collect(b, EX_P_BOOT, EX_W_BOTH, 0, &r);
        CHECK(r.n == 0 && r.lines == 0 && !r.kernel_src[0] && !r.journal_src[0], "SRS_TESTING with no made-up logs: nothing read (%d groups)", r.n);
        ex_report_free(&r);
    }
    printf("explain-unit: %d ok, %d failed\n", oks, fails);
    return fails != 0;
}
