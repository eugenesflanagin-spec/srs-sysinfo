/* tests/burnerd_nvme_gate_unit.c - the one choke point of srs-burnerd's NVMe reads (SRS 4.2.2): bn_admin() in burnerd_nvme.c.
 * This file INCLUDES burnerd_nvme.c, built with -DSRS_BURNERD_TEST, so the static bn_admin() and the test build's stand-in below it
 * (answers from <root>/fake-nvme/..., logs each opcode that passed the gate to <root>/fake-nvme/opcodes.log) can be called directly:
 * every command but Identify Controller (CNS 1, namespace 0) and Get Features FID 0x02 with SEL 0 must be refused with EPERM, and
 * nothing of a refused command may reach the log (= the ioctl). Final review M1: of those two, every other field must be exactly
 * as burnerd_nvme.c builds it (no flags, namespace 0, cdw2/3 and cdw11-15 0, no metadata, timeout 0; Identify: a 4096-byte buffer;
 * Get Features: no data at all - the power state comes back in the result). No device, no socket, no real /dev/nvme*.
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

static unsigned char gbuf[BN_ID_BYTES];

/* a command exactly as burnerd_nvme.c builds it: Identify Controller (op 0x06: CNS 1, a 4096-byte buffer) or Get Features
   FID 0x02 SEL 0 (op 0x0A: no data, the answer comes back in result); any other opcode gets the Identify fields */
static void base(struct nvme_admin_cmd *c, unsigned op)
{
    memset(c, 0, sizeof *c);
    c->opcode = (unsigned char)op;
    if (op == 0x0A) { c->cdw10 = 0x02; return; }
    c->cdw10 = 1;
    c->addr = (uint64_t)(uintptr_t)gbuf;
    c->data_len = BN_ID_BYTES;
}

/* one command through the gate: its return value and errno */
static int run(struct nvme_admin_cmd *c, int *err)
{
    int r;
    errno = 0;
    r = bn_admin(-1, c);
    *err = errno;
    return r;
}

/* the base command of op with cdw10 / cdw11 / nsid set */
static int try(unsigned op, unsigned nsid, unsigned c10, unsigned c11, int *err)
{
    struct nvme_admin_cmd c;
    base(&c, op);
    c.nsid = nsid;
    c.cdw10 = c10;
    c.cdw11 = c11;
    return run(&c, err);
}

/* final review M1: the base command of op with ONE more field changed must be refused (EPERM) */
static int refused_with(unsigned op, const char *field, int *err)
{
    struct nvme_admin_cmd c;
    base(&c, op);
    if (!strcmp(field, "flags")) c.flags = 1;
    else if (!strcmp(field, "nsid")) c.nsid = 1;
    else if (!strcmp(field, "nsid-all")) c.nsid = 0xFFFFFFFFu;
    else if (!strcmp(field, "cdw2")) c.cdw2 = 1;
    else if (!strcmp(field, "cdw3")) c.cdw3 = 1;
    else if (!strcmp(field, "metadata")) c.metadata = (uint64_t)(uintptr_t)gbuf;
    else if (!strcmp(field, "metadata_len")) c.metadata_len = 64;
    else if (!strcmp(field, "addr")) c.addr = (uint64_t)(uintptr_t)gbuf;
    else if (!strcmp(field, "no-addr")) c.addr = 0;
    else if (!strcmp(field, "data_len")) c.data_len = op == 0x0A ? 4096 : 512;
    else if (!strcmp(field, "data_len-big")) c.data_len = 8192;
    else if (!strcmp(field, "cdw11")) c.cdw11 = 1;
    else if (!strcmp(field, "cdw12")) c.cdw12 = 1;
    else if (!strcmp(field, "cdw13")) c.cdw13 = 1;
    else if (!strcmp(field, "cdw14")) c.cdw14 = 1;
    else if (!strcmp(field, "cdw15")) c.cdw15 = 1;
    else if (!strcmp(field, "timeout")) c.timeout_ms = 5000;
    return run(&c, err) == -1 && *err == EPERM;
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
    {   /* final review M1: every other field of the two allowed commands must be zero (or exactly the buffer of Identify) */
        static const char *const idf[] = { "flags", "nsid", "nsid-all", "cdw2", "cdw3", "metadata", "metadata_len", "no-addr", "data_len",
                                           "data_len-big", "cdw11", "cdw12", "cdw13", "cdw14", "cdw15", "timeout", NULL };
        static const char *const gff[] = { "flags", "nsid", "nsid-all", "cdw2", "cdw3", "metadata", "metadata_len", "addr", "data_len",
                                           "cdw11", "cdw12", "cdw13", "cdw14", "cdw15", "timeout", NULL };
        int k;
        for (k = 0; idf[k]; k++) CHECK(refused_with(0x06, idf[k], &e), "Identify Controller with %s set: refused (EPERM)", idf[k]);
        for (k = 0; gff[k]; k++) CHECK(refused_with(0x0A, gff[k], &e), "Get Features FID 0x02 with %s set: refused (EPERM)", gff[k]);
    }
    CHECK(log_lines(dir) == (long)n, "nothing of a refused command reached the stand-in / ioctl: log %ld lines, was %u", log_lines(dir), n);
    /* the table of allowed opcodes is the same two */
    for (op = 0, bad = 0; op < 256; op++) if (bn_opcode_allowed((unsigned char)op) != (op == 0x06 || op == 0x0A)) bad++;
    CHECK(!bad, "bn_opcode_allowed wrong for %u opcodes", bad);

    snprintf(p, sizeof p, "rm -rf '%s'", dir);
    if (system(p)) { /* (a scratch folder left behind in /tmp is harmless) */ }
    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
