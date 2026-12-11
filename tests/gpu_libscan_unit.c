/* tests/gpu_libscan_unit.c - 4.1: the FP16 vendor library's kernel files (gpu_libscan.c, see gpu_libscan.h): made-up rocBLAS / hipBLASLt
 * folders -> exact counts and the line under the column. No GPU runtime, no real library folder is needed (this PC's own rocBLAS /
 * hipBLASLt folders, when there, are only read and their counts printed as information at the end; they decide nothing).
 *   gpu-libscan-unit SRCDIR SCRATCHDIR      (make test-rocm passes them)
 * Fixtures: SRCDIR/tests/gpu_libscan_fixtures (a made-up /sys tree with the GC versions of three cards; a rocBLAS index in text form).
 * The MessagePack and zlib index files are written here into SCRATCHDIR (zlib through dlopen, as gpu_libscan.c reads them).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gpu_libscan.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); putchar('\n'); } while (0)

static char scratch[1024];

static void mkdirs(const char *p)
{
    char b[2048], *s;
    snprintf(b, sizeof b, "%s", p);
    for (s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; }
    mkdir(b, 0755);
}

/* ---------------------------------------------------------------- a made-up Tensile index, MessagePack as rocBLAS / hipBLASLt write it */
typedef struct { unsigned char *b; size_t n, cap; } buf;
static void put(buf *o, const void *p, size_t n)
{
    if (o->n + n > o->cap) { o->cap = (o->n + n) * 2 + 256; o->b = realloc(o->b, o->cap); }
    memcpy(o->b + o->n, p, n);
    o->n += n;
}
static void put1(buf *o, unsigned c) { unsigned char x = (unsigned char)c; put(o, &x, 1); }
/* a string with the shortest MessagePack header (fixstr / str8 / str16), or str16 always when wide */
static void put_str(buf *o, const char *s, int wide)
{
    size_t l = strlen(s);
    if (!wide && l < 32) put1(o, 0xa0 | (unsigned)l);
    else if (!wide && l < 256) { put1(o, 0xd9); put1(o, (unsigned)l); }
    else { put1(o, 0xda); put1(o, (unsigned)(l >> 8)); put1(o, (unsigned)(l & 255)); }
    put(o, s, l);
}
/* names[] -> {"solutions": [{"name": n, "kind": 65}, ...]}; the fixint 65 ('A') right after a name tests that the length in front is
   used (a scan to the first non-name byte would read "...A") */
static buf index_of(const char *const *names, int wide)
{
    buf o = { 0 };
    int i, n = 0;
    while (names[n]) n++;
    put1(&o, 0x81); put_str(&o, "solutions", 0); put1(&o, 0x90 | (unsigned)(n & 15));
    for (i = 0; i < n; i++) { put1(&o, 0x82); put_str(&o, "name", 0); put_str(&o, names[i], wide); put_str(&o, "kind", 0); put1(&o, 65); }
    return o;
}

static int write_file(const char *dir, const char *name, const void *p, size_t n)
{
    char path[2048];
    FILE *f;
    mkdirs(dir);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!(f = fopen(path, "wb"))) return -1;
    fwrite(p, 1, n, f);
    fclose(f);
    return 0;
}

static void write_index(const char *dir, const char *name, const char *const *names, int wide)
{
    buf o = index_of(names, wide);
    write_file(dir, name, o.b, o.n);
    free(o.b);
}

/* hipBLASLt's files are zlib streams */
static int write_zindex(const char *dir, const char *name, const char *const *names)
{
    static int (*cmp)(unsigned char *, unsigned long *, const unsigned char *, unsigned long);
    buf o = index_of(names, 1);
    unsigned long zl = o.n + o.n / 10 + 64;
    unsigned char *z = malloc(zl);
    int rc = -1;
    if (!cmp) {
        void *h = dlopen("libz.so.1", RTLD_NOW);
        if (!h) h = dlopen("libz.so", RTLD_NOW);
        if (h) *(void **)&cmp = dlsym(h, "compress");
    }
    if (cmp && z && !cmp(z, &zl, o.b, o.n)) rc = write_file(dir, name, z, zl);
    free(z); free(o.b);
    return rc;
}

static const char *at(const char *sub) { static char p[4][1100]; static int k; k = (k + 1) & 3; snprintf(p[k], sizeof p[k], "%s/%s", scratch, sub); return p[k]; }

/* the names: a fallback kernel (vector units only: "_MIAV0" has no digit after "_MI"), its twin, a tuned matrix-unit one */
#define FB1 "Cijk_Ailk_Bljk_HB_GB_MT64x128x8_SN_1LDSB0_ABV0_FMA_MIAV0_MDA2_TT4_8_WG16_16_1_WGM8"
#define FB2 "Cijk_Ailk_Bljk_HB_GB_MT64x64x8_SN_1LDSB0_ABV0_FMA_MIAV0_MDA2_TT4_4_WG16_16_1_WGM8"
#define FB3 "Cijk_Alik_Bljk_HBH_GB_MT32x32x8_SN_FMA_MIAV0_TT2_2_WG16_16_1"
#define MX1 "Cijk_Ailk_Bljk_HHS_BH_GB_MT128x128x16_MI16x16x16x1_SN_1LDSB0_MIAV1_TT4_64_WG32_4_1_WGM4"
#define MX2 "Cijk_Ailk_Bljk_HHS_BH_MT64x64x32_MI16x16x1_SN_MIAV1_TT2_32_WG32_4_1"
#define MX3 "Cijk_Alik_Bljk_HHS_BH_MT128x64x32_MI16x16x1_SN_MIAV1_TT4_32_WG32_4_1"

int main(int argc, char **argv)
{
    char src[1024], gfx[32], why[300], note[320], exp[400], dir[1100];
    int k, m;
    if (argc < 3) { fprintf(stderr, "usage: %s SRCDIR SCRATCHDIR\n", argv[0]); return 2; }
    snprintf(src, sizeof src, "%s/tests/gpu_libscan_fixtures", argv[1]);
    snprintf(scratch, sizeof scratch, "%s", argv[2]);
    if (scratch[0] != '/') { char cwd[512]; if (getcwd(cwd, sizeof cwd)) snprintf(scratch, sizeof scratch, "%s/%s", cwd, argv[2]); }
    { char cmd[1200]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch); if (strstr(scratch, "libscan")) { if (system(cmd)) {} } }
    mkdirs(scratch);
    unsetenv("ROCBLAS_TENSILE_LIBPATH");
    unsetenv("SRS_TEST_LIBSCAN_NO_ZLIB");

    puts("== the card's gfx id: KFD's topology (the id ROCm uses), else the kernel's IP discovery for graphics core 12 (a made-up /sys)");
    { char root[1100]; snprintf(root, sizeof root, "%s/sys", src);
      CHECK(!gb_libscan_gfx(root, "0000:03:00.0", gfx, sizeof gfx) && !strcmp(gfx, "gfx1201"), "KFD node: domain 0, location_id 768 (03:00.0), gfx_target_version 120001 -> gfx1201 (%s)", gfx);
      CHECK(!gb_libscan_gfx(root, "0000:06:00.0", gfx, sizeof gfx) && !strcmp(gfx, "gfx1101"), "KFD says 110001 where IP discovery says 11.0.3: KFD wins -> gfx1101 (%s)", gfx);
      CHECK(!gb_libscan_gfx(root, "0000:07:00.0", gfx, sizeof gfx) && !strcmp(gfx, "gfx1200"), "no KFD node, IP discovery GC 12.0.0 -> gfx1200 (%s)", gfx);
      CHECK(gb_libscan_gfx(root, "0000:04:00.0", gfx, sizeof gfx) == -1 && !gfx[0], "no KFD node, IP discovery GC 9.0.10 (not core 12): unknown, never spelled from the IP version");
      CHECK(gb_libscan_gfx(root, "0000:05:00.0", gfx, sizeof gfx) == -1 && !gfx[0], "no KFD node, no revision file: unknown (-1, empty)");
      CHECK(gb_libscan_gfx(root, "0000:09:00.0", gfx, sizeof gfx) == -1, "no such card: unknown");
      CHECK(gb_libscan_gfx(root, "../../..", gfx, sizeof gfx) == -1 && gb_libscan_gfx(root, "", gfx, sizeof gfx) == -1 && gb_libscan_gfx(root, NULL, gfx, sizeof gfx) == -1,
            "a PCI address that is not one (../../.., empty, NULL): refused"); }

    puts("== the folder of a loaded library (dladdr)");
    CHECK(!gb_libscan_dir_of((const void *)&fopen, dir, sizeof dir) && dir[0] == '/' && !strstr(dir, "libc"), "fopen -> its library's folder (%s)", dir);
    { int on_stack = 0; CHECK(gb_libscan_dir_of(&on_stack, dir, sizeof dir) == -1 && !dir[0], "an address in no library: unknown"); }
    CHECK(gb_libscan_dir_of(NULL, dir, sizeof dir) == -1, "NULL: unknown");

    puts("== rocBLAS with only generic fallback kernels for gfx1201 (MessagePack index files, as rocBLAS 10.2 ships them)");
    {   const char *const hh[] = { FB1, FB2, FB1, NULL }, *const hhpa[] = { FB2, FB3, NULL }, *const ss[] = { MX1, NULL }, *const lt[] = { MX2, MX3, FB3, NULL }, *const lt_other[] = { MX1, NULL };
        write_index(at("fb/rocblas/library"), "TensileLibrary_Type_HH_Contraction_l_Ailk_Bljk_Cijk_Dijk_fallback_gfx1201.dat", hh, 1);
        write_index(at("fb/rocblas/library"), "TensileLibrary_Type_HH_HPA_Contraction_l_Alik_Bljk_Cijk_Dijk_fallback_gfx1201.dat", hhpa, 0);
        /* not counted: another precision (SS), a card whose id only starts the same (gfx12010), the lazy index, the code objects */
        write_index(at("fb/rocblas/library"), "TensileLibrary_Type_SS_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx1201.dat", ss, 1);
        write_index(at("fb/rocblas/library"), "TensileLibrary_Type_HH_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx12010.dat", ss, 1);
        write_index(at("fb/rocblas/library"), "TensileLibrary_lazy_gfx1201.dat", ss, 1);
        write_index(at("fb/rocblas/library"), "TensileLibrary_Type_HH_Contraction_l_Ailk_Bljk_Cijk_Dijk_fallback_gfx1201.hsaco", ss, 1);
        CHECK(!gb_libscan(GB_LIB_ROCBLAS, at("fb"), "gfx1201", &k, &m, why, sizeof why) && k == 3 && m == 0,
              "rocBLAS gfx1201: 3 different kernels (a name seen twice counts once; str8 and str16 headers), 0 use the matrix units (k %d, mx %d %s)", k, m, why);
        CHECK(gb_libscan(GB_LIB_ROCBLAS, at("fb"), "gfx1100", &k, &m, why, sizeof why) == -1 && k == 0 && strstr(why, "no FP16 kernel file for gfx1100"),
              "rocBLAS gfx1100 (no file for it here): cannot tell (%s)", why);
        CHECK(gb_libscan(GB_LIB_ROCBLAS, at("none"), "gfx1201", &k, &m, why, sizeof why) == -1 && strstr(why, "no kernel folder"), "a missing folder: cannot tell (%s)", why);
        CHECK(gb_libscan(GB_LIB_ROCBLAS, at("fb"), "../x", &k, &m, why, sizeof why) == -1 && gb_libscan(GB_LIB_ROCBLAS, "", "gfx1201", &k, &m, why, sizeof why) == -1,
              "no gfx id / no folder: cannot tell");

        gb_libscan_note("rocBLAS", at("fb"), at("fb"), "gfx1201", note, sizeof note);
        snprintf(exp, sizeof exp, GB_LIBSCAN_NO_MX_FMT, "rocBLAS", "gfx1201");
        CHECK(!strcmp(note, exp), "the line, without hipBLASLt on disk: \"%s\"", note);

        CHECK(write_zindex(at("fb/hipblaslt/library/gfx1201"), "TensileLibrary_HH_HH_HA_UA_Type_HH_HPA_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx1201.dat.zlib", lt) == 0
              && write_zindex(at("fb/hipblaslt/library/gfx1201"), "TensileLibrary_BB_BB_HA_UA_Type_BB_HPA_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx1201.dat.zlib", lt_other) == 0,
              "(a made-up hipBLASLt folder written, zlib-compressed)");
        CHECK(!gb_libscan(GB_LIB_HIPBLASLT, at("fb"), "gfx1201", &k, &m, why, sizeof why) && k == 3 && m == 2,
              "hipBLASLt gfx1201: 3 kernels in its *HH_HPA*.dat.zlib file, 2 with a matrix-instruction tag (_MI16x16x1); BB not counted (k %d, mx %d %s)", k, m, why);
        gb_libscan_note("rocBLAS", at("fb"), at("fb"), "gfx1201", note, sizeof note);
        snprintf(exp + strlen(exp), sizeof exp - strlen(exp), "%s", GB_LIBSCAN_LT_HAS);
        CHECK(!strcmp(note, exp), "... with hipBLASLt's matrix-unit kernels on disk: \"%s\"", note);
        CHECK(strlen(note) < 320, "the longest line fits gb_info.lib_note (%zu < 320)", strlen(note));
        gb_libscan_note("rocBLAS (under ZLUDA's cuBLAS)", at("fb"), at("fb"), "gfx1201", note, sizeof note);
        CHECK(strstr(note, "rocBLAS (under ZLUDA's cuBLAS) has no matrix-unit kernels for gfx1201") == note && strlen(note) < 320, "... the ZLUDA wording (%zu bytes)", strlen(note));
        gb_libscan_note("rocBLAS", at("fb"), "", "gfx1201", note, sizeof note);
        CHECK(!strstr(note, "hipBLASLt"), "... no hipBLASLt folder given: the first part only");

        setenv("SRS_TESTING", "1", 1); setenv("SRS_TEST_LIBSCAN_NO_ZLIB", "1", 1);
        CHECK(gb_libscan(GB_LIB_HIPBLASLT, at("fb"), "gfx1201", &k, &m, why, sizeof why) == -1 && strstr(why, "zlib is not installed"), "zlib missing: hipBLASLt cannot tell (%s)", why);
        gb_libscan_note("rocBLAS", at("fb"), at("fb"), "gfx1201", note, sizeof note);
        CHECK(strstr(note, "has no matrix-unit kernels") && !strstr(note, "hipBLASLt"), "... the rocBLAS part is still said (plain files), the hipBLASLt part not (never a guess)");
        unsetenv("SRS_TEST_LIBSCAN_NO_ZLIB"); unsetenv("SRS_TESTING");

        CHECK(write_file(at("badz/hipblaslt/library/gfx1201"), "TensileLibrary_HH_HH_HA_UA_Type_HH_HPA_x_gfx1201.dat.zlib", "not zlib at all", 15) == 0
              && gb_libscan(GB_LIB_HIPBLASLT, at("badz"), "gfx1201", &k, &m, why, sizeof why) == -1 && strstr(why, "could not be read"), "a damaged zlib file: cannot tell (%s)", why);

        setenv("ROCBLAS_TENSILE_LIBPATH", at("fb/rocblas/library"), 1);
        CHECK(!gb_libscan(GB_LIB_ROCBLAS, at("elsewhere"), "gfx1201", &k, &m, why, sizeof why) && k == 3, "ROCBLAS_TENSILE_LIBPATH (rocBLAS's own setting) names the kernel folder: it is read instead");
        unsetenv("ROCBLAS_TENSILE_LIBPATH");
    }

    puts("== rocBLAS with tuned matrix-unit kernels (gfx1100), and tuned kernels WITHOUT matrix units (a card that has none, gfx1030)");
    {   const char *const tuned[] = { MX1, FB1, NULL }, *const fbk[] = { FB2, NULL }, *const plain[] = { FB1, FB2, NULL };
        write_index(at("tuned/rocblas/library"), "TensileLibrary_Type_HH_HPA_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx1100.dat", tuned, 1);
        write_index(at("tuned/rocblas/library"), "TensileLibrary_Type_HH_HPA_Contraction_l_Ailk_Bljk_Cijk_Dijk_fallback_gfx1100.dat", fbk, 1);
        write_index(at("tuned/rocblas/library"), "TensileLibrary_Type_HH_Contraction_l_Ailk_Bljk_Cijk_Dijk_gfx1030.dat", plain, 1);
        CHECK(!gb_libscan(GB_LIB_ROCBLAS, at("tuned"), "gfx1100", &k, &m, why, sizeof why) && k == 3 && m == 1, "gfx1100: 3 kernels, 1 matrix-unit (k %d, mx %d)", k, m);
        gb_libscan_note("rocBLAS", at("tuned"), at("tuned"), "gfx1100", note, sizeof note);
        CHECK(!note[0], "gfx1100: it has matrix-unit kernels, so nothing is said");
        CHECK(!gb_libscan(GB_LIB_ROCBLAS, at("tuned"), "gfx1030", &k, &m, why, sizeof why) && k == 2 && m == 0, "gfx1030: 2 kernels, none matrix-unit");
        gb_libscan_note("rocBLAS", at("tuned"), at("tuned"), "gfx1030", note, sizeof note);
        CHECK(!note[0], "gfx1030: tuned (not fallback) files, so \"only generic fallback kernels\" would not be true: nothing is said");
        gb_libscan_note("rocBLAS", at("none"), at("none"), "gfx1201", note, sizeof note);
        CHECK(!note[0], "no rocBLAS folder: nothing is said");
        gb_libscan_note("rocBLAS", at("fb"), at("fb"), "", note, sizeof note);
        CHECK(!note[0], "no gfx id: nothing is said");
    }

    puts("== a rocBLAS index in text form (the fixture): names run to the first byte that cannot be in one");
    {   char lib[1100]; snprintf(lib, sizeof lib, "%s/yaml", src);
        CHECK(!gb_libscan(GB_LIB_ROCBLAS, lib, "gfx1100", &k, &m, why, sizeof why) && k == 3 && m == 2, "3 kernels, 2 matrix-unit; _MIAV0 is not one (k %d, mx %d %s)", k, m, why); }

    puts("== this PC's own libraries (information only; decides nothing)");
    {   char g2[32];
        if (!gb_libscan_gfx("", "0000:03:00.0", g2, sizeof g2)) printf("  info  this PC's card at 0000:03:00.0 (if any): %s\n", g2);
    }
    {   const char *const dirs[] = { "/opt/rocm/lib", NULL };
        const char *const gfxs[] = { "gfx1201", "gfx1100", NULL };
        int i, j;
        unsetenv("ROCBLAS_TENSILE_LIBPATH");
        for (i = 0; dirs[i]; i++)
            for (j = 0; gfxs[j]; j++) {
                int r1 = gb_libscan(GB_LIB_ROCBLAS, dirs[i], gfxs[j], &k, &m, why, sizeof why);
                printf("  info  %s rocBLAS %s: %s", dirs[i], gfxs[j], r1 ? why : "");
                if (!r1) printf("%d FP16 kernels, %d matrix-unit", k, m);
                r1 = gb_libscan(GB_LIB_HIPBLASLT, dirs[i], gfxs[j], &k, &m, why, sizeof why);
                printf("; hipBLASLt: %s", r1 ? why : "");
                if (!r1) printf("%d FP16 (HH_HPA) kernels, %d matrix-unit", k, m);
                gb_libscan_note("rocBLAS", dirs[i], dirs[i], gfxs[j], note, sizeof note);
                printf("\n        line: \"%s\"\n", note);
            }
    }
    printf("gpu-libscan-unit: %s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
