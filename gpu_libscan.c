/* gpu_libscan.c - 4.1: the FP16 vendor library's kernel files, read only (see gpu_libscan.h). Written for SRS.
 *
 * What is read: file NAMES in the library's kernel folder and, inside the index files (.dat, MessagePack), the kernel NAMES
 * ("Cijk_..."). A kernel uses the matrix units when its name has a "_MI<d>x<d>x<d>" part (Tensile's matrix-instruction tag; the vector
 * kernels' names have "_MIAV0" - no digit after "_MI" - and no such part). Nothing is loaded but libc and, for hipBLASLt's
 * zlib-compressed index files, zlib (dlopen, never linked). No GPU runtime, no GPU library, so no ROCm-on-RDNA4 choice is needed.
 *
 * Example (rocBLAS 10.2 on Arch, read 2026-12-11): /opt/rocm/lib/rocblas/library has 108 gfx1201 contraction index files, every one of
 * them a "_fallback_" file, and their FP16 ones (TensileLibrary_Type_HH*_gfx1201.dat) name no kernel with a matrix-instruction tag;
 * gfx1100's own TensileLibrary_Type_HH_HPA_..._Ailk_Bljk_..._gfx1100.dat names 291 kernels, 290 of them "_MI16x16x16x1". hipBLASLt 10.2's
 * hipblaslt/library/gfx1201 has *HH_HPA*.dat.zlib files whose kernels are nearly all "_MI16x16x1". The line SRS writes says only that.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gpu_libscan.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__) && UINTPTR_MAX > 0xffffffffu
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#define SCAN_FILE_MAX ((size_t)64 << 20)        /* one index file read whole: far above the 6 MB of the largest real one */
#define SCAN_INFLATE_MAX ((size_t)256 << 20)    /* one zlib index inflated: the largest real one is about 6 MB */

/* a PCI address as the kernel writes it (0000:03:00.0): hex digits, ':' and '.', nothing that could climb out of the folder */
static int pci_ok(const char *p)
{
    size_t i;
    if (!p || !*p || strlen(p) > 15) return 0;
    for (i = 0; p[i]; i++)
        if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f') || (p[i] >= 'A' && p[i] <= 'F') || p[i] == ':' || p[i] == '.')) return 0;
    return 1;
}

static int rd_num(const char *path, int *v)
{
    char b[32];
    FILE *f = fopen(path, "re");
    char *e;
    long x;
    if (!f) return -1;
    if (!fgets(b, sizeof b, f)) { fclose(f); return -1; }
    fclose(f);
    x = strtol(b, &e, 0);
    if (e == b || x < 0 || x > 255) return -1;
    *v = (int)x;
    return 0;
}

/* the gfx id ROCm itself uses for the card: KFD's topology, <root>/sys/class/kfd/kfd/topology/nodes/N/properties, the node whose
   domain and location_id (bus << 8 | device << 3 | function) are pci's; gfx_target_version = major * 10000 + minor * 100 + stepping
   (120001 = gfx1201). File reads only (/dev/kfd is never opened). 0 = written, -1 = no such node */
static int kfd_gfx(const char *root, const char *pci, char *gfx, size_t gn)
{
    char p[512], line[160];
    unsigned dom, bus, dev, fn;
    DIR *d;
    struct dirent *e;
    int hit = -1;
    if (sscanf(pci, "%x:%x:%x.%x", &dom, &bus, &dev, &fn) != 4 || bus > 255 || dev > 31 || fn > 7) return -1;
    snprintf(p, sizeof p, "%s/sys/class/kfd/kfd/topology/nodes", root ? root : "");
    if (!(d = opendir(p))) return -1;
    while (hit < 0 && (e = readdir(d))) {
        FILE *f;
        long gtv = -1, loc = -1, dm = -1;
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "%s/sys/class/kfd/kfd/topology/nodes/%s/properties", root ? root : "", e->d_name);
        if (!(f = fopen(p, "re"))) continue;
        while (fgets(line, sizeof line, f)) {
            char k[64];
            long v;
            if (sscanf(line, "%63s %ld", k, &v) != 2) continue;
            if (!strcmp(k, "gfx_target_version")) gtv = v;
            else if (!strcmp(k, "location_id")) loc = v;
            else if (!strcmp(k, "domain")) dm = v;
        }
        fclose(f);
        if (gtv > 0 && loc == (long)((bus << 8) | (dev << 3) | fn) && dm == (long)dom && (gtv / 100) % 100 <= 9 && gtv % 100 <= 15) {
            snprintf(gfx, gn, "gfx%ld%ld%lx", gtv / 10000, (gtv / 100) % 100, gtv % 100);
            hit = 0;
        }
    }
    closedir(d);
    return hit;
}

int gb_libscan_gfx(const char *root, const char *pci, char *gfx, size_t gn)
{
    char p[512];
    int mj, mn, rv;
    if (gfx && gn) gfx[0] = 0;
    if (!gfx || gn < 8 || !pci_ok(pci)) return -1;
    /* first the id ROCm uses (KFD). The graphics core's IP version is not guaranteed to spell the same id for every part, so the
       IP-discovery reading below is only a fallback, and only for graphics core 12 (RDNA4), checked on the author's RX 9070 XT:
       IP 12.0.1, KFD 120001 = gfx1201 */
    if (!kfd_gfx(root, pci, gfx, gn)) return 0;
    snprintf(p, sizeof p, "%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0/major", root ? root : "", pci);
    if (rd_num(p, &mj)) return -1;
    snprintf(p, sizeof p, "%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0/minor", root ? root : "", pci);
    if (rd_num(p, &mn)) return -1;
    snprintf(p, sizeof p, "%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0/revision", root ? root : "", pci);
    if (rd_num(p, &rv)) return -1;
    if (mj != 12 || mn > 9 || rv > 15) return -1;
    snprintf(gfx, gn, "gfx%d%d%x", mj, mn, rv);
    return 0;
}

int gb_libscan_dir_of(const void *addr, char *dir, size_t dn)
{
    Dl_info di;
    char rp[PATH_MAX], *s;
    const char *p;
    if (dir && dn) dir[0] = 0;
    if (!addr || !dir || !dn || !dladdr(addr, &di) || !di.dli_fname || di.dli_fname[0] != '/') return -1;
    p = realpath(di.dli_fname, rp) ? rp : di.dli_fname;
    if ((size_t)snprintf(dir, dn, "%s", p) >= dn) { dir[0] = 0; return -1; }
    if (!(s = strrchr(dir, '/'))) { dir[0] = 0; return -1; }
    if (s == dir) s[1] = 0; else *s = 0;
    return 0;
}

/* ---------------------------------------------------------------- kernel names, each counted once */
typedef struct { char **slot; size_t cap, n; int mx; } nameset;

static uint64_t fnv(const char *s, size_t l)
{
    uint64_t h = 1469598103934665603ull;
    size_t i;
    for (i = 0; i < l; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ull; }
    return h;
}

/* "_MI" + digits "x" digits "x" digits: Tensile's matrix-instruction tag ("_MI16x16x16x1", "_MI16x16x1"); "_MIAV0" is not one */
static int name_mx(const char *s, size_t l)
{
    size_t i;
    for (i = 0; i + 3 < l; i++) {
        size_t j = i + 3;
        int groups = 0;
        if (s[i] != '_' || s[i + 1] != 'M' || s[i + 2] != 'I') continue;
        for (;;) {
            size_t d = j;
            while (j < l && s[j] >= '0' && s[j] <= '9') j++;
            if (j == d) break;
            groups++;
            if (j < l && s[j] == 'x') j++; else break;
        }
        if (groups >= 3) return 1;
    }
    return 0;
}

/* add a name; 1 = new, 0 = seen before, -1 = out of memory */
static int set_add(nameset *ns, const char *s, size_t l)
{
    size_t i;
    if (ns->n * 2 >= ns->cap) {
        size_t nc = ns->cap ? ns->cap * 2 : 1024, k;
        char **nsl = calloc(nc, sizeof *nsl);
        if (!nsl) return -1;
        for (k = 0; k < ns->cap; k++)
            if (ns->slot[k]) {
                size_t h = (size_t)(fnv(ns->slot[k], strlen(ns->slot[k])) & (nc - 1));
                while (nsl[h]) h = (h + 1) & (nc - 1);
                nsl[h] = ns->slot[k];
            }
        free(ns->slot);
        ns->slot = nsl;
        ns->cap = nc;
    }
    i = (size_t)(fnv(s, l) & (ns->cap - 1));
    while (ns->slot[i]) {
        if (strlen(ns->slot[i]) == l && !memcmp(ns->slot[i], s, l)) return 0;
        i = (i + 1) & (ns->cap - 1);
    }
    if (!(ns->slot[i] = strndup(s, l))) return -1;
    ns->n++;
    if (name_mx(s, l)) ns->mx++;
    return 1;
}

static void set_free(nameset *ns)
{
    size_t i;
    for (i = 0; i < ns->cap; i++) free(ns->slot[i]);
    free(ns->slot);
    memset(ns, 0, sizeof *ns);
}

static int tok(unsigned char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

/* every "Cijk_..." kernel name in an index file. The files are MessagePack: a name is a string whose length stands in front of it
   (fixstr a0..bf, str8 d9, str16 da, str32 db), which is used when it fits; otherwise the name runs to the first byte that cannot be in
   one (a YAML index, or text) */
static int scan_names(const unsigned char *b, size_t n, nameset *ns)
{
    size_t p = 0;
    while (p + 5 <= n) {
        const unsigned char *h = memmem(b + p, n - p, "Cijk_", 5);
        size_t at, l = 0, k;
        if (!h) break;
        at = (size_t)(h - b);
        if (at >= 5 && b[at - 5] == 0xdb) l = ((size_t)b[at - 4] << 24) | ((size_t)b[at - 3] << 16) | ((size_t)b[at - 2] << 8) | b[at - 1];
        if (!l && at >= 3 && b[at - 3] == 0xda) l = ((size_t)b[at - 2] << 8) | b[at - 1];
        if (!l && at >= 2 && b[at - 2] == 0xd9) l = b[at - 1];
        if (!l && at >= 1 && b[at - 1] >= 0xa0 && b[at - 1] <= 0xbf) l = b[at - 1] & 31;
        if (l < 6 || at + l > n) l = 0;
        for (k = 0; l && k < l; k++) if (!tok(b[at + k])) l = 0;   /* a length that does not fit the name: not a header */
        if (!l) while (at + l < n && tok(b[at + l])) l++;
        if (set_add(ns, (const char *)b + at, l) < 0) return -1;
        p = at + l;
    }
    return 0;
}

/* opened non-blocking and checked before reading: a FIFO or device named like an index file never blocks the device list */
static unsigned char *read_all(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    FILE *f;
    struct stat st;
    unsigned char *b;
    *len = 0;
    if (fd < 0) return NULL;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (size_t)st.st_size > SCAN_FILE_MAX) { close(fd); return NULL; }
    if (!(f = fdopen(fd, "rb"))) { close(fd); return NULL; }
    if (!(b = malloc((size_t)st.st_size))) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)st.st_size, f) != (size_t)st.st_size) { free(b); fclose(f); return NULL; }
    fclose(f);
    *len = (size_t)st.st_size;
    return b;
}

/* zlib through dlopen (SRS never links it: the small command-line builds link -lm -ldl alone). uncompress() wants the size of the
   result; the buffer grows until it fits */
typedef int (*uncompress_fn)(unsigned char *, unsigned long *, const unsigned char *, unsigned long);
static uncompress_fn g_uncompress;
static pthread_once_t g_zonce = PTHREAD_ONCE_INIT;
static void zlib_open(void)
{
    void *h = dlopen("libz.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!h) h = dlopen("libz.so", RTLD_NOW | RTLD_LOCAL);
    if (h) *(void **)&g_uncompress = dlsym(h, "uncompress");
}
static uncompress_fn zlib_uncompress(void)
{
    const char *t = getenv("SRS_TESTING"), *nz = getenv("SRS_TEST_LIBSCAN_NO_ZLIB");
    if (t && !strcmp(t, "1") && nz && !strcmp(nz, "1")) return NULL;   /* tests: zlib "not installed" */
    pthread_once(&g_zonce, zlib_open);
    return g_uncompress;
}

static unsigned char *inflate_all(const unsigned char *in, size_t inl, size_t *outl, int *err)
{
    uncompress_fn un = zlib_uncompress();
    size_t cap = inl * 64 < ((size_t)1 << 20) ? ((size_t)1 << 20) : inl * 64;
    if (cap > SCAN_INFLATE_MAX) cap = SCAN_INFLATE_MAX;   /* the first try too: never more than the cap */
    *outl = 0;
    *err = 0;
    if (!un) { *err = 1; return NULL; }
    for (;;) {
        unsigned long ol = (unsigned long)cap;
        unsigned char *o = malloc(cap);
        int rc;
        if (!o) { *err = 2; return NULL; }
        rc = un(o, &ol, in, (unsigned long)inl);
        if (rc == 0) { *outl = ol; return o; }
        free(o);
        if (rc != -5 || cap >= SCAN_INFLATE_MAX) { *err = 2; return NULL; }   /* -5 = Z_BUF_ERROR: the result is bigger */
        cap *= 2;
        if (cap > SCAN_INFLATE_MAX) cap = SCAN_INFLATE_MAX;
    }
}

/* "_<gfx>" as a whole token in a file name: followed by '.', '-' or '_' (gfx1100 must not match gfx11001 or a gfx1100 inside gfx11000) */
static int name_has_gfx(const char *f, const char *gfx)
{
    size_t gl = strlen(gfx);
    const char *p = f;
    while ((p = strstr(p, gfx))) {
        char a = p > f ? p[-1] : 0, z = p[gl];
        if (a == '_' && (z == '.' || z == '-' || z == '_')) return 1;
        p += gl;
    }
    return 0;
}

static int ends_with(const char *s, const char *t) { size_t a = strlen(s), b = strlen(t); return a >= b && !strcmp(s + a - b, t); }

/* the scan behind gb_libscan; files / fallback = the index files read, and how many of them are rocBLAS "_fallback_" files */
static int scan_x(int lib, const char *lib_dir, const char *gfx, int *n_kernels, int *n_mx, int *files, int *fallback, char *why, size_t wn)
{
    char dir[PATH_MAX], path[PATH_MAX + 256];
    const char *env = getenv("ROCBLAS_TENSILE_LIBPATH");
    DIR *d;
    struct dirent *e;
    nameset ns;
    int nf = 0, nfb = 0, bad = 0, zerr = 0;
    memset(&ns, 0, sizeof ns);
    *n_kernels = *n_mx = *files = *fallback = 0;
    if (why && wn) why[0] = 0;
    if (!gfx || strncmp(gfx, "gfx", 3) || strlen(gfx) > 16 || strchr(gfx, '/')) { if (why && wn) snprintf(why, wn, "the card's gfx id is not known"); return -1; }
    if (lib == GB_LIB_ROCBLAS && env && *env) snprintf(dir, sizeof dir, "%s", env);
    else if (!lib_dir || !*lib_dir) { if (why && wn) snprintf(why, wn, "the library's folder is not known"); return -1; }
    else if (lib == GB_LIB_ROCBLAS) snprintf(dir, sizeof dir, "%s/rocblas/library", lib_dir);
    else if (lib == GB_LIB_HIPBLASLT) snprintf(dir, sizeof dir, "%s/hipblaslt/library/%s", lib_dir, gfx);
    else { if (why && wn) snprintf(why, wn, "unknown library"); return -1; }
    if (!(d = opendir(dir))) { if (why && wn) snprintf(why, wn, "no kernel folder %.200s", dir); return -1; }
    while ((e = readdir(d))) {
        const char *f = e->d_name;
        unsigned char *b, *z = NULL;
        size_t bl, zl;
        if (lib == GB_LIB_ROCBLAS) {
            if (strncmp(f, "TensileLibrary_Type_HH", 22) || !ends_with(f, ".dat") || !name_has_gfx(f, gfx)) continue;
        } else if (!strstr(f, "HH_HPA") || !ends_with(f, ".dat.zlib")) continue;
        snprintf(path, sizeof path, "%s/%s", dir, f);
        if (!(b = read_all(path, &bl))) { bad = 1; continue; }
        if (lib == GB_LIB_HIPBLASLT) {
            int ze;
            z = inflate_all(b, bl, &zl, &ze);
            free(b);
            if (!z) { if (ze == 1) zerr = 1; bad = 1; continue; }
            b = z; bl = zl;
        }
        if (scan_names(b, bl, &ns)) { free(b); bad = 1; break; }
        free(b);
        nf++;
        if (strstr(f, "_fallback_")) nfb++;
    }
    closedir(d);
    if (zerr) { set_free(&ns); if (why && wn) snprintf(why, wn, "zlib is not installed (it reads hipBLASLt's index files)"); return -1; }
    if (bad) { set_free(&ns); if (why && wn) snprintf(why, wn, "an index file in %.200s could not be read", dir); return -1; }
    if (!nf || !ns.n) { set_free(&ns); if (why && wn) snprintf(why, wn, "no FP16 kernel file for %s in %.200s", gfx, dir); return -1; }
    *n_kernels = (int)ns.n;
    *n_mx = ns.mx;
    *files = nf;
    *fallback = nfb;
    set_free(&ns);
    return 0;
}

int gb_libscan(int lib, const char *lib_dir, const char *gfx, int *n_kernels, int *n_mx, char *why, size_t wn)
{
    int k = 0, m = 0, f, fb, rc = scan_x(lib, lib_dir, gfx, &k, &m, &f, &fb, why, wn);
    if (n_kernels) *n_kernels = k;
    if (n_mx) *n_mx = m;
    return rc;
}

void gb_libscan_note(const char *blas, const char *blas_dir, const char *lt_dir, const char *gfx, char *out, size_t on)
{
    int k, m, f, fb, lk, lm;
    char why[260];
    size_t l;
    if (!out || !on) return;
    out[0] = 0;
    if (!blas || !*blas || !gfx || !*gfx) return;
    /* said only when every FP16 index file for the card is a generic fallback file and no kernel in them uses the matrix units: what
       the text claims ("only generic fallback kernels"). A card whose rocBLAS has tuned kernels without matrix units (one with no matrix
       units at all) gets no line */
    if (scan_x(GB_LIB_ROCBLAS, blas_dir, gfx, &k, &m, &f, &fb, why, sizeof why) || k <= 0 || m > 0 || fb != f) return;
    snprintf(out, on, GB_LIBSCAN_NO_MX_FMT, blas, gfx);
    if (lt_dir && *lt_dir && !gb_libscan(GB_LIB_HIPBLASLT, lt_dir, gfx, &lk, &lm, why, sizeof why) && lm > 0) {
        l = strlen(out);
        snprintf(out + l, on - l, "%s", GB_LIBSCAN_LT_HAS);
    }
}

#else   /* not 64-bit Linux: cannot tell */
int gb_libscan_gfx(const char *root, const char *pci, char *gfx, size_t gn) { (void)root; (void)pci; if (gfx && gn) gfx[0] = 0; return -1; }
int gb_libscan_dir_of(const void *addr, char *dir, size_t dn) { (void)addr; if (dir && dn) dir[0] = 0; return -1; }
int gb_libscan(int lib, const char *lib_dir, const char *gfx, int *n_kernels, int *n_mx, char *why, size_t wn)
{
    (void)lib; (void)lib_dir; (void)gfx;
    if (n_kernels) *n_kernels = 0;
    if (n_mx) *n_mx = 0;
    if (why && wn) snprintf(why, wn, "64-bit Linux only");
    return -1;
}
void gb_libscan_note(const char *blas, const char *blas_dir, const char *lt_dir, const char *gfx, char *out, size_t on)
{
    (void)blas; (void)blas_dir; (void)lt_dir; (void)gfx;
    if (out && on) out[0] = 0;
}
#endif
