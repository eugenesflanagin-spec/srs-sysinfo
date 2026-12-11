/* gpu_rocm.c - ROCm (HIP and OpenCL) on an RDNA4 card (SRS 4.0, owner 2026-12-09; HIP too since 2026-12-10, after ROCm's HIP hung
 * the owner's RX 9070 XT while ROCm's OpenCL had been left out): the detection, the user's choice, the warning text and the report lines. Self-contained (no back end, no OpenCL / Vulkan call), so every program and test that links bench_gpuburn.c,
 * bench_gpucompare.c, gpu_backend.c or gpuburn_cl.c can link it alone. Declared in gpu_backend.h.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_backend.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- 4.0: ROCm (HIP and OpenCL) on RDNA4 */
static int g_rocm_choice = GB_ROCM_ASK;

static int ci_has(const char *s, const char *w)
{
    size_t n = strlen(w), i, k;
    if (!s) return 0;
    for (i = 0; s[i]; i++) {
        for (k = 0; k < n && s[i + k]; k++) {
            char a = s[i + k], b = w[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (k == n) return 1;
    }
    return 0;
}

/* a gfx id in the text: "gfx" + digits (or "gfx12-generic") at the start of a word (not inside another word). *is12 = it is gfx12xx
   (gfx1200, gfx1201, gfx12-generic). Returns 1 when there is one */
static int gfx_id(const char *s, int *is12)
{
    const char *p = s;
    *is12 = 0;
    if (!s) return 0;
    while ((p = strstr(p, "gfx"))) {
        int word = p == s || !((p[-1] >= 'a' && p[-1] <= 'z') || (p[-1] >= 'A' && p[-1] <= 'Z') || (p[-1] >= '0' && p[-1] <= '9'));
        if (word && p[3] >= '0' && p[3] <= '9') {
            *is12 = p[3] == '1' && p[4] == '2' && ((p[5] >= '0' && p[5] <= '9') || p[5] == '-');
            return 1;
        }
        p += 3;
    }
    return 0;
}

/* strictly "xxxx:xx:xx.x": 4 hex, colon, 2 hex, colon, 2 hex, dot, one digit 0-7 - nothing else reaches a file name */
static int pci_addr_ok(const char *s)
{
    static const char fmt[] = "hhhh:hh:hh.d";
    size_t i;
    if (!s || strlen(s) != sizeof fmt - 1) return 0;
    for (i = 0; fmt[i]; i++) {
        char c = s[i];
        if (fmt[i] == 'h' ? !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) :
            fmt[i] == 'd' ? !(c >= '0' && c <= '7') : c != fmt[i]) return 0;
    }
    return 1;
}

int gb_rocm_gc_major(const char *root, const char *pci)
{
    char path[400], b[16] = "";
    FILE *f;
    if (!pci_addr_ok(pci)) return -1;
    snprintf(path, sizeof path, "%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0/major", root ? root : "", pci);
    if (!(f = fopen(path, "r"))) return -1;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    return b[0] >= '0' && b[0] <= '9' ? atoi(b) : -1;
}

/* one line of <root>/sys/bus/pci/devices/<pci>/<what> into b ("" when it cannot be read) */
static void pci_attr(const char *root, const char *pci, const char *what, char *b, size_t n)
{
    char path[400];
    FILE *f;
    b[0] = 0;
    if (!pci_addr_ok(pci)) return;
    snprintf(path, sizeof path, "%s/sys/bus/pci/devices/%s/%s", root ? root : "", pci, what);
    if (!(f = fopen(path, "r"))) return;
    if (!fgets(b, (int)n, f)) b[0] = 0;
    fclose(f);
    b[strcspn(b, "\n")] = 0;
}

/* one card: the kernel's GC major decides (12 = RDNA4); without it, a card that is not AMD's (its vendor file says another vendor) is not
   it, and anything else (AMD's, or nothing readable) counts as RDNA4: fail safe */
static int card_rdna4(const char *root, const char *pci)
{
    char v[32];
    int gc = gb_rocm_gc_major(root, pci);
    if (gc >= 0) return gc == 12;
    pci_attr(root, pci, "vendor", v, sizeof v);
    return !(v[0] && strcmp(v, "0x1002"));
}

/* the whole-PC scan: 1 = some AMD display controller is RDNA4 or cannot be told (fail safe); where (may be NULL) = which, in words (the
   first one found); ncards (may be NULL) = how many AMD display controllers (and devices that cannot be read) the PC has. Without where
   and ncards the scan stops at the first hit */
static int scan_any(char *where, size_t wn, int *ncards)
{
    const char *root = gb_rocm_sysfs_root();
    char path[400], cls[32], ven[32];
    DIR *d;
    struct dirent *e;
    int hit = 0, seen = 0, cards = 0;
    if (where && wn) where[0] = 0;
    if (ncards) *ncards = 0;
    snprintf(path, sizeof path, "%s/sys/bus/pci/devices", root);
    if (!(d = opendir(path))) return 1;   /* cannot look: fail safe */
    while ((e = readdir(d))) {
        int h;
        if (hit && !where && !ncards) break;
        if (!pci_addr_ok(e->d_name)) continue;
        seen++;
        pci_attr(root, e->d_name, "class", cls, sizeof cls);
        pci_attr(root, e->d_name, "vendor", ven, sizeof ven);
        if (!cls[0] || !ven[0]) {   /* (fix round 2, R-3) a device that cannot be read: fail safe */
            cards++;
            if (!hit && where && wn) snprintf(where, wn, "the PCI device %s (it cannot be read, so it counts as RDNA4)", e->d_name);
            hit = 1;
            continue;
        }
        if (strncmp(cls, "0x03", 4) || strcmp(ven, "0x1002")) continue;   /* AMD display controllers only */
        cards++;
        if ((h = card_rdna4(root, e->d_name)) && !hit && where && wn) {
            if (gb_rocm_gc_major(root, e->d_name) == 12) snprintf(where, wn, "the card at PCI %s (RDNA4)", e->d_name);
            else snprintf(where, wn, "the AMD card at PCI %s (its generation cannot be read, so it counts as RDNA4)", e->d_name);
        }
        hit |= h;
    }
    closedir(d);
    if (ncards) *ncards = cards;
    return hit || !seen;   /* (R-3) a PCI folder with no device in it cannot be told either: fail safe */
}

int gb_rocm_card_rdna4(const char *pci)
{
    if (pci && *pci) return card_rdna4(gb_rocm_sysfs_root(), pci);
    return scan_any(NULL, 0, NULL);
}

int gb_rocm_any_rdna4(void) { return scan_any(NULL, 0, NULL); }

int gb_rocm_hip_rdna4(const char *pci, const char *dev_name)
{
    /* HIP is ROCm by definition: the same rule as ROCm's OpenCL platform, the PCI address's GC major first */
    return gb_rocm_rdna4_match("ROCm HIP", "", "", dev_name, dev_name, gb_rocm_gc_major(gb_rocm_sysfs_root(), pci));
}

const char *gb_rocm_sysfs_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    return t && !strcmp(t, "1") && r && r[0] == '/' ? r : "";
}

static int g_rocm_pending;
int gb_rocm_pending(void) { return g_rocm_pending; }
void gb_rocm_pending_set(int v) { g_rocm_pending = v; }

int gb_rocm_platform(const char *pn, const char *pv, const char *pver)
{
    if (!pn) pn = "";
    if (!pv) pv = "";
    if (!pver) pver = "";
    if (ci_has(pn, "rusticl") || ci_has(pn, "clover") || ci_has(pn, "pocl") || ci_has(pn, "portable") || ci_has(pv, "mesa")) return 0;
    return ci_has(pn, "amd accelerated parallel processing") || ci_has(pn, "rocm") || ci_has(pver, "amd-app");
}

int gb_rocm_rdna4_match(const char *pn, const char *pv, const char *pver, const char *dn, const char *board, int gc_major)
{
    int rocm, id, is12;
    if (!pn) pn = "";
    if (!pv) pv = "";
    if (!pver) pver = "";
    if (!dn) dn = "";
    if (!board) board = "";
    /* the platform: AMD's own runtime (rocclr: "AMD Accelerated Parallel Processing", version "... AMD-APP ..."). Mesa's Rusticl and
       Clover, PoCL, NVIDIA and Intel are never it, whatever the device is */
    if (ci_has(pn, "rusticl") || ci_has(pn, "clover") || ci_has(pn, "pocl") || ci_has(pn, "portable") || ci_has(pv, "mesa")) return 0;
    rocm = ci_has(pn, "amd accelerated parallel processing") || ci_has(pn, "rocm") || ci_has(pver, "amd-app");
    if (!rocm) return 0;
    if (gc_major >= 0) return gc_major == 12;   /* the kernel's own word */
    if (ci_has(board, "rx 9070") || ci_has(board, "rx 9060") || ci_has(board, "r9700") || ci_has(board, "r9600")) return 1;
    id = gfx_id(dn, &is12);
    if (id) return is12;
    /* ROCm platform, no kernel word, a name that is not a gfx id: cannot be told from RDNA4 - warn */
    return 1;
}

void gb_rocm_choice_set(int c) { g_rocm_choice = c == GB_ROCM_ALLOW || c == GB_ROCM_AVOID ? c : GB_ROCM_ASK; }
int gb_rocm_choice(void) { return g_rocm_choice; }
const char *gb_rocm_flag_allow(void) { return "--allow-rocm-rdna4"; }
const char *gb_rocm_flag_skip(void) { return "--skip-rocm-rdna4"; }
int gb_rocm_flag(const char *a)
{
    if (!a) return -1;
    if (!strcmp(a, "--allow-rocm-rdna4") || !strcmp(a, "--allow-rocm-opencl-rdna4")) return GB_ROCM_ALLOW;   /* the 4.0 pre-release name still works */
    if (!strcmp(a, "--skip-rocm-rdna4") || !strcmp(a, "--skip-rocm-opencl-rdna4")) return GB_ROCM_AVOID;
    return -1;
}

const char *gb_rocm_warning(void)
{
    static _Thread_local char b[900];
    char where[200];
    int cards = 0;
    /* (fix round 3, F-1) ROCm starts on every AMD card in the PC: name the RDNA4 card it would reach, whichever card is tested.
       (fix round 5, M-4) "also" only when the PC has more than one AMD display controller: on a one-card PC that card is the tested one */
    scan_any(where, sizeof where, &cards);
    snprintf(b, sizeof b, "On RDNA4 cards (Radeon RX 9000), ROCm compute has hung the GPU and caused a full GPU reset on the author's PC (the screen "
             "goes black for a moment and what is in video memory is lost). The Vulkan back end runs the same work safely on these cards.%s%s%s "
             "Skip ROCm (HIP and OpenCL) for this run, or carry on with it?",
             !where[0] ? "" : cards > 1 ? " ROCm starts on every AMD card in the PC, so it would also start on " : " ROCm would start on ",
             where, where[0] ? "." : "");
    return b;
}

/* (fix round 5, M-2) the line names the RDNA4 card that caused the question (on a mixed PC the tested card can be an older one); the
   card clause comes last but one, so a reader that cuts the line keeps "used / not used, by the user's choice" */
const char *gb_rocm_report_line(int choice)
{
    static _Thread_local char b[400];
    char where[200];
    if (choice != GB_ROCM_ALLOW && choice != GB_ROCM_AVOID) return "";
    scan_any(where, sizeof where, NULL);
    if (choice == GB_ROCM_ALLOW)
        snprintf(b, sizeof b, "ROCm (HIP and OpenCL) was used by the user's choice (it has hung the GPU on the author's PC before)%s%s",
                 where[0] ? "; asked because of " : "; asked because of an RDNA4 card", where);
    else
        snprintf(b, sizeof b, "ROCm (HIP and OpenCL) was not used, by the user's choice; Vulkan (and another OpenCL platform, where there is one) was used instead%s%s",
                 where[0] ? "; asked because of " : "; asked because of an RDNA4 card", where);
    return b;
}

const char *gb_rocm_refusal(void)
{
    static _Thread_local char b[1400];
    snprintf(b, sizeof b, "%s\nNot started. To carry on with ROCm pass %s; to skip ROCm (HIP and OpenCL) pass %s (the Vulkan back end is used instead).",
             gb_rocm_warning(), gb_rocm_flag_allow(), gb_rocm_flag_skip());
    return b;
}
