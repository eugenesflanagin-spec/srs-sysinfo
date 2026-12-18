/* burnerd_nvme.c - srs-burnerd's NVMe power-state read (SRS 4.2.2). See burnerd_nvme.h. READ ONLY.
 *
 * Every command to a drive goes through bn_admin(): it refuses any opcode but 0x06 (Identify) and 0x0A (Get Features) - and, of
 * those two, anything but Identify Controller (CNS 1) and Get Features FID 0x02, built exactly as this file builds them - before the
 * ioctl is made. What the kernel then allows (nvme_cmd_allowed, Linux 7.4): a process without CAP_SYS_ADMIN may send Identify only;
 * Get Features is refused with EACCES. srs-burnerd.service therefore holds CAP_SYS_ADMIN (4.2.2, the author's decision of
 * 2026-12-18). With it the kernel checks nothing else on the controller's device: not how the file was opened (O_RDONLY limits
 * nothing for admin commands), not which command. So THIS file's allow-list is the one boundary between the service and every
 * other admin command (format, sanitize, firmware ...).
 *
 * A drive must never be reset because of SRS: the commands carry the kernel's own admin timeout (a timed-out admin command
 * resets the controller), only a live PCIe controller is asked, each one by a reader thread of its own that nobody waits for longer
 * than BN_WAIT_MS, and a drive that answered slowly or failed is not asked again for 10 minutes (see bn_nvme_read).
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
#include <time.h>
#include <unistd.h>

#define BN_IDENTIFY 0x06
#define BN_GET_FEATURES 0x0A
#define BN_FID_POWER 0x02
#define BN_ID_BYTES 4096
/* Each admin command carries timeout_ms 0: the kernel's own admin timeout (nvme_core's admin_timeout, 60 s by default). A
   timed-out ADMIN command is not just failed: nvme_timeout() in drivers/nvme/host/pci.c (Linux 7.4, read in the source) shuts the
   controller down and resets it ("QID 0 timeout, reset controller"). A short timeout of SRS's own could therefore reset a drive
   that is only slow, and again at every ask; with the kernel's timeout SRS is never the cause of such a reset. The asker never
   waits that long (BN_WAIT_MS), and a drive that answers slowly or fails is not asked again for BN_BACKOFF_MS. */
#define BN_TIMEOUT_MS 0
#define BN_SLOW_MS 1000                       /* a command that takes longer than this backs the drive off ... */
#define BN_BACKOFF_MS (10LL * 60 * 1000)      /* ... for this long (or until another drive takes its nvmeN) */
#define BN_KEY 160                  /* "serial|model" of the drive an Identify block was read from */

static long long bn_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#ifdef SRS_BURNERD_TEST
/* the test build only, with SRS_TESTING=1 (its root is always a made-up one): shorter limits, never longer ones */
static long long bn_knob(const char *name, long long def, long long lo)
{
    const char *t = getenv("SRS_TESTING"), *v = getenv(name);
    char *e;
    long long x;
    if (!t || strcmp(t, "1") || !v || !*v) return def;
    x = strtoll(v, &e, 10);
    return *e || x < lo || x > def ? def : x;
}
#define BN_SLOW() bn_knob("SRS_TEST_NVME_SLOW_MS", BN_SLOW_MS, 1)
#define BN_BACKOFF() bn_knob("SRS_TEST_NVME_BACKOFF_MS", BN_BACKOFF_MS, 100)
#define BN_WAIT() bn_knob("SRS_TEST_NVME_WAIT_MS", BN_WAIT_MS, 50)
#else
#define BN_SLOW() BN_SLOW_MS
#define BN_BACKOFF() BN_BACKOFF_MS
#define BN_WAIT() BN_WAIT_MS
#endif

/* "10 minutes", "3 seconds", "250 ms" */
static void dur_text(long long ms, char *b, size_t n)
{
    if (ms >= 60000 && ms % 60000 == 0) snprintf(b, n, "%lld minute%s", ms / 60000, ms == 60000 ? "" : "s");
    else if (ms >= 1000 && ms % 1000 == 0) snprintf(b, n, "%lld second%s", ms / 1000, ms == 1000 ? "" : "s");
    else snprintf(b, n, "%lld ms", ms);
}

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

/* the stand-in: the answer of the made-up controller; each command that passed the gate is logged by its opcode (opcodes.log), and
   per controller with its timeout (<ctrl>/opcodes.log: "06 t=0"). <ctrl>/delay_06 or delay_0a (a number of ms) makes that command
   slow, as a drive that answers late */
static int bn_admin_raw(int fd, struct nvme_admin_cmd *c)
{
    char p[PATH_MAX + 64];
    FILE *f;
    int e;
    long ms = 0;
    (void)fd;
    snprintf(p, sizeof p, "%s/fake-nvme/opcodes.log", fake_dir);
    if ((f = fopen(p, "a"))) { fprintf(f, "%02x\n", c->opcode); fclose(f); }
    snprintf(p, sizeof p, "%s/fake-nvme/%s/opcodes.log", fake_dir, fake_ctrl);
    if ((f = fopen(p, "a"))) { fprintf(f, "%02x t=%u\n", c->opcode, c->timeout_ms); fclose(f); }
    snprintf(p, sizeof p, "%s/fake-nvme/%s/delay_%02x", fake_dir, fake_ctrl, c->opcode);
    if ((f = fopen(p, "r"))) {
        if (fscanf(f, "%ld", &ms) == 1 && ms > 0 && ms <= 60000) {
            struct timespec d = { ms / 1000, (ms % 1000) * 1000000L };
            while (nanosleep(&d, &d) && errno == EINTR) { /* the rest of the wait */ }
        }
        fclose(f);
    }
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

/* every admin command passes here: 0 = done, -1 with errno. Nothing but these two commands, exactly as this file builds them, ever
   reaches the ioctl (final review M1: every other field is checked too):
     Identify Controller: opcode 0x06, cdw10 = 1 (CNS 1), a 4096-byte buffer (addr set, data_len 4096);
     Get Features:        opcode 0x0A, cdw10 = 0x02 (FID 0x02, SEL 0: the current value), no data (addr 0, data_len 0 - the
                          power state comes back in the result);
   and for both: no flags, namespace 0, cdw2 / cdw3 / cdw11 .. cdw15 0, no metadata, timeout_ms 0 (the kernel's own) */
static int bn_admin(int fd, struct nvme_admin_cmd *c)
{
    int ok = bn_opcode_allowed(c->opcode) && !c->flags && !c->nsid && !c->cdw2 && !c->cdw3 && !c->metadata && !c->metadata_len &&
             !c->cdw11 && !c->cdw12 && !c->cdw13 && !c->cdw14 && !c->cdw15 && c->timeout_ms == BN_TIMEOUT_MS;
    if (ok && c->opcode == BN_IDENTIFY) ok = c->cdw10 == 1 && c->addr && c->data_len == BN_ID_BYTES;
    if (ok && c->opcode == BN_GET_FEATURES) ok = c->cdw10 == BN_FID_POWER && !c->addr && !c->data_len;
    if (!ok) {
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

static int cmp_num(const void *a, const void *b)
{
    long x = *(const long *)a, y = *(const long *)b;
    return x < y ? -1 : x > y;
}

/* controller name "nvme" + digits only (never "nvme-subsys0", never a path) */
static int ctrl_name_ok(const char *n)
{
    size_t i;
    if (strncmp(n, "nvme", 4) || !n[4] || strlen(n) > 9 || (n[4] == '0' && n[5])) return 0;   /* (no leading zero: the kernel writes none) */
    for (i = 4; n[i]; i++) if (n[i] < '0' || n[i] > '9') return 0;
    return 1;
}

/* one line of the controller's sysfs file (plain read, no admin command): 0 = read into v (no trailing newline or blanks) */
static int ctrl_attr(const char *root, const char *ctrl, const char *name, char *v, size_t vn)
{
    char p[PATH_MAX];
    int fd;
    ssize_t r;
    size_t k;
    v[0] = 0;
    snprintf(p, sizeof p, "%s/sys/class/nvme/%s/%s", root, ctrl, name);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return -1;
    r = read(fd, v, vn - 1);
    close(fd);
    if (r < 0) { v[0] = 0; return -1; }
    v[r] = 0;
    for (k = strlen(v); k && (v[k - 1] == '\n' || v[k - 1] == ' '); ) v[--k] = 0;
    return 0;
}

/* "serial|model" from the controller's sysfs files: a different drive that takes the same nvmeN (a hot-plug, a rescan, a
   renumbering) must not be answered with the old drive's power-state table, nor inherit its back-off */
static void ctrl_key(const char *root, const char *ctrl, char *key, size_t kn)
{
    char s[64], m[64];
    ctrl_attr(root, ctrl, "serial", s, sizeof s);
    ctrl_attr(root, ctrl, "model", m, sizeof m);
    snprintf(key, kn, "%s|%s", s, m);
}

/* one command through the gate, timed: 0 = done, -1 with errno; *ms = how long it took */
static int bn_admin_timed(int fd, struct nvme_admin_cmd *c, long long *ms)
{
    long long t0 = bn_mono_ms();
    int r = bn_admin(fd, c), e = errno;
    *ms = bn_mono_ms() - t0;
    errno = e;
    return r;
}

/* the controller's Identify block (cached per controller and drive): 0 = in *id, else a reason in why. *ms = how long the
   command took (-1 = none was sent: the cached block) */
static int ctrl_identify(int fd, const char *ctrl, const char *key, unsigned char *id, char *why, size_t wn, long long *ms)
{
    struct nvme_admin_cmd c;
    int i, free_slot = -1, e;
    *ms = -1;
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
    if (bn_admin_timed(fd, &c, ms)) {
        e = errno;
        snprintf(why, wn, "Identify failed: %s", strerror(e));
        return -1;
    }
    /* keep it: this controller's place, else a free one - looked up again, as the readers of other controllers may have taken
       the free place seen above meanwhile */
    pthread_mutex_lock(&idc.mu);
    for (i = 0, free_slot = -1; i < BN_MAX_CTRL; i++) {
        if (idc.e[i].used && !strcmp(idc.e[i].ctrl, ctrl)) { free_slot = i; break; }
        if (!idc.e[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot >= 0) {
        idc.e[free_slot].used = 1;
        snprintf(idc.e[free_slot].ctrl, sizeof idc.e[free_slot].ctrl, "%s", ctrl);
        snprintf(idc.e[free_slot].key, sizeof idc.e[free_slot].key, "%s", key);
        memcpy(idc.e[free_slot].id, id, BN_ID_BYTES);
    }
    pthread_mutex_unlock(&idc.mu);
    return 0;
}

/* ask one controller (a reader thread): o->ok / o->why as for the answer. *bo = the back-off's reason when a command was slow
   or failed ("" = none): no further command is sent to this drive for BN_BACKOFF_MS */
static void one_ctrl(const char *root, const char *key, bn_ps *o, char *bo, size_t bon)
{
    char p[PATH_MAX], id[BN_ID_BYTES], d[16];
    struct nvme_admin_cmd c;
    long long ms;
    int fd, e;
    o->ok = 0;
    o->max_w = -1;
    bo[0] = 0;
    dur_text(BN_BACKOFF(), d, sizeof d);
    snprintf(p, sizeof p, "%s/dev/%s", root, o->ctrl);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) {   /* (opening is no command: no back-off) */
        e = errno;
        snprintf(o->why, sizeof o->why, "cannot open /dev/%s (%s)", o->ctrl, strerror(e));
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
    if (ctrl_identify(fd, o->ctrl, key, (unsigned char *)id, o->why, sizeof o->why, &ms)) {
        close(fd);
        if (ms >= 0) snprintf(bo, bon, "skipped for %.15s (%.60s)", d, o->why);
        return;
    }
    if (ms > BN_SLOW()) {   /* a slow Identify: no Get Features now either */
        close(fd);
        snprintf(bo, bon, "skipped for %s after a slow answer", d);
        snprintf(o->why, sizeof o->why, "%s", bo);
        return;
    }
    memset(&c, 0, sizeof c);
    c.opcode = BN_GET_FEATURES;
    c.cdw10 = BN_FID_POWER;   /* SEL 0: the current value */
    c.timeout_ms = BN_TIMEOUT_MS;
    if (bn_admin_timed(fd, &c, &ms)) {
        e = errno;
        snprintf(o->why, sizeof o->why, "Get Features failed: %s", strerror(e));
        snprintf(bo, bon, "skipped for %.15s (%.60s)", d, o->why);
        close(fd);
        return;
    }
    close(fd);
    if (ms > BN_SLOW()) snprintf(bo, bon, "skipped for %s after a slow answer", d);   /* this answer is used; the next asks wait */
    o->ps = (int)(c.result & 0x1F);
    if (bn_psd_parse((const unsigned char *)id, o->ps, &o->max_w, &o->nonop, &o->npss)) { o->max_w = -1; o->nonop = -1; }   /* beyond NPSS: nothing is known of the state */
    o->ok = 1;
    o->why[0] = 0;
}

/* ------------------------------------------------------------------ one reader per controller, never waited for past BN_WAIT_MS */
/* Each controller has a slot. A pass starts a reader thread for every controller that is not being read already and not backed
   off, then waits at most BN_WAIT_MS for them. A reader that is still in the kernel then (a drive that does not answer) is left
   to finish on its own: the controller is answered "still waiting for the drive's answer", and no second command is sent to
   it while its reader runs. A later pass does not wait for that reader again (follow-up M-a): it answers "still waiting" at
   once, so one hung drive never slows the others' answers. When the reader has finished, the next pass gives its late answer
   once (fresh), without a new command; after that the back-off, if the answer was slow, applies. The service's connection thread is therefore never held longer than BN_WAIT_MS, whatever a drive
   does, so the service's stuck check and systemd's watchdog are never tripped by a drive. */
typedef struct {
    int used, busy;                 /* busy: a reader thread is asking this controller now */
    char ctrl[16], key[BN_KEY];     /* the drive (serial|model) the back-off belongs to */
    unsigned long long gen;         /* finished reads */
    bn_ps res;                      /* the last finished read */
    int fresh;                      /* res came after its pass had stopped waiting and has not been answered yet */
    long long backoff_until;        /* monotonic ms; 0 = none */
    char backoff_why[96];
} bn_slot;
static struct { pthread_mutex_t mu; pthread_cond_t cv; pthread_once_t once; bn_slot s[BN_MAX_CTRL]; } bs = {
    .mu = PTHREAD_MUTEX_INITIALIZER, .once = PTHREAD_ONCE_INIT };
static void bs_init(void)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&bs.cv, &a);
    pthread_condattr_destroy(&a);
}

typedef struct { int k; char ctrl[16], key[BN_KEY], root[]; } bn_job;

static void *reader_main(void *arg)
{
    bn_job *j = arg;
    bn_ps r;
    char bo[96];
    memset(&r, 0, sizeof r);
    snprintf(r.ctrl, sizeof r.ctrl, "%s", j->ctrl);
    one_ctrl(j->root, j->key, &r, bo, sizeof bo);
    pthread_mutex_lock(&bs.mu);
    bs.s[j->k].res = r;
    if (bo[0]) {
        bs.s[j->k].backoff_until = bn_mono_ms() + BN_BACKOFF();
        snprintf(bs.s[j->k].backoff_why, sizeof bs.s[j->k].backoff_why, "%s", bo);
    }
    bs.s[j->k].busy = 0;
    bs.s[j->k].fresh = 1;
    bs.s[j->k].gen++;
    pthread_cond_broadcast(&bs.cv);
    pthread_mutex_unlock(&bs.mu);
    free(j);
    return NULL;
}

/* under bs.mu: ctrl's slot (a new one: a free slot, else one no reader holds of a controller not in this pass); -1 = none */
static int slot_of(const char *ctrl, const bn_ps *list, int n)
{
    int i, k = -1, j;
    for (i = 0; i < BN_MAX_CTRL; i++) if (bs.s[i].used && !strcmp(bs.s[i].ctrl, ctrl)) return i;
    for (i = 0; i < BN_MAX_CTRL && k < 0; i++) if (!bs.s[i].used) k = i;
    for (i = 0; i < BN_MAX_CTRL && k < 0; i++) {
        if (bs.s[i].busy) continue;
        for (j = 0; j < n && strcmp(list[j].ctrl, bs.s[i].ctrl); j++) { }
        if (j == n) k = i;
    }
    if (k >= 0) {
        memset(&bs.s[k], 0, sizeof bs.s[k]);
        bs.s[k].used = 1;
        snprintf(bs.s[k].ctrl, sizeof bs.s[k].ctrl, "%s", ctrl);
    }
    return k;
}

int bn_nvme_read(const char *root, bn_ps *out, int max)
{
    char p[PATH_MAX], v[32], key[BN_KEY];
    DIR *d;
    struct dirent *de;
    int n = 0, i, k[BN_MAX_CTRL], wait[BN_MAX_CTRL];
    unsigned long long g0[BN_MAX_CTRL];
    pthread_attr_t at;
    struct timespec dl;
    long long end;
    long *num = NULL, *grown;
    size_t nn = 0, cap = 0, q;
    pthread_once(&bs.once, bs_init);
    if (max > BN_MAX_CTRL) max = BN_MAX_CTRL;
    if (max < 0) max = 0;
    snprintf(p, sizeof p, "%s/sys/class/nvme", root);
    if (!(d = opendir(p))) return 0;
    /* final review M3: ALL the controller numbers first, then sorted, then the lowest max kept - the folder lists its entries in
       no particular order, so stopping at max while reading could leave out nvme0 */
    while ((de = readdir(d))) {
        if (!ctrl_name_ok(de->d_name)) continue;
        if (nn == cap) {
            if (cap >= 65536 || !(grown = realloc(num, (cap ? cap * 2 : 64) * sizeof *num))) break;
            num = grown;
            cap = cap ? cap * 2 : 64;
        }
        num[nn++] = atol(de->d_name + 4);
    }
    closedir(d);
    qsort(num, nn, sizeof *num, cmp_num);
    for (q = 0; q < nn && n < max; q++) {
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].ctrl, sizeof out[n].ctrl, "nvme%ld", num[q]);
        n++;
    }
    free(num);
    end = bn_mono_ms() + BN_WAIT();
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    for (i = 0; i < n; i++) {
        bn_slot *s;
        bn_job *j;
        pthread_t th;
        wait[i] = 0;
        out[i].max_w = -1;
        /* (a) only a live PCIe controller is ever asked: a controller being reset, connecting or deleted, and fabrics (nvme over
           TCP, RDMA, FC, loop), are not. A missing file fails closed */
        if (ctrl_attr(root, out[i].ctrl, "transport", v, sizeof v) || strcmp(v, "pcie")) {
            snprintf(out[i].why, sizeof out[i].why, v[0] ? "not a PCIe drive (%s)" : "not a PCIe drive", v);
            continue;
        }
        if (ctrl_attr(root, out[i].ctrl, "state", v, sizeof v) || strcmp(v, "live")) {
            snprintf(out[i].why, sizeof out[i].why, v[0] ? "not live (%s)" : "not live", v);
            continue;
        }
        ctrl_key(root, out[i].ctrl, key, sizeof key);
        pthread_mutex_lock(&bs.mu);
        if ((k[i] = slot_of(out[i].ctrl, out, n)) < 0) {
            pthread_mutex_unlock(&bs.mu);
            snprintf(out[i].why, sizeof out[i].why, "too many drives are being read");
            continue;
        }
        s = &bs.s[k[i]];
        g0[i] = s->gen;
        if (s->busy) {   /* its reader, from an earlier pass, still runs: send nothing, and do not wait for it again (M-a) */
            pthread_mutex_unlock(&bs.mu);
            snprintf(out[i].why, sizeof out[i].why, "still waiting for the drive's answer");
            continue;
        }
        if (strcmp(s->key, key)) {   /* another drive under this name: no back-off of the old one, nor its late answer */
            snprintf(s->key, sizeof s->key, "%s", key);
            s->backoff_until = 0;
            s->fresh = 0;
        }
        if (s->fresh) {   /* the late answer of an earlier pass's reader: given once, with no new command */
            out[i] = s->res;
            s->fresh = 0;
            pthread_mutex_unlock(&bs.mu);
            continue;
        }
        /* (c) backed off after a slow answer or a failed command */
        if (s->backoff_until && bn_mono_ms() < s->backoff_until) {
            snprintf(out[i].why, sizeof out[i].why, "%s", s->backoff_why);
            pthread_mutex_unlock(&bs.mu);
            continue;
        }
        s->backoff_until = 0;
        s->busy = 1;
        pthread_mutex_unlock(&bs.mu);
        if (!(j = malloc(sizeof *j + strlen(root) + 1))) {
            pthread_mutex_lock(&bs.mu); s->busy = 0; pthread_mutex_unlock(&bs.mu);
            snprintf(out[i].why, sizeof out[i].why, "out of memory");
            continue;
        }
        j->k = k[i];
        snprintf(j->ctrl, sizeof j->ctrl, "%s", out[i].ctrl);
        snprintf(j->key, sizeof j->key, "%s", key);
        strcpy(j->root, root);
        if (pthread_create(&th, &at, reader_main, j)) {
            free(j);
            pthread_mutex_lock(&bs.mu); s->busy = 0; pthread_mutex_unlock(&bs.mu);
            snprintf(out[i].why, sizeof out[i].why, "could not start a reader");
            continue;
        }
        wait[i] = 1;
    }
    pthread_attr_destroy(&at);
    dl.tv_sec = end / 1000;
    dl.tv_nsec = (end % 1000) * 1000000L;
    pthread_mutex_lock(&bs.mu);
    for (;;) {   /* every reader of this pass has finished, or the wait is over */
        int open_ = 0;
        for (i = 0; i < n; i++) if (wait[i] && bs.s[k[i]].gen == g0[i]) open_++;
        if (!open_ || pthread_cond_timedwait(&bs.cv, &bs.mu, &dl) == ETIMEDOUT) break;
    }
    for (i = 0; i < n; i++) {
        if (!wait[i]) continue;
        if (bs.s[k[i]].gen != g0[i]) { out[i] = bs.s[k[i]].res; bs.s[k[i]].fresh = 0; }
        else snprintf(out[i].why, sizeof out[i].why, "still waiting for the drive's answer");
    }
    pthread_mutex_unlock(&bs.mu);
    return n;
}
