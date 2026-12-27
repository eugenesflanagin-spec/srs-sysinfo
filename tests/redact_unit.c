/* tests/redact_unit.c - 4.3.2: the redaction rules of sec_core.c and explain.c on made-up text and a made-up PC
 * (SRS_TEST_REDACT_ROOT: nothing of this PC is read). Every identifier below is invented.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "sec.h"
#include "explain.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_gpu[1], sec_bus[1], sec_siv[1], sec_stubs[1];

/* 4.3.3: a made-up page that asks a program whose answer one report shares (sec_core.c, run_out) */
static char g_ans[200];
static void s_ask(srs_out *o)
{
    char c[300], *t = NULL;
    const char *av[] = { "sh", "-c", c, NULL };
    snprintf(c, sizeof c, "echo x >>%s.n; { cat %s; }; : '{ mokutil --sb-state ;'", g_ans, g_ans);
    run_out(&t, av);
    so_t(o, C_VALUE, t ? t : "");
    free(t);
}
const srs_item sec_os[2] = { { "ask", "windows", "Ask", B_LINUX, 0, "", s_ask, 0, "os" } };

static int fails, checks;
static void is(const char *what, const char *in, const char *want)
{
    char *r = srs_redact_text(in);
    const char *got = r ? r : in;
    checks++;
    if (strcmp(got, want)) { fails++; printf("  FAIL  %s\n        in:   %s\n        got:  %s\n        want: %s\n", what, in, got, want); }
    else printf("  ok    %s\n", what);
    free(r);
}
static void ui(const char *what, const char *in, const char *want)
{
    char *r = srs_hide_userinfo(in);
    checks++;
    if (!r || strcmp(r, want)) { fails++; printf("  FAIL  %s: got \"%s\", want \"%s\"\n", what, r ? r : "(null)", want); }
    else printf("  ok    %s\n", what);
    free(r);
}
static void more(const char *what, const char *in, const char *want)
{
    char b[256];
    snprintf(b, sizeof b, "%s", in);
    ex_redact_more(b);
    checks++;
    if (strcmp(b, want)) { fails++; printf("  FAIL  %s: got \"%s\", want \"%s\"\n", what, b, want); }
    else printf("  ok    %s\n", what);
}

/* 4.3.3: what so_lines hands to a page */
static char g_long[4096];
static void l_text(srs_out *o, int c, int b, int mono, const char *t) { (void)o; (void)c; (void)b; (void)mono; snprintf(g_long + strlen(g_long), sizeof g_long - strlen(g_long), "%s", t); }
static void l_par(srs_out *o) { (void)o; }

int main(void)
{
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_REDACT_ROOT", "/nonexistent-made-up-pc", 1);
    setenv("SRS_TEST_REDACT_IDS", "A1B2C3D4E5F60718,eui.0025385b21404321,SER1ALONE99", 1);
    setenv("SRS_TEST_REDACT_HOST", "examplehost.example.org", 1);
    srs_redact = 1;

    puts("== the host name in its other forms");
    is("full name", "at examplehost.example.org now", "at XXXXXXXXXXX.XXXXXXX.XXX now");
    is("short name", "at examplehost now", "at XXXXXXXXXXX now");
    is("NetBIOS form (capitals)", "NetBIOS Name EXAMPLEHOST", "NetBIOS Name XXXXXXXXXXX");
    is("only as a whole word", "examplehosts", "examplehosts");

    puts("== values printed in another form than they are listed");
    is("NTFS volume serial, short form", "serial E5F6-0718", "serial XXXX-XXXX");
    is("NTFS serial, whole", "A1B2C3D4E5F60718", "XXXXXXXXXXXXXXXX");
    is("EUI-64 without its prefix", "eui64 0025385b21404321", "eui64 XXXXXXXXXXXXXXXX");
    is("smartctl WWN in groups", "LU WWN Device Id: 5 000c50 0a1b2c3d4", "LU WWN Device Id: X XXXXXX XXXXXXXXX");
    is("smartctl EUI-64 in groups, next line kept", "Namespace 1 IEEE EUI-64:   002538 5b21404321\nLocal Time is: Mon", "Namespace 1 IEEE EUI-64:   XXXXXX XXXXXXXXXX\nLocal Time is: Mon");
    is("SCSI logical unit id", "Logical Unit id:      0x5000c500a1b2c3d4", "Logical Unit id:      XXXXXXXXXXXXXXXXXX");

    puts("== LUKS and LVM IDs without dashes");
    is("dm/uuid of a LUKS2 volume", "CRYPT-LUKS2-0123456789abcdef0123456789abcdef-luks-01234567-89ab-cdef-0123-456789abcdef",
       "CRYPT-LUKS2-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX-luks-XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX");
    is("by-id link", "dm-uuid-CRYPT-LUKS1-0123456789abcdef0123456789abcdef-home", "dm-uuid-CRYPT-LUKS1-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX-home");
    is("LVM", "LVM-abcdefghijklmnopqrstuvwxyz012345ABCDEFGHIJKLMNOPQRSTUVWXYZ012345 on sda2", "LVM-XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX on sda2");
    is("a plain 32-digit checksum stays", "md5 0123456789abcdef0123456789abcdef", "md5 0123456789abcdef0123456789abcdef");

    puts("== MAC addresses in other shapes");
    is("plain MAC", "aa:bb:cc:dd:ee:ff", "aa:bb:cc:XX:XX:XX");
    is("Bluetooth sink", "bluez_output.AA_BB_CC_DD_EE_FF.1", "bluez_output.AA_BB_CC_XX_XX_XX.1");
    is("BlueZ device path", "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF", "/org/bluez/hci0/dev_AA_BB_CC_XX_XX_XX");
    is("PCIe Device Serial Number", "Device Serial Number a0-36-9f-ff-ff-12-34-56", "Device Serial Number a0-36-9f-XX-XX-XX-XX-XX");
    is("firewall log, 14 pairs", "MAC=aa:bb:cc:dd:ee:ff:11:22:33:44:55:66:08:00 SRC", "MAC=aa:bb:cc:XX:XX:XX:XX:XX:XX:XX:XX:XX:XX:XX SRC");
    is("DHCPv6 DUID, 10 pairs", "00:03:00:01:aa:bb:cc:dd:ee:ff", "00:03:00:XX:XX:XX:XX:XX:XX:XX");
    is("an MD5 sum stays", "00:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff", "00:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff");
    is("a time and a date stay", "2026-12-24 08:26:02", "2026-12-24 08:26:02");
    is("a PCI address stays", "0000:03:00.0", "0000:03:00.0");

    puts("== the shortest texts and the end of a text (4.3.3: rules that cannot match are not tried)");
    is("a MAC and nothing else, at the end", "x aa:bb:cc:dd:ee:ff", "x aa:bb:cc:XX:XX:XX");
    is("a device named after its MAC, 15 characters", "wlx001122334455", "wlx001122XXXXXX");
    is("the same at the end", "dev enx001122334455", "dev enx001122XXXXXX");
    is("one character short", "wlx00112233445", "wlx00112233445");
    is("a value that is the whole text", "SER1ALONE99", "XXXXXXXXXXX");
    is("a value longer than the text", "SER1ALONE9", "SER1ALONE9");
    is("a value at the end of a text of 300", "                                                                                                                                                                                                                                                                                                 SER1ALONE99",
       "                                                                                                                                                                                                                                                                                                 XXXXXXXXXXX");
    is("a serial after '=' alone", "SAS address = 0x5000c500a1b2c3d4", "SAS address = XXXXXXXXXXXXXXXXXX");
    is("a UUID and nothing else", "01234567-89ab-cdef-0123-456789abcdef", "XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX");

    puts("== NVMe subsystem names");
    is("made by the kernel", "nqn.2014.08.org.nvmexpress:144d144dS5GXNX0T123456A     Samsung SSD 980",
       "nqn.2014.08.org.nvmexpress:XXXXXXXXXXXXXXXXXXXXXXX     Samsung SSD 980");
    is("cut text: the next line stays", "nqn.2014.08.org.nvmexpress:144d144dS5\nNext Line", "nqn.2014.08.org.nvmexpress:XXXXXXXXXX\nNext Line");
    is("a maker's own", "nqn.1994-11.com.example:nvme:MODEL:M.2:S69ENX0T123456 end", "nqn.1994-11.com.example:nvme:MODEL:M.2:XXXXXXXXXXXXXX end");
    is("the discovery name stays", "nqn.2014-08.org.nvmexpress.discovery", "nqn.2014-08.org.nvmexpress.discovery");

    puts("== passwords in addresses");
    is("in any redacted text", "proxy http://joe:p@ss@proxy:3128/ set", "proxy http://XXXXXXXX@proxy:3128/ set");
    is("an address without a password stays", "see https://example.org/@page", "see https://example.org/@page");
    ui("user:password", "http://user:pass@proxy:3128", "http://****@proxy:3128");
    ui("a password with @ and #", "http://user:p@s#s@proxy:3128", "http://****@proxy:3128");
    ui("no scheme", "user:pass@proxy:3128", "****@proxy:3128");
    ui("two addresses", "a=http://u:p@h1 b=ftp://x:y@h2/z", "a=http://****@h1 b=ftp://****@h2/z");
    ui("sshfs source stays", "user@host:/path", "user@host:/path");
    ui("nothing to hide", "http://proxy:3128", "http://proxy:3128");
    ui("empty", "", "");
    ui("an apostrophe", "http://joe:pa'ss@proxy:3128", "http://****@proxy:3128");
    ui("a quote", "http://joe:pa\"ss@proxy:3128", "http://****@proxy:3128");
    ui("a slash", "http://joe:pa/ss@proxy:3128", "http://****@proxy:3128");
    ui("a space", "http://joe:pa ss@proxy:3128", "http://****@proxy:3128");
    ui("no scheme, an apostrophe", "joe:pa'ss@proxy:3128", "****@proxy:3128");
    is("an apostrophe, in any text", "x http://joe:pa'ss@proxy y", "x http://XXXXXXXXX@proxy y");
    is("a slash, in any text", "x http://joe:pa/ss@proxy y", "x http://XXXXXXXXX@proxy y");
    is("a token alone", "https://madeuptoken1@example.org/r.git", "https://XXXXXXXXXXXX@example.org/r.git");
    is("host and port, then an e-mail address", "http://host:3128/ mail joe@example.net", "http://host:3128/ mail joe@example.net");
    {   /* a long value takes no long time (it was quadratic) */
        char *big = malloc(400001), *r;
        int i;
        for (i = 0; i < 400000; i++) big[i] = ",a"[i & 1];
        big[399999] = '@'; big[400000] = 0;
        r = srs_hide_userinfo(big);
        checks++;
        if (!r || strcmp(r, big)) { fails++; puts("  FAIL  long value"); } else puts("  ok    a 400 KB value (a time limit would show here)");
        free(r); free(big);
    }

    puts("== DNS Names as the window's Copy has it, smartctl's serial");
    is("names", "NetBIOS Name\tPC1\tPC1\nLegacy Account Name\tPC1\\alex\nFull Name (GECOS)\tJos\xc3\xa9 Doe\nUser ID\t1000",
       "NetBIOS Name\tXXX\tXXX\nLegacy Account Name\tXXX\\alex\nFull Name (GECOS)\tXXXXX XXX\nUser ID\t1000");
    is("descriptive name and place", "PrettyHostname\tAlex's Laptop\nChassis\tlaptop\nLocation (hostnamectl)\tAttic", "PrettyHostname\tXXXX'X XXXXXX\nChassis\tlaptop\nLocation (hostnamectl)\tXXXXX");
    is("smartctl serial", "Serial Number:    ZX9MADEUP\nFirmware Version: 1.0", "Serial Number:    XXXXXXXXX\nFirmware Version: 1.0");

    puts("== reading the list again leaves the path of another item alone");
    {
        char dir[] = "/tmp/srs-redact-unit.XXXXXX", p[200];
        const char *held;
        FILE *f;
        if (!mkdtemp(dir)) return 2;
        snprintf(p, sizeof p, "mkdir -p %s/.cache/srs/root", dir);
        if (system(p)) return 2;
        snprintf(p, sizeof p, "%s/.cache/srs/root/msrs.txt", dir); if ((f = fopen(p, "w"))) fclose(f);
        snprintf(p, sizeof p, "%s/.cache/srs/root/dmidecode.txt", dir); if ((f = fopen(p, "w"))) { fputs("\tSerial Number: B0ARDMADEUP7\n", f); fclose(f); }
        setenv("HOME", dir, 1);
        setenv("SRS_TEST_REDACT_DMI", "1", 1);
        held = so_root_file("msrs.txt");
        srs_redact_refresh();
        is("the board serial that came with Run as root", "board B0ARDMADEUP7", "board XXXXXXXXXXXX");
        checks++;
        if (!held || !strstr(held, "/msrs.txt")) { fails++; puts("  FAIL  the held path changed"); } else puts("  ok    the held path is unchanged");
        unsetenv("SRS_TEST_REDACT_DMI");
        snprintf(p, sizeof p, "rm -rf %s", dir);
        if (system(p)) return 2;
    }

    puts("== the list is read again (a drive plugged in, Run as root)");
    is("not known yet", "NEWDR1VE77", "NEWDR1VE77");
    setenv("SRS_TEST_REDACT_IDS", "NEWDR1VE77", 1);
    srs_redact_refresh();
    is("known after the refresh", "NEWDR1VE77", "XXXXXXXXXX");
    is("an unplugged drive stays hidden", "SER1ALONE99", "XXXXXXXXXXX");

    puts("== the user's name (explain, Boot Check)");
    setenv("SRS_TEST_EXPLAIN_USER", "maryann", 1);
    more("normal user", "/home/maryann/x", "/home/XXXXXXX/x");
    setenv("SRS_TEST_EXPLAIN_USER", "root", 1);
    setenv("SUDO_USER", "maryann", 1);
    more("under sudo", "/home/maryann/x", "/home/XXXXXXX/x");
    unsetenv("SUDO_USER");
    more("plain root: no other name", "/home/maryann/x", "/home/maryann/x");

    puts("== reports saved again and again by one program (the window): each asks again");
    {
        char dir[] = "/tmp/srs-redact-unit.XXXXXX", rep[200], p[300], *t;
        int i, n, was = srs_redact;
        srs_redact = 0;
        if (!mkdtemp(dir)) return 2;
        snprintf(g_ans, sizeof g_ans, "%s/ans", dir);
        snprintf(rep, sizeof rep, "%s/rep", dir);
        for (i = 1; i <= 3; i++) {
            char want[20];
            FILE *f = fopen(g_ans, "w");
            if (!f) return 2;
            fprintf(f, "answer-%d", i);
            fclose(f);
            snprintf(want, sizeof want, "answer-%d", i);
            srs_save("[ask][ask]", rep);
            n = 0;
            if (rd_all(rep, &t) >= 0) { char *q = t; while ((q = strstr(q, want))) { n++; q++; } free(t); }
            checks++;
            if (n != 2) { fails++; printf("  FAIL  report %d: its own answer %d times, not 2\n", i, n); } else printf("  ok    report %d has the answer of its own time, twice\n", i);
        }
        {   /* a page in the window between two reports: never a kept answer */
            const char *av[] = { "sh", "-c", p, NULL };
            snprintf(p, sizeof p, "echo x >>%s.n; echo fresh; : '{ mokutil --sb-state ;'", g_ans);
            for (i = 0; i < 2; i++) { t = NULL; run_out(&t, av); free(t); }
        }
        snprintf(p, sizeof p, "%s.n", g_ans);
        n = rd_all(p, &t);
        if (n >= 0) free(t);
        checks++;
        if (n != 2 * 5) { fails++; printf("  FAIL  asked %d times, not 5 (3 reports, 2 pages)\n", n / 2); } else puts("  ok    asked once for each report and once for each page");
        snprintf(p, sizeof p, "rm -rf %s", dir);
        if (system(p)) return 2;
        srs_redact = was;
    }

    puts("== a line longer than a page shows: masked before it is cut");
    {
        srs_out o = { .text = l_text, .par = l_par };
        char in[2200];
        memset(in, '.', sizeof in);
        memcpy(in + 2040, " SER1ALONE99 ", 13);   /* the cut (2047 characters) falls inside it */
        in[sizeof in - 1] = 0;
        so_lines(&o, C_VALUE, in);
        checks++;
        if (strlen(g_long) != 2047 || strstr(g_long, "SER1")) { fails++; printf("  FAIL  %zu characters, ends in \"%s\"\n", strlen(g_long), g_long + (strlen(g_long) > 12 ? strlen(g_long) - 12 : 0)); }
        else puts("  ok    the first part of an identifier at the cut is masked");
    }

    printf("redact-unit: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
