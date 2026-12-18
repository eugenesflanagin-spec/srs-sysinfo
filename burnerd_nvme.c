/* burnerd_nvme.c - srs-burnerd's NVMe power-state read (SRS 4.2.2). See burnerd_nvme.h. READ ONLY.
 *
 * Every command to a drive goes through bn_admin(): it refuses any opcode but 0x06 (Identify) and 0x0A (Get Features) - and, of
 * those two, anything but Identify Controller (CNS 1) and Get Features FID 0x02 - before the ioctl is made. The device file is
 * opened O_RDONLY. What the kernel then allows (nvme_cmd_allowed): a process without CAP_SYS_ADMIN may send Identify only; Get
 * Features is refused with EACCES. srs-burnerd.service therefore holds CAP_SYS_ADMIN (4.2.2, owner decision 2026-12-18), and THIS
 * file's allow-list is the boundary that keeps it from doing anything else to a drive. Both admin commands carry a 5 s timeout, so
 * a hung drive cannot hold a request (and the users waiting for it) for the kernel's default of about a minute.
 *
 * The test build (-DSRS_BURNERD_TEST, the same define srs-burnerd-test is built with) does not make the ioctl: bn_admin_raw is a
 * stand-in that answers from <root>/fake-nvme/<ctrl>/idctrl.bin (4096 bytes) and <root>/fake-nvme/<ctrl>/ps (a number), and appends
 * the opcode ("06" / "0a") of every command that passed the gate to <root>/fake-nvme/opcodes.log. A test never reaches a real
 * /dev/nvme*: the root is a made-up folder (burnerd_hwread.c's safe_root refuses the real one in a test).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_nvme.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/nvme_ioctl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define BN_IDENTIFY 0x06
#define BN_GET_FEATURES 0x0A
#define BN_FID_POWER 0x02
#define BN_ID_BYTES 4096
/* Each admin command's timeout (nvme_admin_cmd.timeout_ms; 0 would mean the kernel's admin timeout, about 60 s). The trade-off:
   a drive that does not answer holds the request - and every request of the same user waiting for it behind the cache - for this
   long, so 60 s was too long for a window that polls every 5 s. BUT, as I remember nvme_timeout() in the kernel's PCIe driver
   (drivers/nvme/host/pci.c; NOT verified on this machine, no kernel source here), a timed-out ADMIN command is not just failed: the
   driver shuts the controller down and resets it. So a timeout is not harmless, and it must never be hit by a healthy drive. 5 s is
   far above what Identify or Get Features need, even from a deep non-operational state (the drive's own exit latencies are in
   microseconds to milliseconds, the table this program reads says so), so only a hung drive reaches it - and a hung drive would
   have been reset after 60 s anyway. If the owner's hands-on test ever shows a reset after waking a drive, raise this first. */
#define BN_TIMEOUT_MS 5000
#define BN_KEY 160                  /* "serial|model" of the drive an Identify block was read from */

int bn_opcode_allowed(unsigned char opcode) { return opcode == BN_IDENTIFY || opcode == BN_GET_FEATURES; }

int bn_psd_parse(const unsigned char *id, int ps, double *max_w, int *nonop, int *npss)
{
    const unsigned char *e;
    int mp;
    *max_w = -1;
    *nonop = 0;
    *npss = id[BN_NPSS_BYTE];
    if (ps < 0 || ps > *npss || ps >= BN_PSD_MAX) return -1;
    e = id + BN_PSD_BASE + (size_t)ps * BN_PSD_SIZE;
    mp = e[0] | (e[1] << 8);
    *nonop = (e[3] & 2) ? 1 : 0;
    if (mp) *max_w = mp * ((e[3] & 1) ? 0.0001 : 0.01);   /* MP 0 = the drive does not say: never a number */
    return 0;
}

/* ------------------------------------------------------------------ the one choke point */
#ifdef SRS_BURNERD_TEST
static __thread char fake_dir[PATH_MAX], fake_ctrl[16];   /* the controller bn_nvme_read is asking, for the stand-in */

/* the stand-in: the answer of the made-up controller; each command that passed the gate is logged by its opcode */
static int bn_admin_raw(int fd, struct nvme_admin_cmd *c)
{
    char p[PATH_MAX + 64];
    FILE *f;
    int e;
    (void)fd;
    snprintf(p, sizeof p, "%s/fake-nvme/opcodes.log", fake_dir);
    if ((f = fopen(p, "a"))) { fprintf(f, "%02x\n", c->opcode); fclose(f); }
    if (c->opcode == BN_IDENTIFY) {
        size_t n;
        snprintf(p, sizeof p, "%s/fake-nvme/%s/idctrl.bin", fake_dir, fake_ctrl);
        if (!(f = fopen(p, "rb"))) return -1;
        memset((void *)(uintptr_t)c->addr, 0, c->data_len);
        n = fread((void *)(uintptr_t)c->addr, 1, c->data_len, f);
        e = ferror(f);
        fclose(f);
        if (e || n < BN_ID_BYTES) { errno = EIO; return -1; }
        return 0;
    }
    snprintf(p, sizeof p, "%s/fake-nvme/%s/ps", fake_dir, fake_ctrl);
    if (!(f = fopen(p, "r"))) return -1;
    if (fscanf(f, "%u", &c->result) != 1) { fclose(f); errno = EIO; return -1; }
    fclose(f);
    return 0;
}
#else
/* the real thing: NVME_IOCTL_ADMIN_CMD returns 0, -1 with errno, or the drive's (positive) NVMe status */
static int bn_admin_raw(int fd, struct nvme_admin_cmd *c)
{
    int r = ioctl(fd, NVME_IOCTL_ADMIN_CMD, c);
    if (r > 0) { errno = EIO; return -1; }
    return r;
}
#endif

/* every admin command passes here: 0 = done, -1 with errno. Nothing but Identify Controller and Get Features of the power
   management feature (current value) ever reaches the ioctl */
static int bn_admin(int fd, struct nvme_admin_cmd *c)
{
    if (!bn_opcode_allowed(c->opcode) ||
        (c->opcode == BN_IDENTIFY && (c->cdw10 != 1 || c->nsid != 0)) ||
        (c->opcode == BN_GET_FEATURES && (c->cdw10 != BN_FID_POWER || c->cdw11 != 0))) {
        errno = EPERM;
        return -1;
    }
    return bn_admin_raw(fd, c);
}

/* ------------------------------------------------------------------ the read */
static struct {   /* Identify Controller, kept for the daemon's life (the table of a drive does not change) */
    pthread_mutex_t mu;
    struct { int used; char ctrl[16], key[BN_KEY]; unsigned char id[BN_ID_BYTES]; } e[BN_MAX_CTRL];
} idc = { .mu = PTHREAD_MUTEX_INITIALIZER };

static int cmp_ctrl(const void *a, const void *b)
{
    const bn_ps *x = a, *y = b;
    return atoi(x->ctrl + 4) - atoi(y->ctrl + 4);
}

/* controller name "nvme" + digits only (never "nvme-subsys0", never a path) */
static int ctrl_name_ok(const char *n)
{
    size_t i;
    if (strncmp(n, "nvme", 4) || !n[4] || strlen(n) > 9) return 0;
    for (i = 4; n[i]; i++) if (n[i] < '0' || n[i] > '9') return 0;
    return 1;
}

/* "serial|model" from the controller's sysfs files (plain reads, no admin command): a different drive that takes the same nvmeN
   (a hot-plug, a rescan, a renumbering) must not be answered with the old drive's power-state table */
static void ctrl_key(const char *root, const char *ctrl, char *key, size_t kn)
{
    static const char *const f[2] = { "serial", "model" };
    char p[PATH_MAX], v[64];
    size_t n = 0, k;
    int i, fd;
    ssize_t r;
    key[0] = 0;
    for (i = 0; i < 2; i++) {
        snprintf(p, sizeof p, "%s/sys/class/nvme/%s/%s", root, ctrl, f[i]);
        v[0] = 0;
        if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) >= 0) {
            r = read(fd, v, sizeof v - 1);
            close(fd);
            v[r > 0 ? r : 0] = 0;
            for (k = strlen(v); k && (v[k - 1] == '\n' || v[k - 1] == ' '); ) v[--k] = 0;
        }
        n += (size_t)snprintf(key + n, n < kn ? kn - n : 0, "%s%s", i ? "|" : "", v);
        if (n >= kn) { key[kn - 1] = 0; return; }
    }
}

/* the controller's Identify block (cached per controller and drive): 0 = in *id, else a reason in why */
static int ctrl_identify(int fd, const char *root, const char *ctrl, unsigned char *id, char *why, size_t wn)
{
    struct nvme_admin_cmd c;
    char key[BN_KEY];
    int i, free_slot = -1, e;
    ctrl_key(root, ctrl, key, sizeof key);
    pthread_mutex_lock(&idc.mu);
    for (i = 0; i < BN_MAX_CTRL; i++) {
        if (idc.e[i].used && !strcmp(idc.e[i].ctrl, ctrl)) {
            if (!strcmp(idc.e[i].key, key)) { memcpy(id, idc.e[i].id, BN_ID_BYTES); pthread_mutex_unlock(&idc.mu); return 0; }
            free_slot = i;   /* another drive under the same name: read it again, into this slot */
            break;
        }
        if (!idc.e[i].used && free_slot < 0) free_slot = i;
    }
    pthread_mutex_unlock(&idc.mu);
    memset(&c, 0, sizeof c);
    c.opcode = BN_IDENTIFY;
    c.addr = (uint64_t)(uintptr_t)id;
    c.data_len = BN_ID_BYTES;
    c.cdw10 = 1;   /* CNS 1: Identify Controller */
    c.timeout_ms = BN_TIMEOUT_MS;
    memset(id, 0, BN_ID_BYTES);
    if (bn_admin(fd, &c)) {
        e = errno;
        snprintf(why, wn, "Identify Controller failed: %s", strerror(e));
        return -1;
    }
    if (free_slot >= 0) {
        pthread_mutex_lock(&idc.mu);
        if (!idc.e[free_slot].used || !strcmp(idc.e[free_slot].ctrl, ctrl)) {
            idc.e[free_slot].used = 1;
            snprintf(idc.e[free_slot].ctrl, sizeof idc.e[free_slot].ctrl, "%s", ctrl);
            snprintf(idc.e[free_slot].key, sizeof idc.e[free_slot].key, "%s", key);
            memcpy(idc.e[free_slot].id, id, BN_ID_BYTES);
        }
        pthread_mutex_unlock(&idc.mu);
    }
    return 0;
}

static void one_ctrl(const char *root, bn_ps *o)
{
    char p[PATH_MAX], id[BN_ID_BYTES];
    struct nvme_admin_cmd c;
    int fd, e;
    o->ok = 0;
    o->max_w = -1;
    snprintf(p, sizeof p, "%s/dev/%s", root, o->ctrl);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) {
        e = errno;
        snprintf(o->why, sizeof o->why, "no usable /dev/%s for the service (%s)", o->ctrl, strerror(e));
        return;
    }
    {   /* only a character device is a controller (the test build's made-up root has plain files instead) */
        struct stat st;
        if (fstat(fd, &st) || !(S_ISCHR(st.st_mode)
#ifdef SRS_BURNERD_TEST
                                || S_ISREG(st.st_mode)
#endif
                                )) {
            snprintf(o->why, sizeof o->why, "/dev/%s is not a character device", o->ctrl);
            close(fd);
            return;
        }
    }
#ifdef SRS_BURNERD_TEST
    snprintf(fake_dir, sizeof fake_dir, "%s", root);
    snprintf(fake_ctrl, sizeof fake_ctrl, "%s", o->ctrl);
#endif
    if (ctrl_identify(fd, root, o->ctrl, (unsigned char *)id, o->why, sizeof o->why)) { close(fd); return; }
    memset(&c, 0, sizeof c);
    c.opcode = BN_GET_FEATURES;
    c.cdw10 = BN_FID_POWER;   /* SEL 0: the current value */
    c.timeout_ms = BN_TIMEOUT_MS;
    if (bn_admin(fd, &c)) {
        e = errno;
        snprintf(o->why, sizeof o->why, "Get Features (power management) failed: %s", strerror(e));
        close(fd);
        return;
    }
    close(fd);
    o->ps = (int)(c.result & 0x1F);
    if (bn_psd_parse((const unsigned char *)id, o->ps, &o->max_w, &o->nonop, &o->npss)) { o->max_w = -1; o->nonop = -1; }   /* beyond NPSS: nothing is known of the state */
    o->ok = 1;
    o->why[0] = 0;
}

int bn_nvme_read(const char *root, bn_ps *out, int max)
{
    char p[PATH_MAX];
    DIR *d;
    struct dirent *de;
    int n = 0, i;
    if (max > BN_MAX_CTRL) max = BN_MAX_CTRL;
    snprintf(p, sizeof p, "%s/sys/class/nvme", root);
    if (!(d = opendir(p))) return 0;
    while (n < max && (de = readdir(d))) {
        if (!ctrl_name_ok(de->d_name)) continue;
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].ctrl, sizeof out[n].ctrl, "%s", de->d_name);
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof out[0], cmp_ctrl);
    for (i = 0; i < n; i++) one_ctrl(root, &out[i]);
    return n;
}
