/* tests/burnerd_nvme_gate_unit.c - the one choke point of srs-burnerd's NVMe reads (SRS 4.2.2): bn_admin() in burnerd_nvme.c.
 * This file INCLUDES burnerd_nvme.c, built with -DSRS_BURNERD_TEST, so the static bn_admin() and the test build's stand-in below it
 * (answers from <root>/fake-nvme/..., logs each opcode that passed the gate to <root>/fake-nvme/opcodes.log) can be called directly:
 * every command but Identify Controller (CNS 1, namespace 0) and Get Features FID 0x02 with SEL 0 must be refused with EPERM, and
 * nothing of a refused command may reach the log (= the ioctl). No device, no socket, no real /dev/nvme*.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burnerd_nvme.c"

#include <sys/stat.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("  FAIL  "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static long log_lines(const char *dir)
{
    char p[PATH_MAX + 32], line[32];
    long n = 0;
    FILE *f;
    snprintf(p, sizeof p, "%s/fake-nvme/opcodes.log", dir);
    if (!(f = fopen(p, "r"))) return 0;
    while (fgets(line, sizeof line, f)) n++;
    fclose(f);
    return n;
}

/* one command through the gate: its return value and errno (the command is a fresh nvme_admin_cmd with these fields) */
static int try(unsigned op, unsigned nsid, unsigned c10, unsigned c11, int *err)
{
    static unsigned char buf[BN_ID_BYTES];
    struct nvme_admin_cmd c;
    int r;
    memset(&c, 0, sizeof c);
    c.opcode = (unsigned char)op;
    c.nsid = nsid;
    c.cdw10 = c10;
    c.cdw11 = c11;
    c.addr = (uint64_t)(uintptr_t)buf;
    c.data_len = BN_ID_BYTES;
    errno = 0;
    r = bn_admin(-1, &c);
    *err = errno;
    return r;
}

int main(void)
{
    char dir[PATH_MAX], p[PATH_MAX + 64];
    const char *tmp = getenv("TMPDIR");
    unsigned op, n, bad = 0;
    int e, r;
    FILE *f;
    snprintf(dir, sizeof dir, "%s/srsgateXXXXXX", tmp && tmp[0] == '/' ? tmp : "/tmp");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(p, sizeof p, "%s/fake-nvme", dir); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/fake-nvme/nvme0", dir); mkdir(p, 0700);
    snprintf(p, sizeof p, "%s/fake-nvme/nvme0/idctrl.bin", dir);
    f = fopen(p, "wb");
    if (!f) { perror(p); return 2; }
    { static unsigned char z[BN_ID_BYTES]; fwrite(z, 1, sizeof z, f); fclose(f); }
    snprintf(p, sizeof p, "%s/fake-nvme/nvme0/ps", dir);
    f = fopen(p, "w");
    if (!f) { perror(p); return 2; }
    fputs("2\n", f); fclose(f);
    snprintf(fake_dir, sizeof fake_dir, "%s", dir);
    snprintf(fake_ctrl, sizeof fake_ctrl, "nvme0");

    /* what is allowed: exactly the two commands, and they reach the stand-in (one log line each) */
    r = try(0x06, 0, 1, 0, &e);
    CHECK(r == 0 && log_lines(dir) == 1, "Identify Controller (0x06, CNS 1): r %d errno %d log %ld", r, e, log_lines(dir));
    r = try(0x0A, 0, 0x02, 0, &e);
    CHECK(r == 0 && log_lines(dir) == 2, "Get Features FID 0x02 SEL 0: r %d errno %d log %ld", r, e, log_lines(dir));
    n = (unsigned)log_lines(dir);
    /* what is refused: EPERM, and the log does not grow (the command never reached the stand-in or the ioctl) */
    for (op = 0; op < 256; op++) {   /* every other opcode, with the fields of an allowed one */
        if (op == 0x06 || op == 0x0A) continue;
        if (try(op, 0, 1, 0, &e) != -1 || e != EPERM) bad++;
        if (try(op, 0, 0x02, 0, &e) != -1 || e != EPERM) bad++;
    }
    CHECK(!bad, "%u other-opcode commands were not refused with EPERM", bad);
    CHECK(try(0x06, 0, 0, 0, &e) == -1 && e == EPERM, "Identify CNS 0 (a namespace) refused");
    CHECK(try(0x06, 0, 2, 0, &e) == -1 && e == EPERM, "Identify CNS 2 (the namespace list) refused");
    CHECK(try(0x06, 0, 0x00010001, 0, &e) == -1 && e == EPERM, "Identify with a controller id in cdw10 refused");
    CHECK(try(0x06, 1, 1, 0, &e) == -1 && e == EPERM, "Identify with a namespace id refused");
    CHECK(try(0x0A, 0, 0x01, 0, &e) == -1 && e == EPERM, "Get Features FID 0x01 (arbitration) refused");
    CHECK(try(0x0A, 0, 0x03, 0, &e) == -1 && e == EPERM, "Get Features FID 0x03 refused");
    CHECK(try(0x0A, 0, 0x0C, 0, &e) == -1 && e == EPERM, "Get Features FID 0x0C (autonomous power state transition) refused");
    CHECK(try(0x0A, 0, 0x100 | 0x02, 0, &e) == -1 && e == EPERM, "Get Features FID 0x02 with SEL 1 (default value) refused");
    CHECK(try(0x0A, 0, 0x200 | 0x02, 0, &e) == -1 && e == EPERM, "Get Features FID 0x02 with SEL 2 (saved value) refused");
    CHECK(try(0x0A, 0, 0x300 | 0x02, 0, &e) == -1 && e == EPERM, "Get Features FID 0x02 with SEL 3 (supported capabilities) refused");
    CHECK(try(0x0A, 0, 0x02, 1, &e) == -1 && e == EPERM, "Get Features FID 0x02 with cdw11 set refused");
    CHECK(try(0x09, 0, 0x02, 0, &e) == -1 && e == EPERM, "Set Features (0x09) FID 0x02 refused");
    CHECK(try(0x80, 0, 0x02, 0, &e) == -1 && e == EPERM, "Format NVM (0x80) refused");
    CHECK(try(0x84, 0, 0x02, 0, &e) == -1 && e == EPERM, "Sanitize (0x84) refused");
    CHECK(try(0x10, 0, 0x02, 0, &e) == -1 && e == EPERM, "Firmware Commit (0x10) refused");
    CHECK(log_lines(dir) == (long)n, "nothing of a refused command reached the stand-in / ioctl: log %ld lines, was %u", log_lines(dir), n);
    /* the table of allowed opcodes is the same two */
    for (op = 0, bad = 0; op < 256; op++) if (bn_opcode_allowed((unsigned char)op) != (op == 0x06 || op == 0x0A)) bad++;
    CHECK(!bad, "bn_opcode_allowed wrong for %u opcodes", bad);

    snprintf(p, sizeof p, "rm -rf '%s'", dir);
    if (system(p)) { /* (a scratch folder left behind in /tmp is harmless) */ }
    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
