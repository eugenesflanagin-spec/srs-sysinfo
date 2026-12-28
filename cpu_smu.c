/* cpu_smu.c - the CPU's SMU: the family, each core's Curve Optimizer value and (4.0, chain A Task 5) ONE write, one
 * core's CO (see cpu_smu.h).
 *
 * The one write: RSMU 0x06 SetDldoPsmMargin on Zen 4 Raphael, arg0 = (ccd << 28) | (core_in_ccd << 20) |
 * (co & 0xFFFF), args 1-5 = 0 - from ZenStates-Core (Zen4Settings.cs, commit 1df927e "-40 is successfully set") and ZenSMU
 * (zen4_desktop, and its log on a Ryzen 7 7800X3D), the sources and the corrected history in cpu_smu_msgs.c. THE STATUS
 * OF A SET PROVES NOTHING: srs-burnerd reads every core back. Every command - the reads too - goes through cs_smu_send,
 * the one function that writes smu_args and rsmu_cmd, with the table cs_co_msgs (0xD5 / 0x06 only).
 *
 * The driver's files are opened with open() / write() / read() (never stdio): one write() of exactly 24 bytes to smu_args
 * and of exactly 4 bytes to rsmu_cmd (the driver takes exactly that many or answers 0 and keeps nothing - drv.c
 * smu_args_store / rsmu_cmd_store), each file opened fresh for every step. No write loop: a short write is an error and
 * nothing more is sent. mp1_smu_cmd and hsmp_smu_cmd are never opened.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "tjson.h"

#include <ctype.h>
#include <limits.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

/* ryzen_smu's codename numbers (its README table and smu.h enum smu_processor_codename; ZenSMU's Codename matches) */
static const char *const codenames[] = {
    NULL, "Colfax", "Renoir", "Picasso", "Matisse", "Threadripper", "Castle Peak", "Raven Ridge", "Raven Ridge 2",
    "Summit Ridge", "Pinnacle Ridge", "Rembrandt", "Vermeer", "Van Gogh", "Cezanne", "Milan", "Dali", "Lucienne", "Naples",
    "Chagall", "Raphael", "Phoenix", "Strix Point", "Granite Ridge", "Hawk Point", "Storm Peak", "Strix Halo", "Shimada Peak",
};

/* The read message per family (GetDldoPsmMargin, RSMU). Sources, each a fact with its file (no code copied):
     Raphael 0xD5  ZenStates-Core Hardware/Smu/Settings/Zen4Settings.cs (Rsmu.SMU_MSG_GetDldoPsmMargin = 0xD5; also its
                   Dragon Range, which ryzen_smu reports as Raphael: family 19h model 61h, smu.c) and ZenSMU
                   hw/profiles/mod.rs zen4_desktop (get_co_per_core = rsmu 0xD5). The one family SRS reads: checked on a
                   Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) on 2026-12-05 against two real values - all 8 cores read -25
                   while -25 was applied (by a boot-time SMU tool, ZenSMU) and -10 after the BIOS was set to all-core -10;
                   the answer words were 0xFFFFFFE7 / 0xFFFFFFF6 (the CO sign-extended to 32 bits).
     Granite Ridge 0xD5  Zen5Settings.cs inherits Zen4Settings; ZenSMU zen5_desktop = zen4_desktop. Not checked on a real CPU.
     Vermeer 0x7C  ZenStates-Core Zen2Settings.cs ("// Not sure"), inherited by Zen3Settings; ZenSMU zen3_desktop. Not checked.
     Cezanne 0xC3  ZenStates-Core APUSettings1_Cezanne.cs; ZenSMU apu1_base. Argument = the core's number. Not checked.
     Phoenix / Hawk Point 0xE1  ZenStates-Core APUSettings1_Phoenix.cs; ZenSMU apu1_phoenix. Argument = the core's number.
                   Not checked.
   (ZenSMU cites ZenStates-Core for these, so the two are not independent.) Only the family marked verified (Raphael) is read; the others
   are listed so the message names the family and a later SRS can turn one on after a real owner report.
   4.0 (chain A Task 5): the set message, on the Raphael row only - RSMU 0x06 SetDldoPsmMargin (CS_MSG_SET_CO), from
   ZenStates-Core Zen4Settings.cs (869b7e8) and its commit 1df927e (2022-11-01, "the range is different on Raphael, -40 is
   successfully set"), ZenSMU zen4_desktop (e5ebbd4) and its log on a Ryzen 7 7800X3D; corrected history (ZenStates-Core
   sent MP1 0x35 on Raphael in 2022-11..2024-03 and again since 2c957d7) in cpu_smu_msgs.c. The set was checked on a Ryzen 7
   7800X3D on 2026-12-08 (chain A Task 16 Stage A): core 7 -25 -> -24 -> -25, every core read back, only core 7 changed.
   write_ok = 1 there only
   (desktop Raphael; cs_write_gate adds one CCD with all 8 cores, no Dragon Range and no disabled CCD). Every other row: 0, 0. */
static const cs_family families[] = {
    { 12, "Vermeer", "Zen 3", 0x7C, CS_ARG_CCD_CORE, 0, 0, 0 },
    { 14, "Cezanne", "Zen 3", 0xC3, CS_ARG_INDEX, 0, 0, 0 },
    { 20, "Raphael", "Zen 4", CS_MSG_GET_CO, CS_ARG_CCD_CORE, 1, CS_MSG_SET_CO, 1 },
    { 21, "Phoenix", "Zen 4", 0xE1, CS_ARG_INDEX, 0, 0, 0 },
    { 24, "Hawk Point", "Zen 4", 0xE1, CS_ARG_INDEX, 0, 0, 0 },
    { 23, "Granite Ridge", "Zen 5", 0xD5, CS_ARG_CCD_CORE, 0, 0, 0 },
};

const cs_family *cs_family_of(int codename)
{
    size_t i;
    for (i = 0; i < sizeof families / sizeof families[0]; i++)
        if (families[i].codename == codename) return &families[i];
    return NULL;
}

const char *cs_codename_name(int codename)
{
    return codename > 0 && codename < (int)(sizeof codenames / sizeof codenames[0]) ? codenames[codename] : NULL;
}

unsigned cs_core_arg(const cs_family *f, int ccd, int core_in_ccd, int index)
{
    if (f && f->arg == CS_ARG_INDEX) return (unsigned)index;
    return ((unsigned)ccd << 28) | ((unsigned)(core_in_ccd % 8) << 20);
}

int cs_sign_extended(unsigned raw)
{
    return (raw >> 16) == ((raw & 0x8000u) ? 0xFFFFu : 0u);
}

int cs_decode(unsigned raw, int *co)
{
    int v = (int)(int16_t)(uint16_t)(raw & 0xFFFFu);
    /* the real SMU answers the CO sign-extended to 32 bits (0xFFFFFFE7 = -25, 0xFFFFFFF6 = -10 on a Ryzen 7 7800X3D,
       2026-12-05); any other upper half (a mask echoed back, 0x0000FFE7, another program's data) is not a CO. Note: core
       0's mask is 0, so its echo 0x00000000 still passes here as a real CO 0 - an echo is told by the other cores (one_pass
       judges the set) */
    if (!cs_sign_extended(raw)) return -1;
    if (v < CS_CO_MIN || v > CS_CO_MAX) return -1;
    *co = v;
    return 0;
}

int cs_layout(const ct_core *c, int n, int *ccd, int *core_in_ccd)
{
    int key[CT_MAX_CORES], cnt[CT_MAX_CORES], nk = 0, i, j, ok = n > 0;
    for (i = 0; i < n && i < CT_MAX_CORES; i++) {
        /* an unknown L3: its own group per (package, die), never the same as a real L3 id */
        int k = c[i].l3 >= 0 ? c[i].l3 : -1 - (c[i].package * 1024 + c[i].die);
        for (j = 0; j < nk && key[j] != k; j++) ;
        if (j == nk) { key[nk] = k; cnt[nk] = 0; nk++; }
        ccd[i] = j;
        core_in_ccd[i] = (c[i].core_id >= 0 ? c[i].core_id : i) % 8;   /* the core's own position, not its place in the list */
        cnt[j]++;
        if (c[i].l3 < 0 || c[i].package != c[0].package || c[i].core_id != i) ok = 0;
    }
    for (i = 0; i < n && i < CT_MAX_CORES; i++)   /* two cores of one CCD on one position: no mask can tell them apart */
        for (j = 0; j < i; j++)
            if (ccd[i] == ccd[j] && core_in_ccd[i] == core_in_ccd[j]) return -1;
    for (j = 0; j < nk; j++) if (cnt[j] > 8) return -1;
    return ok && nk == 1;
}

/* ------------------------------------------------------------------ files */
static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

static void put_le(unsigned char *b, unsigned v)
{
    b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24);
}
static unsigned get_le(const unsigned char *b)
{
    return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
}

/* (fix round 1, I-3) which file system the driver's files must be on: the real driver's files are sysfs attributes; in
   test mode a file on sysfs is a real kernel file and is never read or written */
#define CS_SYSFS_MAGIC 0x62656572ul   /* SYSFS_MAGIC, linux/magic.h */
int cs_fd_fs_ok(int fd, int real, char *why, size_t n)
{
    struct statfs sf;
    int sys;
    if (fstatfs(fd, &sf)) { snprintf(why, n, "the file's file system could not be checked: %s", strerror(errno)); return 0; }
    sys = (unsigned long)sf.f_type == CS_SYSFS_MAGIC;
    if (real && !sys) { snprintf(why, n, "the driver's file is not on sysfs, so it is not the ryzen_smu driver's; nothing was sent"); return 0; }
    if (!real && sys) { snprintf(why, n, "test mode: the file is on sysfs (a real kernel file); a test never reads or writes it"); return 0; }
    return 1;
}
/* 1 = the real driver (sysfs required), 0 = test mode (sysfs refused), -1 = a made-up root outside test mode (no check) */
static int fs_mode(const char *root) { return testing() ? 0 : root[0] ? -1 : 1; }

/* ONE write of exactly len bytes (the driver takes all or nothing). 0 = done, WR_SHORT = fewer bytes taken (*got says
   how many), WR_FS = the file is on the wrong file system (not written; fsw says why), else an errno. *tried = 1 once
   write() was called. Never a second write: a short write means stale arguments or nothing, so it is an error */
#define WR_SHORT (-1)
#define WR_FS (-2)
static int wr_exact(const char *path, const void *b, size_t len, ssize_t *got, int *tried, int fs, char *fsw, size_t fn)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW), e;
    ssize_t w;
    *got = 0;
    *tried = 0;
    if (fd < 0) return errno ? errno : EIO;
    if (fs >= 0 && !cs_fd_fs_ok(fd, fs, fsw, fn)) { close(fd); return WR_FS; }
    *tried = 1;
    do w = write(fd, b, len); while (w < 0 && errno == EINTR);
    e = w == (ssize_t)len ? 0 : w < 0 ? errno : WR_SHORT;
    *got = w < 0 ? 0 : w;
    close(fd);
    return e;
}

/* read exactly len bytes from the start of path. 0 = done, WR_FS = the wrong file system (fsw), else an errno (EIO = too
   short) */
static int rd_exact(const char *path, void *b, size_t len, int fs, char *fsw, size_t fn)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW), e = 0;
    size_t got = 0;
    if (fd < 0) return errno ? errno : EIO;
    if (fs >= 0 && !cs_fd_fs_ok(fd, fs, fsw, fn)) { close(fd); return WR_FS; }
    while (got < len) {
        ssize_t r = read(fd, (char *)b + got, len - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { e = r < 0 ? errno : EIO; break; }
        got += (size_t)r;
    }
    close(fd);
    return e;
}

static const char *err_words(int e)
{
    if (e == EACCES || e == EPERM) return "permission denied - it needs root (SRS reads it through its GPU service)";
    /* (release check S3) the unit makes the two files writable only when the driver is there as the service starts */
    if (e == EROFS) return "read-only here: the ryzen_smu driver was loaded after SRS's GPU service started - restart it once "
                           "(sudo systemctl restart srs-burnerd.service)";
    if (e == ENOENT) return "the file is missing";
    if (e == EIO) return "the driver gave a short answer";
    return strerror(e);
}

/* (fix round 3) the driver's codename file, strictly: 1 to 4 digits (0 .. 1000) and at most one newline, nothing else
   ("20\n" or "20"; not "20junk", "+20", " 20", "", "0020", an overflow). 0 = *v set; -1 = not a codename */
int cs_parse_codename(const char *s, long *v)
{
    long x = 0;
    int d = 0;
    if (!s) return -1;
    if (s[0] == '0' && s[1] >= '0' && s[1] <= '9') return -1;   /* (fix round 4) no leading zeros ("0020", "00") */
    for (; *s >= '0' && *s <= '9'; s++) {
        if (++d > 4) return -1;
        x = x * 10 + (*s - '0');
    }
    if (!d || x > 1000) return -1;
    if (*s == '\n') s++;
    if (*s) return -1;
    *v = x;
    return 0;
}

/* fail closed in test mode: a test never reaches the real driver. Refused: "" and any root that resolves to "/"; and (fix
   round 1, I-3) a made-up root whose driver folder resolves outside it (a symlinked or bind-mounted sys, sys/kernel or
   ryzen_smu_drv). 1 = refused (why says it), 0 = go on */
static int root_refused(const char *root, char *why, size_t n)
{
    if (!root || (testing() && (root[0] != '/' || !root[1]))) {
        snprintf(why, n, "test mode: the real CPU's SMU is never read or written");
        return 1;
    }
    if (root[0]) {   /* a made-up root that is really "/" ("//", "/tmp/..", a link to /): refused as well */
        char rp[PATH_MAX], d[PATH_MAX + 40], dp[PATH_MAX];
        size_t l;
        if (!realpath(root, rp) || !strcmp(rp, "/")) {
            snprintf(why, n, "test mode: the made-up root is the real one (or cannot be resolved); the real CPU's SMU is never read or written");
            return 1;
        }
        snprintf(d, sizeof d, "%s/sys/kernel/ryzen_smu_drv", root);
        if (!realpath(d, dp)) {
            if (errno == ENOENT || errno == ENOTDIR) return 0;   /* no driver folder there: nothing can be opened */
            snprintf(why, n, "test mode: the made-up root's driver folder cannot be resolved (%s); nothing is read or written", strerror(errno));
            return 1;
        }
        l = strlen(rp);
        if (strncmp(dp, rp, l) || dp[l] != '/') {
            snprintf(why, n, "test mode: the made-up root's driver folder leads outside it (%s); nothing is read or written", dp);
            return 1;
        }
    }
    return 0;
}

/* (fix round 1, I-5) srs-burnerd's write switch: off in every process until srs-burnerd's main turns it on */
static int smu_writes_on;
void cs_smu_writes_enable(void) { __atomic_store_n(&smu_writes_on, 1, __ATOMIC_SEQ_CST); }
void cs_smu_writes_disable(void) { __atomic_store_n(&smu_writes_on, 0, __ATOMIC_SEQ_CST); }
int cs_smu_writes_enabled(void) { return __atomic_load_n(&smu_writes_on, __ATOMIC_SEQ_CST); }

static int gate_static(const char *root, const cs_family *f, ct_core *c, int *n, int *ccd, int *cin, char *why, size_t wn);
static int read_small(const char *path, char *b, size_t n);
static int read_whole(const char *path, char **buf, size_t *len, size_t max, long long end_ms);

/* (fix round 4) is (ccd, slot) one of the n cores as cs_layout numbered them? Returns how many cores that CCD has (0 = no
   such CCD), *found = 1 when the slot is one of them */
static int core_in_layout(const int *ccd, const int *cin, int n, unsigned want_ccd, unsigned want_slot, int *found)
{
    int i, cnt = 0;
    *found = 0;
    for (i = 0; i < n; i++)
        if ((unsigned)ccd[i] == want_ccd) {
            cnt++;
            if ((unsigned)cin[i] == want_slot) *found = 1;
        }
    return cnt;
}

/* the CO write gate for a CS_W_SET_CO row (the same as cs_write_gate without the reading), and (fix round 4) the core
   arg0 names - CCD in bits 31:28, slot in 22:20 - must be a core of the layout this gate has just checked: a CCD that is
   there, with all 8 cores, and a slot one of them has. Anything else is refused before smu_args is written */
static int co_gate(const char *root, int codename, unsigned arg0, char *why, size_t n)
{
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES];
    ct_core *c = calloc(CT_MAX_CORES, sizeof *c);
    int nc = 0, ok, found = 0, cnt;
    if (!c) { snprintf(why, n, "out of memory"); return 0; }
    ok = gate_static(root, cs_family_of(codename), c, &nc, ccd, cin, why, n);
    free(c);
    if (!ok) return 0;
    cnt = core_in_layout(ccd, cin, nc, CS_ARG_CCD(arg0), CS_ARG_SLOT(arg0), &found);
    if (cnt != 8 || !found) {
        snprintf(why, n, "argument 0x%08X names CCD %u slot %u, which is not one of this CPU's cores on a CCD with all 8 cores: not sent",
                 arg0, CS_ARG_CCD(arg0), CS_ARG_SLOT(arg0));
        return 0;
    }
    return 1;
}

/* a write's built-in gate (cs_ops.gate). 1 = this CPU may receive it with this argument; 0 = no (why), also for a gate
   this build does not know. Chain D adds its case here, calling its gate in its own file */
int cs_builtin_gate(int gate, const char *root, int codename, unsigned opcode, unsigned arg0, char *why, size_t n)
{
    switch (gate) {
    case CS_G_CO: return co_gate(root, codename, arg0, why, n);
    case CS_G_LIM: return cs_lim_gate(root, codename, opcode, arg0, why, n);   /* chain D (one appended case): its gate is at the end of this file */
    default:
        snprintf(why, n, "SMU message 0x%02X: unknown write gate %d: not sent", opcode, gate);
        return 0;
    }
}

/* (fix round 4) the central TARGET rule, for reads and writes: an argument that names a core (CS_T_CORE_MASK) is sent only
   when that (CCD, slot) is one of the cores this CPU has now - exactly the pairs cs_smu_read builds its own arguments
   from (ct_cores_at + cs_layout). A read of a CCD or a slot that is not there is refused, not sent. 1 = go on; 0 = no (why) */
static int target_ok(const char *root, const cs_op_class *cls, unsigned arg0, char *why, size_t n)
{
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], nc, found = 0;
    ct_core *c;
    if (cls->target == CS_T_WHOLE_CPU) return 1;
    if (cls->target != CS_T_CORE_MASK) {
        snprintf(why, n, "SMU message 0x%02X has no target rule in the central list: not sent", cls->opcode);
        return 0;
    }
    if (!(c = calloc(CT_MAX_CORES, sizeof *c))) { snprintf(why, n, "out of memory"); return 0; }
    nc = ct_cores_at(root, c, CT_MAX_CORES);
    if (nc <= 0 || cs_layout(c, nc, ccd, cin) < 0) {
        free(c);
        snprintf(why, n, "the CPU's cores could not be read, or two of them share one position: which core argument 0x%08X names is not "
                 "known (message 0x%02X not sent)", arg0, cls->opcode);
        return 0;
    }
    free(c);
    if (!core_in_layout(ccd, cin, nc, CS_ARG_CCD(arg0), CS_ARG_SLOT(arg0), &found) || !found) {
        snprintf(why, n, "argument 0x%08X names CCD %u slot %u, which is not one of this CPU's cores (message 0x%02X not sent)",
                 arg0, CS_ARG_CCD(arg0), CS_ARG_SLOT(arg0), cls->opcode);
        return 0;
    }
    return 1;
}

int cs_smu_send(const char *root, const cs_msg_row *tab, size_t ntab, unsigned opcode, unsigned arg0, unsigned *out,
                unsigned *status, char *why, size_t n)
{
    unsigned char a[24], m[4], s[4], r[24];
    char pa[600], pc[600], pn[600], cn[32];
    const cs_msg_row *row;
    const cs_op_class *cls;
    const char *never;
    ssize_t got = 0;
    int e, tried = 0, fs, write = 0;
    long codename;
    if ((never = cs_never_what(CS_MB_RSMU, opcode))) {   /* FIRST, whatever table the caller gave */
        snprintf(why, n, "SMU message 0x%02X is on the never-list (%s): not sent", opcode, never);
        return CS_NOT_SENT;
    }
    if (root_refused(root, why, n)) return CS_NOT_SENT;
    snprintf(pn, sizeof pn, "%s/sys/kernel/ryzen_smu_drv/codename", root);
    if (read_small(pn, cn, sizeof cn) || cs_parse_codename(cn, &codename)) {
        snprintf(why, n, "the ryzen_smu driver's codename file could not be read: SMU message 0x%02X not sent", opcode);
        return CS_NOT_SENT;
    }
    if (!(row = cs_msg_find(tab, ntab, (int)codename, opcode))) {
        snprintf(why, n, "SMU message 0x%02X is not in the table of messages this caller may send for this CPU (codename %ld): not sent", opcode, codename);
        return CS_NOT_SENT;
    }
    /* (fix round 2) read or write, and the gate, from the CENTRAL list - never from the caller's row. Not listed as a read
       = a write; a write needs a built-in gate */
    if (!(cls = cs_op_find((int)codename, opcode))) {   /* (fix round 4) before any check of the caller's row runs */
        snprintf(why, n, "SMU message 0x%02X is not a read in the central list and has no built-in write gate on this CPU (codename %ld): not sent",
                 opcode, codename);
        return CS_NOT_SENT;
    }
    if (cls->which != row->which) {
        snprintf(why, n, "SMU message 0x%02X: the caller's table says it does something different from what the central list says: not sent", opcode);
        return CS_NOT_SENT;
    }
    /* (fix round 3) the argument: the CENTRAL rule first (allowed bits, value range - never the caller's row), then the
       row's own check, which can only refuse more */
    if (!cs_op_arg_ok(cls, arg0, why, n)) return CS_NOT_SENT;
    if (!cs_msg_arg_ok(row, arg0, why, n)) return CS_NOT_SENT;
    if (cls->kind != CS_K_READ) {   /* a write, whatever the row says */
        if (cls->gate == CS_G_NONE) {
            snprintf(why, n, "SMU message 0x%02X is not a read in the central list and has no built-in write gate on this CPU (codename %ld): not sent",
                     opcode, codename);
            return CS_NOT_SENT;
        }
        if (!cs_smu_writes_enabled()) {
            snprintf(why, n, "SMU writes go only through srs-burnerd (message 0x%02X not sent)", opcode);
            return CS_NOT_SENT;
        }
        if (!cs_builtin_gate(cls->gate, root, (int)codename, opcode, arg0, why, n)) return CS_NOT_SENT;   /* ALWAYS; it sees the argument */
        if (!target_ok(root, cls, arg0, why, n)) return CS_NOT_SENT;                             /* (fix round 4) the core it names is there */
        if (row->gate && !row->gate(root, why, n)) return CS_NOT_SENT;                           /* can only add */
        write = 1;
    } else if (!target_ok(root, cls, arg0, why, n)) return CS_NOT_SENT;   /* (fix round 4) a read of a core that is not there: not sent */
    fs = fs_mode(root);
    memset(a, 0, sizeof a);
    put_le(a, arg0);
    put_le(m, opcode);   /* the opcode as a binary 4-byte word, never text */
    snprintf(pa, sizeof pa, "%s/sys/kernel/ryzen_smu_drv/smu_args", root);
    snprintf(pc, sizeof pc, "%s/sys/kernel/ryzen_smu_drv/rsmu_cmd", root);
    if (write && !cs_smu_writes_enabled()) {   /* (fix round 3) read again: a gate (or anything since) may have switched it off */
        snprintf(why, n, "SMU writes go only through srs-burnerd (message 0x%02X not sent; switched off before smu_args)", opcode);
        return CS_NOT_SENT;
    }
    if ((e = wr_exact(pa, a, sizeof a, &got, &tried, fs, why, n))) {
        if (e == WR_SHORT) snprintf(why, n, "short write to smu_args (%zd of 24 bytes): nothing more was sent", got);
        else if (e != WR_FS) snprintf(why, n, "smu_args could not be written: %s", err_words(e));
        return CS_NOT_SENT;   /* rsmu_cmd not written: the SMU got no command from SRS */
    }
    if (write && !cs_smu_writes_enabled()) {   /* (fix round 3) read again, atomically, right before rsmu_cmd */
        snprintf(why, n, "SMU writes go only through srs-burnerd (message 0x%02X not sent; switched off before rsmu_cmd)", opcode);
        return CS_NOT_SENT;   /* only smu_args was written: the SMU got no command */
    }
    /* from here on the command may have reached the SMU: every failure is CS_SENT_UNKNOWN (read back) */
    if ((e = wr_exact(pc, m, sizeof m, &got, &tried, fs, why, n))) {
        if (e == WR_SHORT) snprintf(why, n, "short write to rsmu_cmd (%zd of 4 bytes): the message may or may not have been sent", got);
        else if (e != WR_FS) snprintf(why, n, "rsmu_cmd could not be written: %s", err_words(e));
        return tried ? CS_SENT_UNKNOWN : CS_NOT_SENT;
    }
    if ((e = rd_exact(pc, s, sizeof s, fs, why, n))) {
        if (e != WR_FS) snprintf(why, n, "rsmu_cmd's status could not be read: %s", err_words(e));
        return CS_SENT_UNKNOWN;
    }
    if ((e = rd_exact(pa, r, sizeof r, fs, why, n))) {
        if (e != WR_FS) snprintf(why, n, "smu_args could not be read back: %s", err_words(e));
        return CS_SENT_UNKNOWN;
    }
    *status = get_le(s);
    *out = get_le(r);
    return 0;
}

/* one pass over every core. 0 = every value read; 1 = this pass is not to be believed (why says it; try again);
   -1 = a file error (err says it; stop). raw / *nraw: the answers seen. *allecho = 1 when every core with a non-zero
   argument was refused: its own argument came back, or a word that is not a sign-extended 16-bit value (both mean the
   SMU did not answer this message; an echoed mask is never sign-extended either) */
static int one_pass(const char *root, const cs_family *f, const ct_core *c, int n, const int *ccd, const int *cin, int *val,
                    unsigned *raw, int *rawcore, int *nraw, int *allecho, char *why, size_t wn)
{
    int i, nonzero = 0, echoes = 0, bad = 0, zero_refused = 0;
    *nraw = 0;
    *allecho = 0;
    for (i = 0; i < n; i++) {
        unsigned arg = cs_core_arg(f, ccd[i], cin[i], c[i].index), r = 0, st = 0;
        if (cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, f->msg, arg, &r, &st, why, wn)) return -1;
        raw[*nraw] = r;
        rawcore[(*nraw)++] = c[i].index;
        if (st != 1) {
            snprintf(why, wn, "the SMU answered status 0x%02X for core %d (0xFC = busy; another program may have been using it)", st, c[i].index);
            return 1;
        }
        if (arg) nonzero++;
        if (arg && r == arg) {   /* ryzen_smu's "OK" for a refused command: the arguments come back as they were */
            if (!echoes++ && !bad) snprintf(why, wn, "the SMU did not answer the read for core %d (its argument came back unchanged)", c[i].index);
            continue;   /* go on: an echo from EVERY core means the SMU does not know the message */
        }
        if (!cs_sign_extended(r)) {   /* treated like an echo: not an answer to this message */
            if (arg) echoes++; else zero_refused++;   /* (a mask-0 core: the pass fails, but it says nothing about the set) */
            if (echoes + zero_refused + bad == 1) snprintf(why, wn, "core %d's answer 0x%08X is not a sign-extended 16-bit value", c[i].index, r);
            continue;
        }
        if (cs_decode(r, &val[i]) && !bad++ && !echoes) snprintf(why, wn, "core %d gave an impossible value (0x%08X)", c[i].index, r);
    }
    if (echoes && echoes == nonzero && !bad) *allecho = 1;
    return echoes || bad || zero_refused ? 1 : 0;
}

static int read_small(const char *path, char *b, size_t n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    ssize_t r;
    if (fd < 0) return -1;
    do r = read(fd, b, n - 1); while (r < 0 && errno == EINTR);
    close(fd);
    if (r < 0) return -1;
    b[r] = 0;
    return 0;
}

int cs_precheck(const char *root, cs_read *out)
{
    char dir[600], p[700], b[64];
    const cs_family *f;
    const char *nm;
    struct stat sb;
    long v;
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_UNREAD;
    if (root_refused(root, out->why, sizeof out->why)) {   /* fail closed: a test never reaches the real driver */
        out->state = COS_NOT_ASKED;
        return 0;
    }
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    if (stat(dir, &sb) || !S_ISDIR(sb.st_mode)) {
        out->state = COS_NO_DRIVER;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv)");
        return 0;
    }
    snprintf(p, sizeof p, "%s/codename", dir);
    if (read_small(p, b, sizeof b) || cs_parse_codename(b, &v)) {   /* strict (fix round 3), as cs_smu_send */
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver's codename file could not be read");
        return 0;
    }
    out->codename = (int)v;
    nm = cs_codename_name((int)v);
    snprintf(out->family, sizeof out->family, "%s", nm ? nm : "");
    f = cs_family_of((int)v);
    if (!f || !f->msg) {
        out->state = COS_NOT_YET;
        if (nm) snprintf(out->why, sizeof out->why, "%s: SRS knows no Curve Optimizer read for this CPU family", nm);
        else snprintf(out->why, sizeof out->why, "this CPU (ryzen_smu codename %ld) is not one SRS knows", v);
        return 0;
    }
    if (!f->verified) {
        out->state = COS_NOT_YET;
        snprintf(out->why, sizeof out->why, "%s (%s): its CO read (SMU message 0x%02X) is known from public sources, but SRS reads "
                 "only Zen 4 Raphael so far", f->name, f->zen, f->msg);
        return 0;
    }
    snprintf(p, sizeof p, "%s/rsmu_cmd", dir);
    if (stat(p, &sb)) {
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver has no rsmu_cmd file on this CPU");
        return 0;
    }
    return 1;
}

/* the one SMU lock of this process (4.0: read_mu renamed and exported, contract section 2): one SMU / SMN / PM-table
   access at a time; cs_smu_read holds it for the whole reading, as read_mu did */
static pthread_mutex_t smu_mu = PTHREAD_MUTEX_INITIALIZER;

void cs_smu_lock(void) { pthread_mutex_lock(&smu_mu); }
void cs_smu_unlock(void) { pthread_mutex_unlock(&smu_mu); }

int cs_smu_read(const char *root, cs_read *out)
{
    static ct_core c[CT_MAX_CORES];   /* under smu_mu */
    static int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], a[CT_MAX_CORES], b[CT_MAX_CORES];
    const cs_family *f;
    char why[240] = "";
    int n, i, t, ok = 0, rc, allecho = 1;
    if (!cs_precheck(root, out)) return -1;
    f = cs_family_of(out->codename);
    pthread_mutex_lock(&smu_mu);
    n = ct_cores_at(root, c, CT_MAX_CORES);
    if (n <= 0) {
        pthread_mutex_unlock(&smu_mu);
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the CPU's cores could not be read (/sys/devices/system/cpu)");
        return -1;
    }
    out->layout_ok = cs_layout(c, n, ccd, cin);
    if (out->layout_ok < 0 && f->arg == CS_ARG_CCD_CORE) {
        pthread_mutex_unlock(&smu_mu);
        out->layout_ok = 0;
        out->state = COS_NOT_YET;
        snprintf(out->why, sizeof out->why, "this CPU's layout (more than 8 cores sharing one L3 cache, or two cores on one "
                 "position) is not one SRS reads yet");
        return -1;
    }
    if (out->layout_ok < 0) out->layout_ok = 0;
    for (t = 1; t <= CS_TRIES && !ok; t++) {
        int echo_a = 0, echo_b = 0;
        if (t > 1) { struct timespec ts = { 0, 20 * 1000000L }; nanosleep(&ts, NULL); }   /* let another program's command end */
        out->tries = t;
        rc = one_pass(root, f, c, n, ccd, cin, a, out->raw, out->raw_core, &out->nraw, &echo_a, why, sizeof why);
        if (!rc) rc = one_pass(root, f, c, n, ccd, cin, b, out->raw, out->raw_core, &out->nraw, &echo_b, why, sizeof why);
        if (rc < 0) {
            pthread_mutex_unlock(&smu_mu);
            out->state = COS_FAILED;
            snprintf(out->why, sizeof out->why, "%s", why);
            return -1;
        }
        if (!echo_a) allecho = 0;   /* pass A not refused by every core (answered, or mixed): not "the SMU does not know it".
                                       (Pass B runs only after a fully answered pass A, so echo_b never keeps it) */
        if (rc) continue;
        if (memcmp(a, b, (size_t)n * sizeof a[0])) { snprintf(why, sizeof why, "two passes in a row gave different values"); continue; }
        ok = 1;
    }
    if (ok) {
        out->n = n;
        for (i = 0; i < n; i++) { out->core[i] = c[i].index; out->co[i] = a[i]; }
    }
    pthread_mutex_unlock(&smu_mu);
    if (ok) {
        out->state = COS_OK;
        if (!out->layout_ok)
            snprintf(out->why, sizeof out->why, "read, but the core numbering is not verified on this layout (more than one CCD, or "
                     "disabled or offline cores): SRS was checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD, every core enabled)");
        return 0;
    }
    if (allecho) {   /* every try refused by every core with the false OK: the SMU does not know this message here */
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the SMU did not answer this read message (0x%02X)", f->msg);
        return -1;
    }
    out->state = COS_UNRELIABLE;
    cs_busy_program(root, out->busy, sizeof out->busy);
    snprintf(out->why, sizeof out->why, "%d tries: %s", CS_TRIES, why);
    return -1;
}

/* ------------------------------------------------------------------ 4.0 (chain A Task 5): the one per-core CO set */
int cs_set_arg(const cs_family *f, int ccd, int core_in_ccd, int co, unsigned *arg)
{
    unsigned a;
    if (!f || !f->set_msg || f->arg != CS_ARG_CCD_CORE || co < CS_CO_MIN || co > CS_CO_MAX || ccd < 0 || ccd > 15 || core_in_ccd < 0 ||
        core_in_ccd > 7)   /* (fix round 4) a slot outside 0..7 is refused, never folded with % 8 */
        return -1;
    a = cs_core_arg(f, ccd, core_in_ccd, 0) | (unsigned)(uint16_t)(int16_t)co;   /* the CO's low 16 bits, two's complement */
    if (a & 0x0F0F0000u) return -1;   /* bits 27:24 and 19:16 must be 0 (V2) */
    *arg = a;
    return 0;
}

/* the model name of the first processor in ROOT/proc/cpuinfo. 0 = found */
static int model_name(const char *root, char *b, size_t n)
{
    char p[600], t[8192], *m, *e;
    snprintf(p, sizeof p, "%s/proc/cpuinfo", root);
    if (read_small(p, t, sizeof t) || !(m = strstr(t, "model name"))) return -1;
    if (!(m = strchr(m, ':'))) return -1;
    for (m++; *m == ' ' || *m == '\t'; m++) ;
    if ((e = strchr(m, '\n'))) *e = 0;
    if (!*m) return -1;
    snprintf(b, n, "%s", m);
    return 0;
}

/* the core count a model name gives ("AMD Ryzen 7 7800X3D 8-Core Processor" = 8): the number in front of "-Core". -1 =
   none there */
static int name_cores(const char *name)
{
    const char *p = strstr(name, "-Core"), *q;
    int v = 0;
    if (!p) return -1;
    for (q = p; q > name && q[-1] >= '0' && q[-1] <= '9'; q--) ;
    if (q == p || p - q > 3 || (q > name && q[-1] != ' ')) return -1;
    for (; q < p; q++) v = v * 10 + (*q - '0');
    return v;
}

/* everything cs_write_gate checks but the reading (no SMU command at all): 1 = writes allowed; 0 = no (why). The cores
   (and each one's CCD and slot) are left in c / ccd / cin, *n = their number */
static int gate_static(const char *root, const cs_family *f, ct_core *c, int *n, int *ccd, int *cin, char *why, size_t wn)
{
    char name[200];
    int lay;
    if (!f || !f->set_msg || !f->write_ok) {
        if (f) snprintf(why, wn, "%s (%s): read-only - SRS writes CO only on Zen 4 Raphael so far", f->name, f->zen);   /* (as precheck_why) */
        else snprintf(why, wn, "this CPU is not one SRS writes CO on (read-only)");
        return 0;
    }
    if (model_name(root, name, sizeof name)) {   /* fail closed: no model name, no way to rule out Dragon Range */
        snprintf(why, wn, "the CPU's model name could not be read (/proc/cpuinfo), so a Dragon Range laptop cannot be ruled out; read only");
        return 0;
    }
    /* Q8 interim: ryzen_smu reports every family 19h model 61h as Raphael, laptops too; their names carry "HX" (UXTU
       Family.cs; the CPUID package-type test of ZenStates-Core Cpu.cs is not used yet) */
    if (strstr(name, "HX")) {
        snprintf(why, wn, "a Ryzen 7045HX laptop (Dragon Range) reports as Raphael; SRS writes CO only on desktop Raphael so far");
        return 0;
    }
    if ((*n = ct_cores_at(root, c, CT_MAX_CORES)) <= 0) {
        snprintf(why, wn, "the CPU's cores could not be read (/sys/devices/system/cpu); read only");
        return 0;
    }
    if ((lay = cs_layout(c, *n, ccd, cin)) != 1) {
        snprintf(why, wn, "the core numbering is not verified on this layout (more than one CCD, or disabled or offline cores): SRS "
                 "writes CO only on one CCD with core ids 0 to 7; read only");
        return 0;
    }
    if (*n != 8) {   /* V1: only with all 8 slots present is a core's slot in the mask proven to be its core_id */
        snprintf(why, wn, "fewer than 8 cores in its CCD: which core slot is which is not verified; read only");
        return 0;
    }
    /* (fix round 4; task-5-review.md "a two-CCD part with one CCD disabled in the BIOS") 8 cores with core ids 0 to 7 on
       one L3 can still be the SECOND CCD of a two-CCD part whose first is disabled: cs_layout numbers the CCDs in order,
       so it would call that CCD 0. Two signs, both needed, fail closed: the one CCD's L3 cache id is 0 (the kernel's id
       of the first CCD), and the CPU's name gives the same core count as is there ("8-Core") */
    if (c[0].l3 != 0) {
        snprintf(why, wn, "its one CCD's L3 cache has id %d, not 0: another CCD may be disabled in the BIOS, so which CCD these cores "
                 "are on is not verified; read only", c[0].l3);
        return 0;
    }
    if ((lay = name_cores(name)) != *n) {
        if (lay < 0) snprintf(why, wn, "the CPU's name does not give its core count, so a disabled CCD cannot be ruled out; read only");
        else snprintf(why, wn, "the CPU's name names %d cores but %d are there: a CCD or cores may be disabled in the BIOS, so which "
                      "CCD these cores are on is not verified; read only", lay, *n);
        return 0;
    }
    return 1;
}

/* why a CPU whose precheck failed may not be written: a known read-only family says "read-only", else the precheck's why */
static void precheck_why(const cs_read *pre, char *why, size_t n)
{
    const cs_family *f = pre->codename >= 0 ? cs_family_of(pre->codename) : NULL;
    if (f && !f->write_ok) snprintf(why, n, "%s (%s): read-only - SRS writes CO only on Zen 4 Raphael so far", f->name, f->zen);
    else snprintf(why, n, "%s", pre->why[0] ? pre->why : "the CO cannot be read or written on this CPU");
}

int cs_write_gate_r(const char *root, cs_read *start, int *reason, char *why, size_t n)
{
    ct_core *c;
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], nc = 0;
    why[0] = 0;
    *reason = CS_WG_READ_ONLY;
    if (!cs_precheck(root, start)) { precheck_why(start, why, n); return 0; }
    if (!(c = calloc(CT_MAX_CORES, sizeof *c))) { snprintf(why, n, "out of memory"); return 0; }
    if (!gate_static(root, cs_family_of(start->codename), c, &nc, ccd, cin, why, n)) { free(c); return 0; }
    free(c);
    if (cs_smu_read(root, start) || start->state != COS_OK) {
        char w[240];
        snprintf(w, sizeof w, "%s", start->why);
        snprintf(why, n, "the CO could not be read: %s", w[0] ? w : cs_short(start->state));
        *reason = CS_WG_UNREADABLE;
        return 0;
    }
    *reason = CS_WG_OK;
    return 1;
}

int cs_write_gate(const char *root, cs_read *start, char *why, size_t n)
{
    int reason;
    return cs_write_gate_r(root, start, &reason, why, n);
}

int cs_write_static(const char *root, char *why, size_t n)
{
    cs_read *pre = malloc(sizeof *pre);
    ct_core *c;
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], nc = 0, ok = 0;
    why[0] = 0;
    if (!pre) { snprintf(why, n, "out of memory"); return 0; }
    if (!cs_precheck(root, pre)) precheck_why(pre, why, n);   /* (sends nothing: the driver's folder and its codename file) */
    else if (!(c = calloc(CT_MAX_CORES, sizeof *c))) snprintf(why, n, "out of memory");
    else {
        ok = gate_static(root, cs_family_of(pre->codename), c, &nc, ccd, cin, why, n);
        free(c);
    }
    if (ok) why[0] = 0;
    free(pre);
    return ok;
}

int cs_smu_set(const char *root, int core, int co, char *why, size_t n)
{
    cs_read pre;
    const cs_family *f;
    ct_core *c;
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], nc = 0, i, rc;
    unsigned arg = 0, out = 0, st = 0;
    why[0] = 0;
    if (!cs_precheck(root, &pre)) { precheck_why(&pre, why, n); return -1; }
    f = cs_family_of(pre.codename);
    if (!(c = calloc(CT_MAX_CORES, sizeof *c))) { snprintf(why, n, "out of memory"); return -1; }
    if (!gate_static(root, f, c, &nc, ccd, cin, why, n)) { free(c); return -1; }   /* the write gate again, by itself */
    for (i = 0; i < nc && c[i].index != core; i++) ;
    if (i == nc) { free(c); snprintf(why, n, "core %d is not one of this CPU's %d cores", core, nc); return -1; }
    if (co > 0 || cs_set_arg(f, ccd[i], cin[i], co, &arg)) {   /* a set is CS_CO_MIN..0, as the central rule (cs_ops) */
        free(c);
        snprintf(why, n, "CO %d for core %d cannot be sent (a set takes %d..0)", co, core, CS_CO_MIN);
        return -1;
    }
    free(c);
    pthread_mutex_lock(&smu_mu);
    rc = cs_smu_send(root, cs_co_msgs, cs_co_nmsgs, f->set_msg, arg, &out, &st, why, n);
    pthread_mutex_unlock(&smu_mu);
    if (rc) return rc;   /* CS_NOT_SENT, or CS_SENT_UNKNOWN: read back */
    if (st != 1) {   /* the SMU answered, but a refusal or a late answer may still have changed something: read back */
        snprintf(why, n, "the SMU answered status 0x%02X to the set for core %d (0xFC = busy; another program may have been using it)", st, core);
        return CS_SENT_UNKNOWN;
    }
    return 0;   /* status OK: NOT proof - the caller reads every core back */
}

int cs_vec_diff(const cs_read *got, const int *want_core, const int *want_co, int n, int *diff, int *unconfirmed)
{
    int k, cnt = 0, v;
    *unconfirmed = 0;
    for (k = 0; k < n; k++) {
        if (!cs_co_of(got, want_core[k], &v)) { diff[cnt++] = want_core[k]; continue; }   /* not read: never a match */
        if (want_core[k] == 0 && want_co[k] == 0 && v == 0) { *unconfirmed = 1; continue; }   /* V3: an echo of mask 0 reads the same */
        if (v != want_co[k]) diff[cnt++] = want_core[k];
    }
    return cnt;
}

/* (4.0, Task 7) the other SMU tools whose lock file SRS takes as cooperation: ZenSMU flocks /run/lock/zensmu.lock around each
   command (Task 2), linux-ryzen-undervolt flocks /var/run/ruv.lock (owner-approved, 2026-12-06). Both are opened read-only
   and never created */
const cs_tool_lock_def cs_tool_locks[] = {
    { "ZenSMU", "/run/lock/zensmu.lock", "ZenSMU is sending SMU commands" },
    { "linux-ryzen-undervolt", "/var/run/ruv.lock", "linux-ryzen-undervolt is sending SMU commands" },
};
const size_t cs_tool_nlocks = sizeof cs_tool_locks / sizeof cs_tool_locks[0];

int cs_tool_lock(const char *root, size_t which, int wait_ms, long owner, int *fd, char *why, size_t n)
{
    char p[600];
    struct stat st;
    int f, waited = 0;
    *fd = -1;
    why[0] = 0;
    if (which >= cs_tool_nlocks) { snprintf(why, n, "no such SMU tool lock"); return -1; }
    if (root_refused(root, why, n)) return -1;
    snprintf(p, sizeof p, "%s%s", root, cs_tool_locks[which].path);
    /* (fix round 1, I1) read-only, never created, never blocking (a FIFO there would block a plain open), never followed: only a
       plain file owned by root (owner) is that tool's lock. Anything else - a FIFO, a socket, a folder, a link, another owner, an
       open error but "not there" - is not taken as a lock (1, why says it): it can neither hang nor hold back a write */
    if ((f = open(p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC | O_NOCTTY)) < 0) {
        if (errno == ENOENT) return 0;   /* no lock file: that tool has sent no command since boot */
        snprintf(why, n, "%s cannot be opened (%s): not taken as a lock (%s's lock is a plain file owned by root)", p, strerror(errno), cs_tool_locks[which].name);
        return 1;
    }
    if (fstat(f, &st) || !S_ISREG(st.st_mode) || (long)st.st_uid != owner) {
        snprintf(why, n, "%s is not a plain file owned by root: not taken as a lock (%s's lock is one)", p, cs_tool_locks[which].name);
        close(f);
        return 1;
    }
    for (;;) {   /* never a blocking flock: a bounded poll */
        if (!flock(f, LOCK_EX | LOCK_NB)) { *fd = f; return 0; }
        if (errno != EWOULDBLOCK && errno != EINTR) {
            snprintf(why, n, "%s cannot be locked (%s): not taken as a lock", p, strerror(errno));
            close(f);
            return 1;
        }
        if (waited >= wait_ms) break;
        { struct timespec ts = { 0, 10 * 1000000L }; nanosleep(&ts, NULL); }
        waited += 10;
    }
    close(f);
    snprintf(why, n, "%s's lock (%s) is held by another program (%s); nothing was sent", cs_tool_locks[which].name, cs_tool_locks[which].path,
             cs_tool_locks[which].doing);
    return -1;
}

static long long holder_ms(void)   /* CLOCK_MONOTONIC in ms: the holder check's deadline */
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* (fix round 2) the REAL uid in ROOT/proc/PID/status ("Uid:\treal\teffective\tsaved\tfs"; a user who runs a setuid program
   keeps their real uid, so they cannot make a lock look root-held): 0 = read, -1 = not (no such process, not readable, not by
   end_ms) */
static int pid_ruid(const char *root, long pid, long *uid, long long end_ms)
{
    char p[600], *t, *u;
    size_t len;
    long r;
    int rc = -1;
    snprintf(p, sizeof p, "%s/proc/%ld/status", root, pid);
    if (read_whole(p, &t, &len, 64u << 10, end_ms)) return -1;
    if ((u = strstr(t, "\nUid:")) && sscanf(u + 5, "%ld", &r) == 1 && r >= 0) { *uid = r; rc = 0; }
    free(t);
    return rc;
}

/* (fix round 2) a /proc file read to its end: /proc/locks is a seq_file, and one read() gives only its first page or so. Read
   until read() returns 0; a read error, a file larger than max, or text that does not end with a newline (cut short) is -1.
   (4.0 Task 8) Bounded in time too: opened without blocking, and each read waits (poll) only until end_ms (CLOCK_MONOTONIC ms);
   a file whose end has not come by then (a stalled writer) is -1 - "not known". *buf (malloc'd, NUL-terminated, at most max
   bytes) and *len on 0. The test build also takes a FIFO there (short reads, or a stall, served by the test) */
static int read_whole(const char *path, char **buf, size_t *len, size_t max, long long end_ms)
{
    struct stat st;
    size_t cap = 8192, n = 0;
    char *b, *nb;
    ssize_t r;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY | O_NONBLOCK);
    *buf = NULL;
    *len = 0;
    if (fd < 0) return -1;
    if (fstat(fd, &st) || !(S_ISREG(st.st_mode) || (testing() && S_ISFIFO(st.st_mode)))) { close(fd); return -1; }
    if (cap > max) cap = max;
    if (!(b = malloc(cap))) { close(fd); return -1; }
    for (;;) {
        struct pollfd pf = { fd, POLLIN, 0 };
        long long left = end_ms - holder_ms();
        int pr;
        if (n + 1 >= cap) {
            if (cap >= max) { free(b); close(fd); return -1; }   /* larger than any file SRS believes: not known */
            cap = cap * 2 > max ? max : cap * 2;
            if (!(nb = realloc(b, cap))) { free(b); close(fd); return -1; }
            b = nb;
        }
        if (left <= 0) { free(b); close(fd); return -1; }   /* out of time: not known */
        if ((pr = poll(&pf, 1, left > 1000 ? 1000 : (int)left)) < 0 && errno == EINTR) continue;
        if (pr < 0) { free(b); close(fd); return -1; }
        if (!pr) continue;   /* (the deadline is checked above) */
        r = read(fd, b + n, cap - 1 - n);
        if (r < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (r < 0) { free(b); close(fd); return -1; }
        if (!r) break;
        n += (size_t)r;
    }
    close(fd);
    b[n] = 0;
    if ((n && b[n - 1] != '\n') || memchr(b, 0, n)) { free(b); return -1; }   /* cut short (or not text): not known */
    *buf = b;
    *len = n;
    return 0;
}

int cs_tool_lock_holder(const char *root, size_t which, long owner, long *uid)
{
    char p[600], *t;
    struct stat st;
    unsigned maj, mnr;
    unsigned long long ino;
    size_t len;
    long long end = holder_ms() + CS_HOLDER_MS;   /* (4.0 Task 8) every read of this check together */
    int pass, matched = 0, rootseen = 0, unknown = 0, others = 0;
    *uid = -1;
    if (which >= cs_tool_nlocks || !root || (testing() && (root[0] != '/' || !root[1]))) return -1;
    snprintf(p, sizeof p, "%s%s", root, cs_tool_locks[which].path);
    if (lstat(p, &st)) return -1;
    snprintf(p, sizeof p, "%s/proc/locks", root);
    /* CS_LOCKS_MAX (4 MB): far beyond any desktop; a larger file is "not known" (the lock counts) */
    if (read_whole(p, &t, &len, CS_LOCKS_MAX, end)) return -1;
    /* "1: FLOCK  ADVISORY  WRITE PID MAJ:MIN:INODE 0 EOF" (fs/locks.c lock_get_status, major and minor in hex); "N: -> ..." is a
       waiter, not a holder. Pass 0 matches dev:inode exactly. Pass 1 (only when nothing matched) the inode alone: a holder found
       that way is never taken as identified - it can only make the lock count (root) or stay unknown. (4.0 Task 8) Each line is
       copied to a small buffer in turn: the file itself is never copied */
    for (pass = 0; pass < 2 && !matched; pass++) {
        const char *q = t, *e = t + len;
        while (q < e) {
            const char *nl = memchr(q, '\n', (size_t)(e - q));
            size_t ll = nl ? (size_t)(nl - q) : (size_t)(e - q);
            char line[256], kind[16], dev[64];
            long pid, u;
            if (ll >= sizeof line) { unknown = 1; q += ll + 1; continue; }   /* no lock line is that long: doubt - the lock counts */
            memcpy(line, q, ll);
            line[ll] = 0;
            q += ll + 1;
            if (strstr(line, "->")) continue;
            if (sscanf(line, "%*[^:]: %15s %*s %*s %ld %63s", kind, &pid, dev) != 3 || strcmp(kind, "FLOCK")) continue;
            if (sscanf(dev, "%x:%x:%llu", &maj, &mnr, &ino) != 3 || ino != (unsigned long long)st.st_ino) continue;
            if (!pass && (maj != major(st.st_dev) || mnr != minor(st.st_dev))) continue;
            matched = 1;
            if (pid <= 0 || pid_ruid(root, pid, &u, end)) { unknown = 1; continue; }   /* a dead pid (its child may hold it), or out of time: unknown */
            if (u == owner) rootseen = 1;
            else if (pass) unknown = 1;   /* (found by the inode alone: never "identified") */
            else { others = 1; *uid = u; }
        }
    }
    free(t);
    if (rootseen) { *uid = owner; return 2; }
    if (!matched || unknown || !others) return 0;   /* fail closed: not positively identified */
    return 1;
}

int cs_zensmu_lock(const char *root, int wait_ms, int *fd, char *why, size_t n)
{
    /* (cs_tool_locks[0] is ZenSMU's; the same sentence as before. In test mode the test's own user stands in for root) */
    int r = cs_tool_lock(root, 0, wait_ms, testing() ? (long)geteuid() : 0, fd, why, n);
    if (r == 1) { why[0] = 0; return 0; }   /* not a lock: go on, as without one */
    return r;
}

void cs_tool_unlock(int fd)
{
    cs_zensmu_unlock(fd);
}

void cs_zensmu_unlock(int fd)
{
    if (fd < 0) return;
    flock(fd, LOCK_UN);
    close(fd);
}

/* programs known to send SMU commands through ryzen_smu (or their own driver), by a word of their command line */
void cs_busy_program(const char *root, char *b, size_t n)
{
    static const struct { const char *word, *name; } known[] = {
        { "zentune", "ZenTune" }, { "zensmu", "ZenSMU" }, { "ryzen_monitor", "ryzen_monitor" }, { "ryzenadj", "RyzenAdj" },
        { "zenstates", "ZenStates" }, { "ryzen-stabilizator", "Ryzen Stabilizator" },   /* not a plain "ryzen_smu" (dkms, cat) */
    };
    char p[600], cl[2048];
    DIR *d;
    struct dirent *e;
    unsigned seen = 0;
    size_t k;
    pid_t me = getpid();
    b[0] = 0;
    if (!root) return;
    snprintf(p, sizeof p, "%s/proc", root);
    if (!(d = opendir(p))) return;
    while ((e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        ssize_t r;
        int fd;
        if (*end || pid <= 0 || pid == (long)me) continue;
        snprintf(p, sizeof p, "%s/proc/%ld/cmdline", root, pid);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) continue;
        r = read(fd, cl, sizeof cl - 1);
        close(fd);
        if (r <= 0) continue;
        cl[r] = 0;
        for (k = 0; k < (size_t)r; k++) cl[k] = cl[k] ? (char)tolower((unsigned char)cl[k]) : ' ';
        for (k = 0; k < sizeof known / sizeof known[0]; k++)
            if (!(seen & (1u << k)) && strstr(cl, known[k].word)) {
                seen |= 1u << k;
                if (strlen(b) + strlen(known[k].name) + 3 < n) snprintf(b + strlen(b), n - strlen(b), "%s%s", b[0] ? ", " : "", known[k].name);
            }
    }
    closedir(d);
}

/* ------------------------------------------------------------------ the answer and the text */
static const char *const words[] = { "unread", "ok", "no-driver", "no-service", "not-yet", "unreliable", "failed", "not-asked" };

const char *cs_state_word(int state)
{
    return state >= 0 && state < (int)(sizeof words / sizeof words[0]) ? words[state] : "failed";
}

static void j_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { fputc('\\', f); fputc(ch, f); }
        else if (ch < 0x20 || ch == 0x7f) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

char *cs_json(const cs_read *r)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    int i;
    if (!f) return NULL;
    fprintf(f, "{\"state\":");
    j_str(f, cs_state_word(r->state));
    if (r->codename >= 0) fprintf(f, ",\"codename\":%d", r->codename); else fprintf(f, ",\"codename\":null");
    fprintf(f, ",\"family\":");
    if (r->family[0]) j_str(f, r->family); else fprintf(f, "null");
    fprintf(f, ",\"layout_verified\":%s,\"tries\":%d,\"busy\":", r->layout_ok ? "true" : "false", r->tries);
    if (r->busy[0]) j_str(f, r->busy); else fprintf(f, "null");
    fprintf(f, ",\"why\":");
    j_str(f, r->why);
    fprintf(f, ",\"cores\":[");
    for (i = 0; r->state == COS_OK && i < r->n; i++) fprintf(f, "%s{\"core\":%d,\"co\":%d}", i ? "," : "", r->core[i], r->co[i]);
    fprintf(f, "],\"raw\":[");   /* the answers of the last pass, as 32-bit words (shown for checks; e.g. 0xFFFFFFE7 = -25) */
    for (i = 0; i < r->nraw && i < CT_MAX_CORES; i++) fprintf(f, "%s{\"core\":%d,\"word\":\"0x%08X\"}", i ? "," : "", r->raw_core[i], r->raw[i]);
    fprintf(f, "]}");
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

int cs_from_json(const char *obj, cs_read *out)
{
    char w[32];
    const char *cores;
    int i, v, s = -1;
    size_t k;
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_FAILED;
    if (!obj || !tj_text(tj_key(obj, "state"), w, sizeof w)) goto bad;
    for (k = 0; k < sizeof words / sizeof words[0]; k++) if (!strcmp(words[k], w)) s = (int)k;
    if (s < 0 || s == COS_UNREAD) goto bad;
    if (tj_num(tj_key(obj, "codename"), &v) && v >= 0 && v <= 1000) out->codename = v;
    tj_text(tj_key(obj, "family"), out->family, sizeof out->family);
    out->layout_ok = tj_true(tj_key(obj, "layout_verified"));
    if (tj_num(tj_key(obj, "tries"), &v) && v >= 0 && v <= CS_TRIES) out->tries = v;
    tj_text(tj_key(obj, "busy"), out->busy, sizeof out->busy);
    tj_text(tj_key(obj, "why"), out->why, sizeof out->why);
    cores = tj_key(obj, "cores");
    for (i = 0; s == COS_OK && i < CT_MAX_CORES; i++) {
        const char *c = tj_at(cores, i);
        int core, co;
        if (!c) break;
        if (!tj_num(tj_key(c, "core"), &core) || !tj_num(tj_key(c, "co"), &co) || core < 0 || core >= CT_MAX_CORES ||
            co < CS_CO_MIN || co > CS_CO_MAX) goto bad;
        out->core[i] = core;
        out->co[i] = co;
    }
    out->n = s == COS_OK ? i : 0;
    if (s == COS_OK && !out->n) goto bad;
    {   /* the raw words (shown, not judged); an older service has none */
        const char *raw = tj_key(obj, "raw");
        for (i = 0; i < CT_MAX_CORES; i++) {
            const char *x = tj_at(raw, i);
            char wd[16], *e;
            int core;
            unsigned long u;
            if (!x || !tj_num(tj_key(x, "core"), &core) || !tj_text(tj_key(x, "word"), wd, sizeof wd)) break;
            u = strtoul(wd, &e, 16);
            if (*e || core < 0 || u > 0xFFFFFFFFul) break;
            out->raw_core[i] = core;
            out->raw[i] = (unsigned)u;
        }
        out->nraw = i;
    }
    out->state = s;
    return 0;
bad:
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_FAILED;
    snprintf(out->why, sizeof out->why, "SRS's GPU service gave an answer SRS does not understand");
    return -1;
}

const char *cs_short(int state)
{
    switch (state) {
    case COS_UNREAD: return "reading...";
    case COS_NO_DRIVER: return "needs the ryzen_smu driver";
    case COS_NO_SERVICE: return "needs the SRS GPU service";
    case COS_NOT_YET: return "not read on this CPU yet";
    case COS_UNRELIABLE: return "could not be read reliably";
    default: return "not read";
    }
}

static void co_str(int v, char *b, size_t n) { snprintf(b, n, v > 0 ? "+%d" : "%d", v); }

void cs_line(const cs_read *r, char *b, size_t n)
{
    switch (r->state) {
    case COS_OK: {
        int i, lo = r->co[0], hi = r->co[0];
        char x[16], y[16];
        for (i = 1; i < r->n; i++) { if (r->co[i] < lo) lo = r->co[i]; if (r->co[i] > hi) hi = r->co[i]; }
        co_str(lo, x, sizeof x);
        co_str(hi, y, sizeof y);
        if (lo == hi) snprintf(b, n, "CO (read from the CPU): all-core %s", x);
        else snprintf(b, n, "CO (read from the CPU): per core, %s to %s", x, y);
        if (!r->layout_ok) snprintf(b + strlen(b), n - strlen(b), " - core numbering not verified on this CPU's layout");
        if (r->busy[0]) snprintf(b + strlen(b), n - strlen(b), " - read while %s runs (it shares the SMU buffer; two passes agreed)", r->busy);
        break;
    }
    case COS_UNREAD: snprintf(b, n, "CO: reading..."); break;
    case COS_NO_DRIVER: snprintf(b, n, "CO: needs the ryzen_smu driver"); break;
    case COS_NO_SERVICE: snprintf(b, n, "CO: needs the SRS GPU service (Setup on the SRS Burner page)"); break;
    case COS_NOT_YET: snprintf(b, n, "CO: not read on this CPU yet"); break;
    case COS_UNRELIABLE:
        if (r->busy[0]) snprintf(b, n, "CO: could not be read reliably (another SMU program is busy: %s)", r->busy);
        else snprintf(b, n, "CO: could not be read reliably (another SMU program may be busy)");
        break;
    default: snprintf(b, n, "CO: not read - %s", r->why[0] ? r->why : "unknown error"); break;
    }
}

void cs_raw_text(const cs_read *r, char *b, size_t n)
{
    int i;
    b[0] = 0;
    for (i = 0; r && i < r->nraw && i < CT_MAX_CORES && strlen(b) + 24 < n; i++)
        snprintf(b + strlen(b), n - strlen(b), "%score %d 0x%08X", i ? ", " : "", r->raw_core[i], r->raw[i]);
}

int cs_co_of(const cs_read *r, int core, int *co)
{
    int i;
    for (i = 0; r && r->state == COS_OK && i < r->n; i++)
        if (r->core[i] == core) { *co = r->co[i]; return 1; }
    return 0;
}

/* ==== chain D: PBO limit messages (4.0 CPU writes, Task 3) - appended at the end; no line of A's above is changed ====
 *
 * Which limit sets exist: Zen 4 Raphael (ryzen_smu codename 20), RSMU only, four messages - PPT 0x56 (mW), TDC 0x57 (mA),
 * EDC 0x58 (mA), Tctl 0x59 (plain degrees C). No SMU "get" message, no MP1, no HSMP. D writes no second SMU writer: every
 * set goes through A's one send function (cs_smu_send) with D's table below, under A's central list (cs_ops, the last four
 * rows) and A's never-list, as a write gated by cs_lim_gate (the same layout gate as the CO set: one CCD, 8 cores).
 *
 * Sources (facts only, no code copied; credited in CREDITS.md): the IDs and names: ZenStates-Core (irusanov, GPL-3.0)
 * Hardware/Smu/Settings/Zen4Settings.cs:16-20 at 869b7e8 ("// DPTC interface", class comment "Ryzen 7000 (Raphael)"; the
 * PPT message was named SetPPTLimit until 4819c50, 2022-09-29, SMU.cs:397-398); the x1000 of W and A:
 * Hardware/Smu/Commands/SetSmuLimit.cs:11-12; Tctl in plain degrees: SetTctlMax.cs:10-13 (x1000 only on Bristol Ridge); the
 * units (mW, mA, degrees C): RyzenAdj (FlyGoat, LGPL-3.0) main.c:216-225 at 44438e1 and zenthusiast chips/raphael.h:150-154.
 * Research note: research-D-limits-pstate.md A.1 - A.10. UNCONFIRMED: only the ZenStates-Core lineage names these on RSMU (the
 * independent tools use MP1, which SRS never writes); the owner chose to build all four anyway, so a read-back of the PM-table
 * limit fields must prove every set, and a mismatch means stop and restore.
 *
 * THE STATUS OF A SET PROVES NOTHING (the driver answers OK for a refusal and a timeout alike): srs-burnerd reads all four
 * limits back from the PM table (0x540104 floats 2, 8, 61, 10) after every set. Ranges: PPT / TDC / EDC 10 W / 10 A up to
 * 1000 W / 1000 A (a "Motherboard" BIOS starts at 1000 A and the return must be able to write that back; integrator ruling
 * IR-17); Tctl 30..115 C. The lower bounds keep a 0 out (ZenStates-Core issue #14: a PPT of 0 restarted the PC). The caller
 * takes the tool locks (cs_tool_lock) before cs_smu_lim_set and holds them over the read-back, as for the CO set. */
/* the unit is chosen by name, never by its first letter: mW and mA are thousandths (x 1000); C is plain; anything else is refused */
int cs_lim_milli(const cs_msg_row *r)
{
    if (!r || !r->unit) return -1;
    if (!strcmp(r->unit, "mW") || !strcmp(r->unit, "mA")) return 1;
    if (!strcmp(r->unit, "C")) return 0;
    return -1;
}

/* CS_LIM_* is mapped to the message by position: CS_W_SET_PPT + which */
_Static_assert(CS_W_SET_PPT == CS_W_SET_CO + 1 && CS_W_SET_TDC - CS_W_SET_PPT == CS_LIM_TDC && CS_W_SET_EDC - CS_W_SET_PPT == CS_LIM_EDC &&
               CS_W_SET_TCTL - CS_W_SET_PPT == CS_LIM_TCTL && CS_LIM_PPT == 0 && CS_LIM_N == 4, "CS_LIM_* and CS_W_SET_* must stay in step");

static int lim_arg_ok(const void *row, unsigned arg0, char *why, size_t n)
{
    const cs_msg_row *r = row;
    int milli = cs_lim_milli(r);
    if (milli < 0) { snprintf(why, n, "message 0x%02X has an unknown unit: not sent", r->opcode); return 0; }
    if (milli && arg0 % 1000u) {   /* mW / mA: whole watts and amps only */
        snprintf(why, n, "argument 0x%08X for message 0x%02X is not a whole number of %s thousands (a limit is whole W / A)", arg0, r->opcode, r->unit);
        return 0;
    }
    if (arg0 > (unsigned)INT_MAX || (int)arg0 < r->lo || (int)arg0 > r->hi) {   /* every other bit 0 follows: the range is far below 2^31 */
        snprintf(why, n, "argument 0x%08X for message 0x%02X is outside %d..%d %s", arg0, r->opcode, r->lo, r->hi, r->unit);
        return 0;
    }
    return 1;
}

const cs_msg_row cs_lim_msgs[] = {
    { 20, CS_W_SET_PPT, CS_MSG_SET_PPT, "mW", 10000, 1000000,
      "ZenStates-Core Zen4Settings.cs:16@869b7e8 SetFastLimit (PPT; SetPPTLimit SMU.cs:397@4819c50), SetSmuLimit.cs:11 x1000; units RyzenAdj main.c:216@44438e1",
      lim_arg_ok, NULL },
    { 20, CS_W_SET_TDC, CS_MSG_SET_TDC, "mA", 10000, 1000000,
      "ZenStates-Core Zen4Settings.cs:19@869b7e8 SetTDCVDDLimit, SetSmuLimit.cs:11 x1000; units RyzenAdj main.c:221@44438e1", lim_arg_ok, NULL },
    { 20, CS_W_SET_EDC, CS_MSG_SET_EDC, "mA", 10000, 1000000,
      "ZenStates-Core Zen4Settings.cs:20@869b7e8 SetEDCVDDLimit, SetSmuLimit.cs:11 x1000; units RyzenAdj main.c:225@44438e1", lim_arg_ok, NULL },
    { 20, CS_W_SET_TCTL, CS_MSG_SET_TCTL, "C", 30, 115,
      "ZenStates-Core Zen4Settings.cs:18@869b7e8 SetTctlMax, SetTctlMax.cs:10-13 plain degrees; units RyzenAdj main.c:220@44438e1", lim_arg_ok, NULL },
};
const size_t cs_lim_nmsgs = sizeof cs_lim_msgs / sizeof cs_lim_msgs[0];

/* the row for (codename, CS_LIM_*) that BOTH the table and the central list have: NULL = not changeable */
static const cs_msg_row *lim_row(int codename, int which)
{
    size_t i;
    if (which < 0 || which >= CS_LIM_N) return NULL;
    for (i = 0; i < cs_lim_nmsgs; i++)
        if (cs_lim_msgs[i].codename == codename && cs_lim_msgs[i].which == CS_W_SET_PPT + which)
            return cs_op_find(codename, cs_lim_msgs[i].opcode) ? &cs_lim_msgs[i] : NULL;
    return NULL;
}

int cs_lim_ok(int codename, int which) { return lim_row(codename, which) != NULL; }

int cs_lim_arg(int codename, int which, int value, unsigned *arg)
{
    const cs_msg_row *r = lim_row(codename, which);
    long long a;
    if (!r || !arg) return -1;
    if (cs_lim_milli(r) < 0) return -1;
    a = cs_lim_milli(r) ? (long long)value * 1000 : (long long)value;
    if (a < r->lo || a > r->hi) return -1;
    *arg = (unsigned)a;
    return 0;
}

int cs_lim_match(double got, int want)
{
    double d = got - (double)want;
    if (d < 0) d = -d;
    return d <= 0.5;   /* false for NaN and infinity */
}

/* the limit write gate (CS_G_LIM): codename 20 and one of D's four opcodes, and the same CPU layout the CO set was tested on
   (one CCD with all 8 cores, desktop Raphael): anything else is refused with nothing written */
int cs_lim_gate(const char *root, int codename, unsigned opcode, unsigned arg0, char *why, size_t n)
{
    int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], nc = 0, ok;
    ct_core *c;
    (void)arg0;   /* its range is the central rule's and the row's, already checked */
    if (codename != 20 || (opcode != CS_MSG_SET_PPT && opcode != CS_MSG_SET_TDC && opcode != CS_MSG_SET_EDC && opcode != CS_MSG_SET_TCTL)) {
        snprintf(why, n, "SMU message 0x%02X is not a limit message of this CPU (codename %d): not sent", opcode, codename);
        return 0;
    }
    if (!(c = calloc(CT_MAX_CORES, sizeof *c))) { snprintf(why, n, "out of memory"); return 0; }
    ok = gate_static(root, cs_family_of(codename), c, &nc, ccd, cin, why, n);
    free(c);
    return ok;
}

int cs_smu_lim_set(const char *root, int which, int value, char *why, size_t n)
{
    cs_read pre;
    const cs_msg_row *row;
    unsigned arg = 0, out = 0, st = 0;
    int rc;
    why[0] = 0;
    if (!cs_precheck(root, &pre)) { precheck_why(&pre, why, n); return CS_NOT_SENT; }
    if (!(row = lim_row(pre.codename, which))) {
        snprintf(why, n, "no confirmed limit message for limit %d on this CPU (codename %d): not changeable", which, pre.codename);
        return CS_NOT_SENT;
    }
    if (cs_lim_arg(pre.codename, which, value, &arg)) {
        snprintf(why, n, "%d is outside this limit's range (%d..%d %s)", value, row->lo, row->hi, row->unit);
        return CS_NOT_SENT;
    }
    cs_smu_lock();
    rc = cs_smu_send(root, cs_lim_msgs, cs_lim_nmsgs, row->opcode, arg, &out, &st, why, n);
    cs_smu_unlock();
    if (rc) return rc;   /* CS_NOT_SENT, or CS_SENT_UNKNOWN: read back */
    if (st != 1) {   /* the SMU answered, but a refusal or a late answer may still have changed something: read back */
        snprintf(why, n, "the SMU answered status 0x%02X to the limit set (0xFC = busy; another program may have been using it)", st);
        return CS_SENT_UNKNOWN;
    }
    return 0;   /* status OK: NOT proof - the caller reads the four limits back from the PM table */
}
