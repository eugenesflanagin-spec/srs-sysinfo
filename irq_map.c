/* irq_map.c - where interrupts land (SRS 4.3, stream F2). See irq_map.h.
 *
 * Reads, never writes: /proc/interrupts (the CPU columns come from its header line - an offline CPU has no column; only
 * the numbered lines are device interrupts, never NMI/LOC/RES/CAL/TLB/...), /proc/irq/N/smp_affinity_list and
 * effective_affinity_list, /proc/<pid>/comm (is irqbalance running) and "systemctl is-active irqbalance.service" (a
 * fixed argv, no shell, at most 2 seconds; under SRS_TESTING=1 only the stand-in SRS_TEST_SYSTEMCTL - absolute, under
 * 200 characters - ever runs, never this PC's systemctl). Never moves an interrupt and never touches irqbalance.
 *
 * Pattern taken from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): src/irq.c's
 * irq_status() groups the interrupts by driver name (amdgpu/nouveau, nvme, xhci_hcd, eth/enp, snd_hda). Pattern only: the
 * code below is SRS's own, nothing was copied. The "current cores" column (effective_affinity_list) and the per-core note
 * are SRS's additions.
 *
 * Self-contained on purpose: no so_*, plat_* or bench.c call, because cycler.c and the CPU checks call irq_snap_take /
 * irq_snap_parse / irq_core_note from test links that use $(T43LIB) alone (tests/x3d_probe.c). The test root follows
 * plat_test_root's rule with its own copy: SRS_TEST_PROC_ROOT counts only with SRS_TESTING=1, absolute, under 200
 * characters, not "/" itself; under SRS_TESTING=1 without such a root nothing is read or run at all (4.3 Task 23).
 * irq_render writes through the srs_out callbacks only.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* pipe2 */
#endif
#include "irq_map.h"
#include "sec.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define IRQ_MAX_COLS 8192                     /* CPU columns read from the header line */
#define IRQ_MAX_FILE (16 * 1024 * 1024)       /* /proc/interrupts read up to 16 MB (about 11 characters per CPU and line) */
#define IRQ_CPUSET_BITS 8192                  /* CPU lists joined by irq_group */
#define IRQ_NOT_SHOWN "not shown by this kernel"

/* ---- small helpers ---- */

/* what to put in front of /proc: "" = this PC (not a test), the made-up root of a test (SRS_TESTING=1 and an absolute
   SRS_TEST_PROC_ROOT under 200 characters that is not "/" itself), NULL = read nothing (SRS_TESTING=1 without a usable
   root: a test never reads this PC's /proc, as bootcheck_collect.c's sys_root) */
static const char *proc_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_PROC_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;   /* "//", "/tmp/..": the real root, not a made-up one */
    return r;
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* a whole file into a malloc'd, 0-terminated buffer (at most max bytes); NULL = not readable. *hit = the file is longer
   than max: then the text ends after its last whole line (a line cut in the middle would be read as a row with too few
   counts and no name - 4.3 final review F2) */
static char *read_all(const char *path, size_t max, int *hit)
{
    FILE *f = fopen(path, "r");
    char *b = NULL, *p;
    size_t n = 0, cap = 0, r;
    *hit = 0;
    if (!f) return NULL;
    for (;;) {
        if (n + 1 >= cap) {
            if (cap >= max + 1) { *hit = fgetc(f) != EOF; break; }
            cap = cap ? cap * 2 : 65536;
            if (cap > max + 1) cap = max + 1;
            if (!(p = realloc(b, cap))) { free(b); fclose(f); return NULL; }
            b = p;
        }
        r = fread(b + n, 1, cap - 1 - n, f);
        if (!r) break;
        n += r;
    }
    fclose(f);
    if (!b) return NULL;
    b[n] = 0;
    if (*hit) {
        while (n && b[n - 1] != '\n') n--;
        b[n] = 0;
    }
    return b;
}

/* the read limit: IRQ_MAX_FILE; a test (SRS_TESTING=1) may set a smaller one in SRS_TEST_IRQ_MAX_FILE (64 bytes or more) */
static size_t max_file(void)
{
    const char *t = getenv("SRS_TESTING"), *v = getenv("SRS_TEST_IRQ_MAX_FILE");
    long n;
    if (!t || strcmp(t, "1") || !v || !isdigit((unsigned char)*v) || strlen(v) > 8) return IRQ_MAX_FILE;
    n = atol(v);
    return n >= 64 && n < IRQ_MAX_FILE ? (size_t)n : IRQ_MAX_FILE;
}

/* first line of a small file, blanks at both ends cut off; 0 = read. A CPU list longer than the buffer is cut at a
   comma and ends in "..." (never in the middle of a number) */
static int read_line(const char *path, char *out, size_t n)
{
    char buf[4096], *s;
    size_t l;
    FILE *f;
    if (!n) return -1;
    out[0] = 0;
    if (!(f = fopen(path, "r"))) return -1;
    if (!fgets(buf, sizeof buf, f)) { fclose(f); return -1; }
    fclose(f);
    for (s = buf; *s && isspace((unsigned char)*s); s++) {}
    l = strlen(s);
    while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
    if (l < n) { memcpy(out, s, l + 1); return 0; }
    if (n < 5) { out[0] = 0; return 0; }
    l = n - 4;                                /* room for "..." and the 0 */
    while (l && s[l] != ',') l--;
    snprintf(out, n, "%.*s...", (int)l, s);
    return 0;
}

/* bounded copy */
static void copy(char *out, size_t n, const char *s, size_t l)
{
    if (!n) return;
    if (l >= n) l = n - 1;
    memcpy(out, s, l);
    out[l] = 0;
}

/* 41000 -> "41,000" */
static void thousands(char *out, size_t n, unsigned long long v)
{
    char d[32], b[48];
    int nd = snprintf(d, sizeof d, "%llu", v), i, k = 0;
    for (i = 0; i < nd; i++) {
        if (i && (nd - i) % 3 == 0) b[k++] = ',';
        b[k++] = d[i];
    }
    b[k] = 0;
    snprintf(out, n, "%s", b);
}

/* ---- device kinds and per-device grouping ---- */

static int starts(const char *s, size_t l, const char *pre)
{
    size_t p = strlen(pre);
    return l >= p && !strncmp(s, pre, p);
}

/* the kind of one action name (s, l characters) */
static const char *kind1(const char *s, size_t l)
{
    if (starts(s, l, "amdgpu") || starts(s, l, "nouveau") || starts(s, l, "nvidia")) return "GPU";
    if ((l == 4 && !strncmp(s, "i915", 4)) || (l == 2 && !strncmp(s, "xe", 2))) return "GPU";   /* Intel: the whole name */
    if (starts(s, l, "nvme")) return "NVMe";
    if (starts(s, l, "xhci_hcd")) return "USB";
    /* interfaces by their predictable names (enp5s0, eno1, ens3, enx<MAC>, wlp4s0, wlo1, wlan0, wlx<MAC>, eth0) and the
       drivers that name the interrupt after themselves */
    if (starts(s, l, "enp") || starts(s, l, "eno") || starts(s, l, "ens") || starts(s, l, "enx") || starts(s, l, "eth")
        || starts(s, l, "wlp") || starts(s, l, "wlo") || starts(s, l, "wlan") || starts(s, l, "wlx")
        || starts(s, l, "iwlwifi") || starts(s, l, "mt79") || starts(s, l, "r8169") || starts(s, l, "igc")
        || starts(s, l, "e1000") || starts(s, l, "igb") || starts(s, l, "ath") || starts(s, l, "rtw")) return "network";
    if (starts(s, l, "snd_hda")) return "audio";
    return "other";
}

/* the kind of a names column ("xhci_hcd, i801_smbus"): the first name that is not "other" */
static const char *kind_of(const char *names)
{
    const char *p = names;
    while (*p) {
        size_t l;
        const char *k;
        while (*p == ' ' || *p == ',') p++;
        l = strcspn(p, ",");
        while (l && p[l - 1] == ' ') l--;
        if (l && strcmp(k = kind1(p, l), "other")) return k;
        p += strcspn(p, ",");
    }
    return "other";
}

/* the device of a per-queue vector: "nvme0q5" -> "nvme0", "enp5s0-TxRx-3" / "eth0-rx-1" / "eth0-tx-1" -> the interface.
   Writes the device into key (the first name itself when it is no queue); 1 = a queue vector */
static int queue_key(const char *names, char *key, size_t n)
{
    size_t l = strcspn(names, ","), i, j;
    static const char *const sfx[] = { "-TxRx-", "-rx-", "-tx-" };
    while (l && names[l - 1] == ' ') l--;
    copy(key, n, names, l);
    if (l > 4 && !strncmp(names, "nvme", 4) && isdigit((unsigned char)names[4])) {
        for (i = 4; i < l && isdigit((unsigned char)names[i]); i++) {}
        if (i < l && names[i] == 'q' && i + 1 < l) {
            for (j = i + 1; j < l && isdigit((unsigned char)names[j]); j++) {}
            if (j == l) { copy(key, n, names, i); return 1; }
        }
    }
    for (i = 0; i < sizeof sfx / sizeof *sfx; i++) {
        size_t sl = strlen(sfx[i]), p;
        for (p = 1; p + sl < l; p++) {
            if (strncmp(names + p, sfx[i], sl)) continue;
            for (j = p + sl; j < l && isdigit((unsigned char)names[j]); j++) {}
            if (j == l) { copy(key, n, names, p); return 1; }
        }
    }
    return 0;
}

/* ---- /proc/interrupts ---- */

/* the CPU number of every column of the header line ("CPU0 CPU1 CPU4 CPU5"); returns the columns (0 = no header),
   *cpus malloc'd */
static int parse_header(const char *p, const char *e, int **cpus)
{
    int n = 0, cap = 0, *a = NULL, *q;
    *cpus = NULL;
    while (p < e && n < IRQ_MAX_COLS) {
        long v;
        char *end;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (p >= e) break;
        if (e - p < 4 || strncmp(p, "CPU", 3) || !isdigit((unsigned char)p[3])) break;
        v = strtol(p + 3, &end, 10);
        if (end > e || v < 0 || v > 1000000) break;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            if (!(q = realloc(a, (size_t)cap * sizeof *a))) break;
            a = q;
        }
        a[n++] = (int)v;
        p = end;
    }
    if (!n) { free(a); a = NULL; }
    *cpus = a;
    return n;
}

typedef struct {
    int irq, top_col;
    unsigned long long total, top, at;        /* at: the count in column `want` */
    char chip[24], names[48];
} irq_line;

/* is the word q .. we the hardware-IRQ word for certain: "<digits>-<name>" ("2-edge"), "-<name>" (Xen's "-virq", "-msi-x":
   no number; the name is letters, with '-' inside) or "<digits>" right before Level / Edge (arm64's "27 Level")?
   e = the end of the line */
static int hwirq_word(const char *q, const char *we, const char *e)
{
    const char *d, *w;
    for (d = q; d < we && isdigit((unsigned char)*d); d++) {}
    if (d < we && *d == '-' && d + 1 < we && isalpha((unsigned char)d[1])) {
        for (w = d + 1; w < we && (isalpha((unsigned char)*w) || *w == '-'); w++) {}
        return w == we;
    }
    if (d != we || d == q) return 0;
    while (we < e && (*we == ' ' || *we == '\t')) we++;
    for (w = we; w < e && *w != ' ' && *w != '\t'; w++) {}
    return (w - we == 5 && (!strncmp(we, "Level", 5) || !strncmp(we, "level", 5)))
           || (w - we == 4 && (!strncmp(we, "Edge", 4) || !strncmp(we, "edge", 4)));
}

/* one numbered line (p .. e, no newline) with ncol counts; 1 = a device interrupt line */
static int parse_line(const char *p, const char *e, int ncol, int want, irq_line *L)
{
    const char *t, *q, *w;
    char *end;
    long v;
    int c, k, found = 0;
    size_t l;
    memset(L, 0, sizeof *L);
    L->top_col = -1;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    if (p >= e || !isdigit((unsigned char)*p)) return 0;   /* NMI, LOC, RES, CAL, TLB, ERR, MIS, IPI0 ... */
    v = strtol(p, &end, 10);
    if (end >= e || *end != ':' || v < 0 || v > 100000000) return 0;
    L->irq = (int)v;
    p = end + 1;
    for (c = 0; c < ncol; c++) {              /* exactly the header's columns: an arm64 hwirq after them is not a count */
        unsigned long long x;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (p >= e || !isdigit((unsigned char)*p)) break;
        x = strtoull(p, &end, 10);
        if (end > e) break;
        p = end;
        L->total += x;
        if (x > L->top) { L->top = x; L->top_col = c; }   /* equal counts: the first column */
        if (c == want) L->at = x;
    }
    /* chip: "IR-PCI-MSIX-0000:01:00.0" (the "IR-" interrupt-remapping prefix left out: chip[24] holds 23 characters and
       the prefix says nothing about the device), "IO-APIC", "PCI-MSI", "GICv3" */
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    for (t = p; t < e && *t != ' ' && *t != '\t'; t++) {}
    if (t - p > 3 && !strncmp(p, "IR-", 3)) p += 3;
    /* a chip name of more than one word ("Hyper-V PCIe MSI 1073741824-edge mana_q0@pci:...", drivers/pci/controller/
       pci-hyperv.c): the chip runs up to the hardware-IRQ word, when one of the next three words is one for certain -
       "<digits>-<name>" ("2-edge"), "-<name>" (no number: Xen's "xen-percpu    -virq      timer0") or "<digits>"
       before Level / Edge (kernel/irq/proc.c prints: chip, number or blanks, Level / Edge, "-<name>", the actions). When
       none is, the chip is its first word and the rule below decides, as before (4.3 final review F10) */
    for (q = t, w = t, k = 0; k < 3 && !found; k++) {       /* w: where the chip ends if this word is the hardware IRQ */
        const char *we;
        while (q < e && (*q == ' ' || *q == '\t')) q++;
        if (q >= e) break;
        for (we = q; we < e && *we != ' ' && *we != '\t'; we++) {}
        if (hwirq_word(q, we, e)) { found = 1; t = w; break; }
        q = w = we;
    }
    copy(L->chip, sizeof L->chip, p, (size_t)(t - p));
    p = t;
    /* the hardware IRQ ("2-edge", "524288-edge", arm64's "27" then "Level") */
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    if (p < e && (found || isdigit((unsigned char)*p))) {   /* found: also "-virq", which starts with no digit */
        for (t = p; t < e && *t != ' ' && *t != '\t'; t++) {}
        p = t;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        for (t = p; t < e && *t != ' ' && *t != '\t'; t++) {}
        if ((t - p == 5 && (!strncmp(p, "Level", 5) || !strncmp(p, "level", 5)))
            || (t - p == 4 && (!strncmp(p, "Edge", 4) || !strncmp(p, "edge", 4)))) p = t;
    }
    /* the action names: the rest of the line */
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    l = (size_t)(e - p);
    while (l && isspace((unsigned char)p[l - 1])) l--;
    copy(L->names, sizeof L->names, p, l);
    return 1;
}

/* walks the lines after the header; calls fn for every numbered line. Returns the column count (0 = no header) */
typedef int (*line_fn)(void *ctx, const irq_line *L, const int *cpus);
static int each_line(const char *text, int want_cpu, line_fn fn, void *ctx, int *want_col)
{
    const char *p = text, *e;
    int *cpus = NULL, ncol, c;
    irq_line L;
    *want_col = -1;
    if (!text) return 0;
    e = p + strcspn(p, "\n");
    ncol = parse_header(p, e, &cpus);
    if (!ncol) return 0;
    for (c = 0; c < ncol; c++) if (cpus[c] == want_cpu) { *want_col = c; break; }
    while (*e) {
        p = e + 1;
        e = p + strcspn(p, "\n");
        if (parse_line(p, e, ncol, *want_col, &L) && fn(ctx, &L, cpus)) break;
    }
    free(cpus);
    return ncol;
}

static int map_line(void *ctx, const irq_line *L, const int *cpus)
{
    irq_map *m = ctx;
    irq_row *r;
    if (m->n >= IRQ_MAX) { m->cut = m->n; return 1; }   /* one more numbered line than SRS keeps: said by irq_render */
    r = &m->r[m->n++];
    memset(r, 0, sizeof *r);
    r->irq = L->irq;
    snprintf(r->dev, sizeof r->dev, "%s", L->names);
    snprintf(r->kind, sizeof r->kind, "%s", kind_of(L->names));
    snprintf(r->chip, sizeof r->chip, "%s", L->chip);
    r->total = L->total;
    r->top_cpu = L->top_col >= 0 ? cpus[L->top_col] : -1;
    r->top_share = L->total ? (double)L->top / (double)L->total : 0.0;
    return 0;
}

int irq_parse(const char *proc_interrupts, irq_map *m)
{
    int col;
    if (!m) return 0;
    m->n = 0;
    m->cut = 0;
    m->irqbalance_running = 0;
    m->irqbalance_unit[0] = 0;
    m->ncpu = each_line(proc_interrupts, -1, map_line, m, &col);
    return m->n;
}

/* ---- irqbalance: the process and the systemd unit ---- */

static int irqbalance_process(const char *root)
{
    char dir[256], path[600], v[64];
    DIR *d;
    struct dirent *e;
    int found = 0;
    snprintf(dir, sizeof dir, "%s/proc", root);
    if (!(d = opendir(dir))) return 0;
    while (!found && (e = readdir(d))) {
        const char *s = e->d_name;
        if (!isdigit((unsigned char)s[0]) || strspn(s, "0123456789") != strlen(s)) continue;
        snprintf(path, sizeof path, "%s/%s/comm", dir, s);
        if (!read_line(path, v, sizeof v) && !strcmp(v, "irqbalance")) found = 1;
    }
    closedir(d);
    return found;
}

/* stdout of `prog is-active irqbalance.service` (fixed argv, no shell), at most 2 seconds; then killed */
static void run_is_active(const char *prog, char *out, size_t n)
{
    static char a0[] = "systemctl", a1[] = "is-active", a2[] = "irqbalance.service";
    char *const argv[] = { a0, a1, a2, NULL };
    char buf[64];
    size_t got = 0, i;
    int fd[2], st, reaped = 0;
    long long deadline;
    pid_t pid;

    if (pipe2(fd, O_CLOEXEC)) return;
    pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return; }
    if (pid == 0) {                           /* only async-signal-safe calls until execv */
        int nul = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (dup2(fd[1], 1) < 0) _exit(127);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); }
        execv(prog, argv);
        _exit(127);
    }
    close(fd[1]);
    deadline = now_ms() + 2000;
    while (got + 1 < sizeof buf) {            /* stop at the deadline, not only at EOF (a child's child may hold the pipe) */
        struct pollfd pf = { fd[0], POLLIN, 0 };
        long long left = deadline - now_ms();
        ssize_t r;
        int k;
        if (left <= 0) break;
        k = poll(&pf, 1, (int)left);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        r = read(fd[0], buf + got, sizeof buf - 1 - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd[0]);
    for (;;) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid || (w < 0 && errno != EINTR)) { reaped = 1; break; }
        if (now_ms() >= deadline) break;
        {
            struct timespec ts = { 0, 10 * 1000000L };
            nanosleep(&ts, NULL);
        }
    }
    if (!reaped) {
        kill(pid, SIGKILL);
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    }
    /* "active", "inactive", "failed", "activating" ...: lower-case letters and '-' only */
    for (i = 0; i < got && i + 1 < n && (islower((unsigned char)buf[i]) || buf[i] == '-'); i++) out[i] = buf[i];
    if (n) out[i] = 0;
    if (i < got && buf[i] != '\n') out[0] = 0;   /* anything else on the line: not a state */
}

static void irqbalance_unit(char *out, size_t n)
{
    const char *t = getenv("SRS_TESTING"), *fake = getenv("SRS_TEST_SYSTEMCTL"), *prog;
    if (n) out[0] = 0;
    if (t && !strcmp(t, "1")) {               /* testing: only an absolute stand-in under 200 characters, whatever the
                                                 proc root - this PC's systemctl never runs in a test */
        if (!fake || fake[0] != '/' || strlen(fake) >= 200) return;
        prog = fake;
    }
    else if (!access("/usr/bin/systemctl", X_OK)) prog = "/usr/bin/systemctl";
    else if (!access("/bin/systemctl", X_OK)) prog = "/bin/systemctl";
    else return;
    run_is_active(prog, out, n);
}

int irq_read(irq_map *m)
{
    const char *root = proc_root();
    char path[512], *text;
    int i, hit = 0;
    if (!m) return 0;
    if (!root) { irq_parse("", m); return 0; }   /* a test without a made-up /proc: nothing read, nothing run */
    snprintf(path, sizeof path, "%s/proc/interrupts", root);
    text = read_all(path, max_file(), &hit);
    irq_parse(text ? text : "", m);
    if (hit && !m->cut && m->n > 0) m->cut = m->n;   /* the file is longer than SRS reads: the rest was never seen */
    free(text);
    for (i = 0; i < m->n; i++) {
        irq_row *r = &m->r[i];
        char dir[300];
        DIR *d;
        snprintf(dir, sizeof dir, "%s/proc/irq/%d", root, r->irq);
        if (!(d = opendir(dir))) continue;    /* no folder: nothing to show, and nothing claimed about the kernel */
        closedir(d);
        snprintf(path, sizeof path, "%s/smp_affinity_list", dir);
        if (read_line(path, r->allowed, sizeof r->allowed)) r->allowed[0] = 0;
        snprintf(path, sizeof path, "%s/effective_affinity_list", dir);
        if (read_line(path, r->effective, sizeof r->effective))
            snprintf(r->effective, sizeof r->effective, "%s", IRQ_NOT_SHOWN);   /* older kernels do not offer it */
    }
    /* irqbalance_running = an irqbalance process was found; irqbalance_unit = what systemd says ("" = not asked) */
    m->irqbalance_running = irqbalance_process(root);
    irqbalance_unit(m->irqbalance_unit, sizeof m->irqbalance_unit);
    return m->n;
}

/* ---- irq_group ---- */

/* CPU list "0-3,8,10-11" into a bit set; stops at anything else ("..." of a cut list) */
static void cpuset_add(unsigned char *set, const char *s)
{
    while (isdigit((unsigned char)*s)) {
        char *e;
        long a = strtol(s, &e, 10), b = a, c;
        if (*e == '-' && isdigit((unsigned char)e[1])) b = strtol(e + 1, &e, 10);
        for (c = a; c <= b && c < IRQ_CPUSET_BITS; c++) if (c >= 0) set[c / 8] |= (unsigned char)(1u << (c % 8));
        if (*e != ',') break;
        s = e + 1;
    }
}

/* the bit set as "0-3,8,10-11", cut at a comma with "..." when it does not fit */
static void cpuset_fmt(const unsigned char *set, char *out, size_t n)
{
    char part[32];
    int c = 0, first = 1;
    size_t l = 0;
    if (!n) return;
    out[0] = 0;
    while (c < IRQ_CPUSET_BITS) {
        int a, b;
        if (!(set[c / 8] & (1u << (c % 8)))) { c++; continue; }
        a = c;
        while (c + 1 < IRQ_CPUSET_BITS && (set[(c + 1) / 8] & (1u << ((c + 1) % 8)))) c++;
        b = c++;
        if (a == b) snprintf(part, sizeof part, "%s%d", first ? "" : ",", a);
        else snprintf(part, sizeof part, "%s%d-%d", first ? "" : ",", a, b);
        if (l + strlen(part) + 4 > n) { if (l + 4 <= n) memcpy(out + l, "...", 4); return; }
        memcpy(out + l, part, strlen(part) + 1);
        l += strlen(part);
        first = 0;
    }
}

/* joins the CPU lists of a group: equal lists stay as they are; IRQ_NOT_SHOWN wins (the same kernel for all) */
static void join_lists(irq_row *const *mem, int k, int effective, char *out, size_t n)
{
    unsigned char set[IRQ_CPUSET_BITS / 8];
    int i, same = 1, any = 0;
    const char *first = NULL;
    for (i = 0; i < k; i++) {
        const char *s = effective ? mem[i]->effective : mem[i]->allowed;
        if (!strcmp(s, IRQ_NOT_SHOWN)) { snprintf(out, n, "%s", IRQ_NOT_SHOWN); return; }
        if (!s[0]) continue;
        if (!first) first = s;
        else if (strcmp(first, s)) same = 0;
    }
    if (!first) { if (n) out[0] = 0; return; }
    if (same) { snprintf(out, n, "%s", first); return; }
    memset(set, 0, sizeof set);
    for (i = 0; i < k; i++) {
        const char *s = effective ? mem[i]->effective : mem[i]->allowed;
        if (s[0]) { cpuset_add(set, s); any = 1; }
    }
    if (any) cpuset_fmt(set, out, n);
}

/* the group of every row: rows with the same device key join when at least one of them is a queue vector (so the two
   "xhci_hcd" controllers stay apart, while "enp5s0" joins "enp5s0-TxRx-0"). gid[i] = the first row of i's group */
static void group_rows(int n, const char *(*name)(const void *, int), const void *src, int *gid)
{
    char (*key)[48] = malloc((size_t)n * sizeof *key);
    int *isq = malloc((size_t)n * sizeof *isq), *hasq = malloc((size_t)n * sizeof *hasq), i, j;
    if (!key || !isq || !hasq) {
        for (i = 0; i < n; i++) gid[i] = i;
        free(key); free(isq); free(hasq);
        return;
    }
    for (i = 0; i < n; i++) {
        isq[i] = queue_key(name(src, i), key[i], sizeof key[i]);
        hasq[i] = isq[i];
        gid[i] = i;
        for (j = 0; j < i; j++) {
            if (gid[j] != j || strcmp(key[j], key[i]) || !(isq[i] || hasq[j])) continue;
            gid[i] = j;
            hasq[j] |= isq[i];
            break;
        }
    }
    free(key); free(isq); free(hasq);
}

static const char *map_name(const void *src, int i) { return ((const irq_map *)src)->r[i].dev; }

int irq_group(irq_map *m)
{
    int *gid, i, j, k, out = 0;
    irq_row **mem, g;
    if (!m) return 0;
    if (m->n <= 0) return m->n = 0;
    if (m->n > IRQ_MAX) m->n = IRQ_MAX;
    gid = malloc((size_t)m->n * sizeof *gid);
    mem = malloc((size_t)m->n * sizeof *mem);
    if (!gid || !mem) { free(gid); free(mem); return m->n; }
    group_rows(m->n, map_name, m, gid);
    for (i = 0; i < m->n; i++) {
        unsigned long long *tops;
        int *cpus, nc = 0, best = -1;
        char key[48];
        if (gid[i] != i) continue;
        for (k = 0, j = i; j < m->n; j++) if (gid[j] == i) mem[k++] = &m->r[j];
        g = *mem[0];
        if (k > 1 || queue_key(g.dev, key, sizeof key)) {
            queue_key(g.dev, key, sizeof key);
            snprintf(g.dev, sizeof g.dev, "%s", key);
            /* the busiest core: each member's busiest-core count, added up per core. Exact when every vector lands on
               one core (managed NVMe / NIC queues); a lower bound of that core's share when a vector was split */
            for (g.total = 0, j = 0; j < k; j++) g.total += mem[j]->total;
            tops = malloc((size_t)k * sizeof *tops);
            cpus = malloc((size_t)k * sizeof *cpus);
            for (j = 0; tops && cpus && j < k; j++) {
                unsigned long long t = (unsigned long long)(mem[j]->top_share * (double)mem[j]->total + 0.5);
                int c;
                if (mem[j]->top_cpu < 0 || !t) continue;
                for (c = 0; c < nc && cpus[c] != mem[j]->top_cpu; c++) {}
                if (c == nc) { cpus[nc] = mem[j]->top_cpu; tops[nc++] = 0; }
                tops[c] += t;
            }
            for (j = 0; j < nc; j++) if (best < 0 || tops[j] > tops[best]) best = j;
            g.top_cpu = best >= 0 ? cpus[best] : -1;
            g.top_share = best >= 0 && g.total ? (double)tops[best] / (double)g.total : 0.0;
            free(tops); free(cpus);
            join_lists(mem, k, 0, g.allowed, sizeof g.allowed);
            join_lists(mem, k, 1, g.effective, sizeof g.effective);
        }
        m->r[out++] = g;                      /* out <= i: never overwrites a row not yet read */
    }
    m->n = out;
    free(gid); free(mem);
    return m->n;
}

/* ---- irq_render ---- */

static void cell(srs_out *o, int color, const char *s, int last)
{
    o->text(o, color, 0, 0, s[0] ? s : "-");
    if (last) o->par(o);
    else o->tab(o);
}

static void line(srs_out *o, int color, const char *s)
{
    o->text(o, color, 0, 0, s);
    o->par(o);
}

void irq_render(struct srs_out *o, const irq_map *m, int all)
{
    static const int tabs[] = { 70, 330, 430, 580, 760, 880 };
    static const char *const head[] = { "IRQ", "Device", "Type", "Allowed cores", "Current cores", "Count", "Busiest core" };
    int idx[IRQ_MAX], n, i, j, shown;
    char b[256], num[48];
    const char *unit;
    int running;

    if (!o) return;
    if (!m) { line(o, C_GRAY, "No device interrupts could be read from /proc/interrupts."); return; }

    unit = m->irqbalance_unit;
    running = m->irqbalance_running || !strcmp(unit, "active");
    if (m->irqbalance_running && unit[0]) snprintf(b, sizeof b, "irqbalance is running (process found; service %s).", unit);
    else if (m->irqbalance_running) snprintf(b, sizeof b, "irqbalance is running (process found).");
    else if (running) snprintf(b, sizeof b, "irqbalance is running (service active).");
    else if (unit[0]) snprintf(b, sizeof b, "irqbalance is not running (service %s).", unit);
    else snprintf(b, sizeof b, "irqbalance is not running.");
    line(o, C_VALUE, b);

    n = m->n < 0 ? 0 : m->n > IRQ_MAX ? IRQ_MAX : m->n;
    if (!n) { line(o, C_GRAY, "No device interrupts could be read from /proc/interrupts."); return; }

    for (i = 0; i < n; i++) {                 /* busiest first; equal counts by IRQ number */
        int x = i;
        for (j = i; j > 0; j--) {
            const irq_row *p = &m->r[idx[j - 1]], *q = &m->r[x];
            if (p->total > q->total || (p->total == q->total && p->irq <= q->irq)) break;
            idx[j] = idx[j - 1];
        }
        idx[j] = x;
    }
    shown = all || n <= 10 ? n : 10;

    if (o->tabs) o->tabs(o, tabs, (int)(sizeof tabs / sizeof *tabs));
    for (i = 0; i < 7; i++) cell(o, C_LABEL, head[i], i == 6);
    for (i = 0; i < shown; i++) {
        const irq_row *r = &m->r[idx[i]];
        snprintf(num, sizeof num, "%d", r->irq);
        cell(o, C_VALUE, num, 0);
        cell(o, C_VALUE, r->dev, 0);
        cell(o, C_VALUE, r->kind, 0);
        cell(o, C_VALUE, r->allowed, 0);
        cell(o, !strcmp(r->effective, IRQ_NOT_SHOWN) ? C_GRAY : C_VALUE, r->effective, 0);
        thousands(num, sizeof num, r->total);
        cell(o, C_VALUE, num, 0);
        if (r->top_cpu >= 0 && r->total) snprintf(b, sizeof b, "core %d (%d%%)", r->top_cpu, (int)(r->top_share * 100.0 + 0.5));
        else b[0] = 0;
        cell(o, C_VALUE, b, 1);
    }
    if (shown < n) {
        if (m->cut > 0) snprintf(b, sizeof b, "Showing the %d busiest of the %d device interrupts SRS read.", shown, n);
        else snprintf(b, sizeof b, "Showing the %d busiest of %d device interrupts.", shown, n);
        line(o, C_GRAY, b);
    }
    if (m->cut > 0) {   /* the kernel lists by number, not by count: what was left out may be busier than what is shown */
        snprintf(b, sizeof b, "This PC has more device interrupts than SRS lists (the first %d by number); the busiest may "
                 "not be shown.", m->cut);
        line(o, C_GRAY, b);
    }
    line(o, C_GRAY, "Read only: SRS never moves an interrupt or changes irqbalance.");
}

/* ---- one core's snapshot and the per-core note ---- */

static int snap_line(void *ctx, const irq_line *L, const int *cpus)
{
    irq_snap *s = ctx;
    (void)cpus;
    if (strstr(L->names, "timer")) return 0;  /* timer lines (x86 IRQ 0, arm64 arch_timer) never count */
    if (s->n >= IRQ_MAX) return 1;
    s->irq[s->n] = L->irq;
    s->on_cpu[s->n] = L->at;
    s->total[s->n] = L->total;
    snprintf(s->dev[s->n], sizeof s->dev[s->n], "%s", L->names);
    s->n++;
    return 0;
}

/* returns the device-interrupt rows read (0 with ok = 0 when the CPU has no column or the text no header) */
int irq_snap_parse(const char *proc_interrupts, int cpu, long long t_ms, irq_snap *s)
{
    int col = -1;
    if (!s) return 0;
    s->ok = 0; s->n = 0; s->cpu = cpu; s->t_ms = t_ms;
    if (!proc_interrupts || cpu < 0) return 0;
    each_line(proc_interrupts, cpu, snap_line, s, &col);
    if (col < 0) { s->n = 0; return 0; }   /* no column for this CPU (offline) or no header: no snapshot */
    s->ok = 1;
    return s->n;
}

int irq_snap_take(int cpu, irq_snap *s)
{
    char path[512], *text;
    int n, hit = 0;
    long long t;
    const char *root = proc_root();
    if (!s) return 0;
    t = now_ms();
    if (!root) { s->ok = 0; s->n = 0; s->cpu = cpu; s->t_ms = t; return 0; }   /* a test without a made-up /proc */
    snprintf(path, sizeof path, "%s/proc/interrupts", root);
    text = read_all(path, max_file(), &hit);   /* longer than the limit: ends after the last whole line */
    if (!text) { s->ok = 0; s->n = 0; s->cpu = cpu; s->t_ms = t; return 0; }
    n = irq_snap_parse(text, cpu, t, s);
    free(text);
    return n;
}

static const char *snap_name(const void *src, int i) { return ((const irq_snap *)src)->dev[i]; }

int irq_core_note(const irq_snap *a, const irq_snap *b, int cpu, char *out, size_t n)
{
    return irq_core_note_at(a, b, cpu, cpu, out, n);
}

int irq_core_note_at(const irq_snap *a, const irq_snap *b, int cpu, int core, char *out, size_t n)
{
    char who[48];
    unsigned long long *on, *tot;
    int *gid, i, j, best = -1;
    double secs;
    char key[48], cnt[48];
    const char *kind;

    if (out && n) out[0] = 0;
    if (!out || !n || !a || !b || !a->ok || !b->ok || a->cpu != cpu || b->cpu != cpu || b->t_ms <= a->t_ms) return 0;
    if (b->n <= 0 || b->n > IRQ_MAX || a->n < 0 || a->n > IRQ_MAX) return 0;
    secs = (double)(b->t_ms - a->t_ms) / 1000.0;
    gid = malloc((size_t)b->n * sizeof *gid);
    on = calloc((size_t)b->n, sizeof *on);
    tot = calloc((size_t)b->n, sizeof *tot);
    if (!gid || !on || !tot) { free(gid); free(on); free(tot); return 0; }

    /* this step's increase of every device interrupt, added up per device (queues of one device together) */
    group_rows(b->n, snap_name, b, gid);
    for (i = 0; i < b->n; i++) {
        const int g = gid[i];
        int k = i < a->n && a->irq[i] == b->irq[i] ? i : -1;
        if (k < 0) for (j = 0; j < a->n; j++) if (a->irq[j] == b->irq[i]) { k = j; break; }
        if (k < 0 || strcmp(a->dev[k], b->dev[i])) continue;      /* new or another device on that number: skipped */
        if (b->on_cpu[i] < a->on_cpu[k] || b->total[i] < a->total[k]) continue;
        on[g] += b->on_cpu[i] - a->on_cpu[k];
        tot[g] += b->total[i] - a->total[k];
    }
    /* a device qualifies when this core handled >= IRQ_NOTE_RATE of its interrupts per second on average over the step
       and more than IRQ_NOTE_SHARE of all of them ("most": exactly half is not most); the one with the most on this core
       is named */
    for (i = 0; i < b->n; i++) {
        if (gid[i] != i || !tot[i] || !on[i]) continue;
        if ((double)on[i] / secs < IRQ_NOTE_RATE || (double)on[i] <= IRQ_NOTE_SHARE * (double)tot[i]) continue;
        if (best < 0 || on[i] > on[best]) best = i;
    }
    if (best >= 0) {
        /* the rule is per device (4.3 final review F9): the kind alone ("the NVMe interrupts") is said only when this is
           the one device of its kind in the snapshot. With two NVMe drives it is "nvme0's interrupts"; with two devices
           of one name (two USB controllers: "xhci_hcd") the IRQ number tells them apart */
        char key2[48], what[96];
        int others = 0, twins = 0;
        kind = kind_of(b->dev[best]);
        queue_key(b->dev[best], key, sizeof key);
        for (i = 0; i < b->n; i++) {
            if (gid[i] != i || i == best) continue;
            queue_key(b->dev[i], key2, sizeof key2);
            if (!strcmp(key, key2)) twins++;
            else if (strcmp(kind, "other") && !strcmp(kind, kind_of(b->dev[i]))) others++;
        }
        if (twins) snprintf(what, sizeof what, "the interrupts of %s (IRQ %d)", key, b->irq[best]);
        else if (others) snprintf(what, sizeof what, "%s's interrupts", key);
        else snprintf(what, sizeof what, "the %s interrupts", strcmp(kind, "other") ? kind : key);
        thousands(cnt, sizeof cnt, on[best]);
        /* the caller's core label: "core 4 (CPU 9)" when the core's number is not the CPU's, else "core 9" */
        if (core >= 0 && core != cpu) snprintf(who, sizeof who, "core %d (CPU %d)", core, cpu);
        else snprintf(who, sizeof who, "core %d", cpu);
        snprintf(out, n, "%s also handled most of %s during this test (%s) - results on this core can "
                 "be a little lower", who, what, cnt);
    }
    free(gid); free(on); free(tot);
    return best >= 0;
}

void irq_mask_mac_names(char *s)
{
    size_t i, k, l = strlen(s);
    for (i = 0; i + 15 <= l; i++) {
        if (strncmp(s + i, "enx", 3) && strncmp(s + i, "wlx", 3) && strncmp(s + i, "wwx", 3)) continue;
        if (i && isalnum((unsigned char)s[i - 1])) continue;
        for (k = 3; k < 15 && isxdigit((unsigned char)s[i + k]); k++) {}
        if (k < 15 || (i + 15 < l && isalnum((unsigned char)s[i + 15]))) continue;
        memset(s + i + 9, 'X', 6);
        i += 14;
    }
}
