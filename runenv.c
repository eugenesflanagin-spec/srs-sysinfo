/* runenv.c - is SRS running in a virtual machine, and / or inside a Flatpak or Snap sandbox? (see runenv.h)
 *
 * Virtual machine, three independent signs (any one is enough; together they give the name):
 *   1. /proc/cpuinfo has the "hypervisor" flag (x86: CPUID leaf 1, ECX bit 31, which real CPUs never set).
 *   2. x86 only: CPUID leaf 0x40000000 returns the hypervisor's 12-character signature ("KVMKVMKVM", "VMwareVMware",
 *      "Microsoft Hv", ...). The leaf is only read when sign 1's CPUID bit is set: on a real CPU it returns leftovers.
 *   3. /sys/class/dmi/id/sys_vendor + product_name name a virtual machine ("QEMU Standard PC ...", "VMware, Inc.
 *      VMware Virtual Platform", "innotek GmbH VirtualBox", "Microsoft Corporation Virtual Machine", "Xen HVM domU").
 *      Vendor and product are matched together where the vendor also makes real PCs (Microsoft: Surface).
 *   Which signatures and names: the ones systemd's virt.c checks (read as a reference; SRS's own table and code).
 *
 * Sandbox:
 *   Flatpak  the file /.flatpak-info exists (Flatpak creates it in every sandbox). The FLATPAK_ID variable alone is
 *            not trusted: a program started from a Flatpak app's terminal can inherit it.
 *   Snap     SNAP and SNAP_NAME are set AND this program's own file is inside $SNAP (the variables alone leak into
 *            programs started from a snap's terminal). meta/snap.yaml says "confinement: classic" for a snap that is
 *            not sandboxed; that one is named but has no limits.
 *
 * Everything is read-only. Tests: with SRS_TESTING=1, SRS_TEST_RUNENV_ROOT names a folder that stands for "/" (proc/cpuinfo,
 * sys/class/dmi/id/..., .flatpak-info, cpuid-hv = the CPUID signature, environ = NAME=value lines read instead of
 * the real environment, exe = this program's path); with it set nothing of the real system is looked at
 * (tests/runenv-test.sh; tests/burner-try-test.sh checks SRS Burner inside a made-up sandbox and virtual machine).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
 */
#define _GNU_SOURCE   /* strcasestr, getline */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#include "runenv.h"

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#define RUNENV_X86 1
#endif

/* the made-up "/" of a test: only with SRS_TESTING=1 beside it, so a stray SRS_TEST_RUNENV_ROOT in somebody's
   environment cannot make SRS report a made-up machine. SRS_TEST_RUNENV_ROOT is a TEST SWITCH (tests/runenv-test.sh,
   tests/burner-try-test.sh), listed with the other test switches in docs/CLI-REFERENCE.md; without SRS_TESTING=1 it
   is ignored on purpose (no behaviour depends on it then) */
static const char *test_root(void)
{
    const char *r = getenv("SRS_TEST_RUNENV_ROOT"), *t = getenv("SRS_TESTING");
    return r && *r && t && !strcmp(t, "1") ? r : NULL;
}

/* first line of <root>/<path>, trimmed; 1 when read */
static int rd1(const char *path, char *buf, size_t sz)
{
    char full[1200];
    const char *r = test_root();
    FILE *f;
    size_t l;
    buf[0] = 0;
    snprintf(full, sizeof full, "%s%s", r ? r : "", path);
    if (!(f = fopen(full, "r"))) return 0;
    if (!fgets(buf, (int)sz, f)) buf[0] = 0;
    fclose(f);
    l = strlen(buf);
    while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r' || buf[l - 1] == ' ' || buf[l - 1] == '\t')) buf[--l] = 0;
    return 1;
}

static int exists(const char *path)
{
    char full[1200];
    const char *r = test_root();
    snprintf(full, sizeof full, "%s%s", r ? r : "", path);
    return access(full, F_OK) == 0;
}

/* "key<sep>value" line of a small text file -> value (trimmed, quotes dropped); 1 when found */
static int file_key(const char *path, const char *key, char sep, char *out, size_t sz)
{
    char full[1200], line[600];
    const char *r = test_root();
    size_t kl = strlen(key);
    FILE *f;
    int found = 0;
    out[0] = 0;
    snprintf(full, sizeof full, "%s%s", r ? r : "", path);
    if (!(f = fopen(full, "r"))) return 0;
    while (!found && fgets(line, sizeof line, f)) {
        char *p = line, *v;
        size_t l;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, kl)) continue;
        v = p + kl;
        while (*v == ' ' || *v == '\t') v++;
        if (*v != sep) continue;
        v++;
        while (*v == ' ' || *v == '\t' || *v == '"' || *v == '\'') v++;
        l = strlen(v);
        while (l && strchr("\n\r \t\"'", v[l - 1])) v[--l] = 0;
        snprintf(out, sz, "%s", v);
        found = 1;
    }
    fclose(f);
    return found;
}

/* an environment variable; in a test it comes from <root>/environ, never from the real environment */
static const char *env(const char *name, char *buf, size_t sz)
{
    const char *v;
    if (test_root()) return file_key("/environ", name, '=', buf, sz) && *buf ? buf : NULL;
    v = getenv(name);
    if (!v || !*v) return NULL;
    snprintf(buf, sz, "%s", v);
    return buf;
}

/* /proc/cpuinfo: does the first "flags" line have the word "hypervisor"? */
static int cpuinfo_hv_flag(void)
{
    char full[1200], *line = NULL;
    const char *r = test_root();
    size_t cap = 0;
    FILE *f;
    int hv = 0;
    snprintf(full, sizeof full, "%s/proc/cpuinfo", r ? r : "");
    if (!(f = fopen(full, "r"))) return 0;
    while (getline(&line, &cap, f) > 0) {
        const char *p;
        if (strncmp(line, "flags", 5) && strncmp(line, "Features", 8)) continue;
        for (p = strstr(line, "hypervisor"); p; p = strstr(p + 1, "hypervisor"))
            if ((p == line || p[-1] == ' ' || p[-1] == '\t' || p[-1] == ':') && (p[10] == ' ' || p[10] == '\n' || p[10] == 0)) { hv = 1; break; }
        break;   /* every CPU has the same flag; one line is enough */
    }
    free(line);
    fclose(f);
    return hv;
}

/* the hypervisor's CPUID signature (x86), "" when there is none */
static void cpuid_hv(char *out, size_t sz)
{
    out[0] = 0;
    if (test_root()) { rd1("/cpuid-hv", out, sz); return; }
#ifdef RUNENV_X86
    {
        unsigned a = 0, b = 0, c = 0, d = 0;
        char sig[13];
        int i;
        if (!__get_cpuid(1, &a, &b, &c, &d) || !(c & (1u << 31))) return;   /* no hypervisor bit: the leaf means nothing */
        __cpuid(0x40000000, a, b, c, d);
        memcpy(sig, &b, 4); memcpy(sig + 4, &c, 4); memcpy(sig + 8, &d, 4);
        sig[12] = 0;
        for (i = 0; i < 12 && sig[i]; i++) if (sig[i] < 32 || sig[i] > 126) return;   /* not text: ignore */
        snprintf(out, sz, "%s", sig);
    }
#endif
}

/* CPUID signature -> name in plain words (NULL unknown: shown as "unknown kind, signature ...").
   The signatures are the ones systemd's detect_vm_cpuid() lists (src/basic/virt.c; checked against it 2026-11-24),
   plus VirtualBox's own "VBoxVBoxVBox" (shown when its paravirtualisation interface is not set to KVM or Hyper-V). */
static const char *cpuid_name(const char *sig)
{
    static const struct { const char *sig, *name; } t[] = {
        { "KVMKVMKVM", "KVM" }, { "Linux KVM Hv", "KVM" }, { "TCGTCGTCGTCG", "QEMU (emulated processor)" },
        { "VMwareVMware", "VMware" }, { "Microsoft Hv", "Microsoft Hyper-V" }, { "XenVMMXenVMM", "Xen" },
        { "VBoxVBoxVBox", "VirtualBox" }, { "bhyve bhyve", "bhyve" }, { "ACRNACRNACRN", "ACRN" }, { "QNXQVMBSQG", "QNX Hypervisor" },
        { "SRESRESRESRE", "LMHS SRE" }, { "Apple VZ", "Apple Virtualization" }, { NULL, NULL } };
    int i;
    for (i = 0; t[i].sig; i++) if (!strncmp(sig, t[i].sig, strlen(t[i].sig))) return t[i].name;
    return NULL;
}

/* DMI system vendor + product -> name (NULL: a real PC as far as DMI says).
   product NULL = the vendor alone is enough (it makes no real PCs). *cloud = 1 for a hosting service: its machines
   run on somebody's hypervisor, which the CPUID signature then names ("Amazon EC2 on KVM"). */
static const char *dmi_name(const char *vendor, const char *product, int *cloud)
{
    static const struct { const char *vendor, *product, *name; int cloud; } t[] = {
        { "QEMU", NULL, "QEMU", 0 },
        { "VMware", NULL, "VMware", 0 },
        { "innotek GmbH", "VirtualBox", "VirtualBox", 0 },
        { "Oracle Corporation", "VirtualBox", "VirtualBox", 0 },
        { "Microsoft Corporation", "Virtual Machine", "Microsoft Hyper-V", 0 },
        { "Xen", NULL, "Xen", 0 },
        { "Parallels", NULL, "Parallels", 0 },
        { "Bochs", NULL, "Bochs", 0 },
        { "BHYVE", NULL, "bhyve", 0 },
        { "Red Hat", "KVM", "KVM", 0 },
        { "Red Hat", "RHEV", "Red Hat Virtualization", 0 },
        { "Red Hat", "OpenShift Virtualization", "OpenShift Virtualization", 0 },
        { "oVirt", NULL, "oVirt", 0 },
        { "KubeVirt", NULL, "KubeVirt", 0 },
        { "Nutanix", "AHV", "Nutanix AHV", 0 },
        { "Apple", "Apple Virtualization", "Apple Virtualization", 0 },
        { "Amazon EC2", NULL, "Amazon EC2", 1 },
        { "Alibaba Cloud", "Alibaba Cloud ECS", "Alibaba Cloud ECS", 1 },
        { "Google", "Google Compute Engine", "Google Compute Engine", 1 },
        { "DigitalOcean", NULL, "DigitalOcean Droplet", 1 },
        { "OpenStack", NULL, "OpenStack", 1 },
        { "Hetzner", "vServer", "Hetzner Cloud", 1 },
        { NULL, NULL, NULL, 0 } };
    int i;
    size_t pl = strlen(product), vl;
    *cloud = 0;
    /* Amazon also rents real machines: their product name ends in ".metal" (or has ".metal-") and they are no VM */
    if (!strncasecmp(vendor, "Amazon EC2", 10) && ((pl >= 6 && !strcmp(product + pl - 6, ".metal")) || strstr(product, ".metal-"))) return NULL;
    for (i = 0; t[i].vendor; i++) {
        /* the vendor's name as a whole word: "Xen" names Xen, "Xenia Systems" does not */
        vl = strlen(t[i].vendor);
        if (strncasecmp(vendor, t[i].vendor, vl) || isalnum((unsigned char)vendor[vl])) continue;
        if (t[i].product && !strcasestr(product, t[i].product)) continue;
        *cloud = t[i].cloud;
        return t[i].name;
    }
    /* some firmwares put the virtual machine's name only in the product: only the exact names they use ("KVM",
       "KVM Virtual Machine", "VMware Virtual Platform", "VMware20,1"), so a real product such as "KVM Switch Pro" or
       a "VMW..." model number does not count */
    if (!strcmp(product, "KVM") || !strncmp(product, "KVM Virtual Machine", 19)) return "KVM";
    if (!strncasecmp(product, "VMware", 6) && !isalpha((unsigned char)product[6])) return "VMware";
    if (!strcasecmp(product, "VirtualBox")) return "VirtualBox";
    if (!strncasecmp(product, "Standard PC (", 13)) return "QEMU";
    return NULL;
}

static void detect_vm(srs_runenv *e)
{
    char vendor[100] = "", product[100] = "", hv_type[32] = "";
    const char *by_cpuid, *by_dmi;
    int cloud = 0;
    e->vm_flag = cpuinfo_hv_flag();
    cpuid_hv(e->vm_cpuid, sizeof e->vm_cpuid);
    rd1("/sys/class/dmi/id/sys_vendor", vendor, sizeof vendor);
    rd1("/sys/class/dmi/id/product_name", product, sizeof product);
    by_cpuid = *e->vm_cpuid ? cpuid_name(e->vm_cpuid) : NULL;
    by_dmi = *vendor || *product ? dmi_name(vendor, product, &cloud) : NULL;
    if (by_dmi) snprintf(e->vm_dmi, sizeof e->vm_dmi, "%s%s%s", vendor, *vendor && *product ? " " : "", product);
    /* Xen without the CPUID bit (paravirtual guests): the kernel names the hypervisor itself */
    rd1("/sys/hypervisor/type", hv_type, sizeof hv_type);
    if (!strcmp(hv_type, "xen")) {
        /* Xen's control domain (dom0) has the hypervisor flag and Xen's signature, but it is the host: it owns the
           real hardware, so sensors, SMART and the rest read normally. /proc/xen/capabilities says "control_d" there. */
        char caps[64] = "";
        rd1("/proc/xen/capabilities", caps, sizeof caps);
        if (strstr(caps, "control_d")) { e->xen_dom0 = 1; e->vm = 0; e->vm_dmi[0] = 0; return; }
    }
    e->vm = e->vm_flag || *e->vm_cpuid || by_dmi || !strcmp(hv_type, "xen");
    if (!e->vm) return;
    if (by_dmi && by_cpuid && !strcmp(by_dmi, "QEMU"))
        /* QEMU is the machine; KVM (or QEMU's own emulation) runs the processor */
        snprintf(e->vm_name, sizeof e->vm_name, "%s", !strcmp(by_cpuid, "KVM") ? "QEMU / KVM" : !strncmp(by_cpuid, "QEMU", 4) ? "QEMU, emulated processor"
                 : "QEMU");   /* e.g. "Microsoft Hv": QEMU can show Hyper-V's signature to help Windows guests */
    else if (by_dmi && by_cpuid && cloud)
        snprintf(e->vm_name, sizeof e->vm_name, "%s on %s", by_dmi, by_cpuid);   /* "Amazon EC2 on KVM" */
    /* otherwise the machine's own name wins: VirtualBox and others show a KVM or Hyper-V signature to help the guest */
    else if (by_dmi && !strcmp(by_dmi, "QEMU") && strcasestr(product, "KVM Virtual Machine")) snprintf(e->vm_name, sizeof e->vm_name, "QEMU / KVM");   /* ARM: no CPUID */
    else if (by_dmi) snprintf(e->vm_name, sizeof e->vm_name, "%s", by_dmi);
    else if (by_cpuid) snprintf(e->vm_name, sizeof e->vm_name, "%s", by_cpuid);
    else if (!strcmp(hv_type, "xen")) snprintf(e->vm_name, sizeof e->vm_name, "Xen");
    else if (*e->vm_cpuid) snprintf(e->vm_name, sizeof e->vm_name, "unknown kind, signature \"%s\"", e->vm_cpuid);
    else snprintf(e->vm_name, sizeof e->vm_name, "unknown kind");
    {   /* Windows Subsystem for Linux 2 is a Hyper-V virtual machine; its kernel says so in its release name */
        char rel[160] = "";
        rd1("/proc/sys/kernel/osrelease", rel, sizeof rel);
        if (strcasestr(rel, "microsoft") || strstr(rel, "WSL")) snprintf(e->vm_name, sizeof e->vm_name, "Windows Subsystem for Linux 2, on Microsoft Hyper-V");
    }
}

static void detect_sandbox(srs_runenv *e)
{
    char snap[600], name[128], exe[1024] = "", conf[32] = "", path[700];
    if (exists("/.flatpak-info")) {
        e->sandbox = SRS_SB_FLATPAK;
        snprintf(e->sb_name, sizeof e->sb_name, "Flatpak");
        if (!file_key("/.flatpak-info", "name", '=', e->sb_app, sizeof e->sb_app)) {
            char id[128];
            if (env("FLATPAK_ID", id, sizeof id)) snprintf(e->sb_app, sizeof e->sb_app, "%s", id);
        }
        return;
    }
    if (!env("SNAP", snap, sizeof snap) || !env("SNAP_NAME", name, sizeof name)) return;
    if (test_root()) rd1("/exe", exe, sizeof exe);
    else {
        ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1);
        exe[l > 0 ? l : 0] = 0;
    }
    /* our own file must be inside the snap: SNAP* variables leak into programs started from a snap's terminal */
    if (strncmp(exe, snap, strlen(snap)) || exe[strlen(snap)] != '/') return;
    snprintf(e->sb_name, sizeof e->sb_name, "Snap");
    snprintf(e->sb_app, sizeof e->sb_app, "%s", name);
    snprintf(path, sizeof path, "%s/meta/snap.yaml", snap);
    if (!exists(path)) return;   /* every snap has its meta/snap.yaml: without it this is no snap (a made-up $SNAP) */
    file_key(path, "confinement", ':', conf, sizeof conf);
    if (!strcmp(conf, "classic")) { e->snap_classic = 1; return; }   /* a snap, but not confined */
    e->sandbox = SRS_SB_SNAP;
}

static srs_runenv g_env;
static pthread_once_t g_env_once = PTHREAD_ONCE_INIT;
static void runenv_init(void)
{
    memset(&g_env, 0, sizeof g_env);
    detect_vm(&g_env);
    detect_sandbox(&g_env);
}

/* worked out once, also when two threads ask at the same moment (sections render on worker threads) */
const srs_runenv *srs_runenv_get(void)
{
    pthread_once(&g_env_once, runenv_init);
    return &g_env;
}

const char *srs_runenv_notice(int which)
{
    static char vm[260], sb[260];
    const srs_runenv *e = srs_runenv_get();
    if (which == 0) {
        if (!e->vm) return NULL;
        snprintf(vm, sizeof vm, "Running in a virtual machine (%s): some readings show the virtual hardware or nothing - see what is limited", e->vm_name);
        return vm;
    }
    if (!e->sandbox) return NULL;
    snprintf(sb, sizeof sb, "Running inside a %s sandbox: parts of this PC are hidden from SRS - see what is limited", e->sb_name);
    return sb;
}

const char *const *srs_runenv_vm_limits(void)
{
    static const char *const l[] = {
        "Sensors: a virtual machine usually has no temperature, fan or voltage sensors, so the Overview cannot judge temperatures",
        "Stress & Burnin: without a temperature reading the temperature limit cannot stop a run",
        "Drive health (SMART): virtual drives have none; the drive names and sizes are the virtual ones",
        "Memory: no modules, SPD or memory timings - only the amount the virtual machine was given",
        "Processor: the name, cores and features are what the virtual machine passes on; clocks, voltages and power are not readable",
        "Machine, motherboard and BIOS: the virtual machine's own names, not the real PC's",
        "Graphics: an emulated or virtual card has no clocks, temperatures or tuning; the GPU benchmarks and GPU Burnin then test "
        "that card or a software renderer, not the real one (a graphics card passed through to the virtual machine reads normally)",
        "SRS Burner (GPU Tuning: Try a setting, Find a safe undervolt): an emulated or virtual card has nothing to change. A card "
        "passed through to the virtual machine is changed like on a real PC, by SRS's GPU service installed in the virtual machine "
        "(not tested)",
        "Power & Cost: no power counters, so watts and cost are rough estimates",
        "Benchmarks: the results also depend on what the host PC and its other virtual machines are doing",
        NULL };
    return l;
}

const char *const *srs_runenv_sandbox_limits(void)
{
    static const char *const flatpak[] = {
        "Processes: The Big Top and the Performance tab see only SRS's own processes, not the PC's (GPU use per program likewise)",
        "Run as root (srs-root) is not available: a sandbox has no administrator prompt. The root-only details cannot be "
        "collected here: SMART drive health, memory SPD, DMI serial numbers, MSRs, ACPI table copies, the kernel log",
        "If a normal install of SRS collected them before, they are shown from that copy (~/.cache/srs/root), as old as it is",
        "Refresh root data at boot, Check each boot and tell me what changed, Start with the desktop and the tray icon are not "
        "available from inside the sandbox",
        "The Overview cannot check the free space of the system disk, and it can check drive health only from such an older copy",
        "Device lists that come from the system's device database (udev): Devices, Device properties and the like are empty; "
        "the PCI, USB, sensor, drive and graphics pages read the kernel directly and are complete",
        "Helper programs of the system (sensors, smartctl, dmidecode, lsusb, iw, nmcli, vulkaninfo, clinfo, inxi, ...) are not "
        "inside the sandbox; the rows and the full system report (srs-sysreport) that use them show less",
        "Operating system pages (installed packages, services, startup programs, users and groups, running programs) describe "
        "the sandbox, not the PC; the distribution's name and the kernel are the PC's",
        "Files: SRS can save reports and test drives only in your home folder, unless you allow more (flatpak override --filesystem=...)",
        "GPU tests use the graphics drivers of the Flatpak runtime: Vulkan works; ROCm / HIP, CUDA and OpenCL are usually not there",
        "SRS Burner (GPU Tuning) shows the card's values but changes nothing: Try a setting and Find a safe undervolt need SRS's GPU "
        "service (srs-burnerd), a root service outside the sandbox that SRS does not use from in here; the Flatpak does not have it",
        "For everything, install the SRS package for your distribution. The AppImage shows everything too, but GPU tuning "
        "needs the package's GPU service (the AppImage has none)",
        NULL };
    static const char *const snap[] = {
        "Not yet tested on a real snap install: this list is what strict confinement is expected to hide",
        "Processes: The Big Top and the Performance tab can show the PC's processes but cannot stop or change them",
        "Run as root (srs-root) is not available: a strict snap has no administrator prompt. The root-only details stay empty: "
        "SMART drive health, memory SPD, DMI serial numbers, MSRs, ACPI table copies, the kernel log",
        "Refresh root data at boot, Check each boot and tell me what changed and Start with the desktop are not available from "
        "inside the snap",
        "The Overview cannot check drive health (SMART)",
        "A reading whose snap interface is not connected stays empty: snap connections srs-sysinfo",
        "Helper programs of the system (sensors, smartctl, dmidecode, lsusb, iw, nmcli, vulkaninfo, clinfo, inxi, ...) are not "
        "inside the snap; the rows and the full system report (srs-sysreport) that use them show less",
        "Operating system pages (installed packages, services, startup programs) describe the snap's base system, not the PC",
        "Files: SRS can save reports and test drives only in your home folder (not in hidden folders)",
        "GPU tests use the graphics drivers the snap brings: Vulkan works; ROCm / HIP, CUDA and OpenCL are usually not there",
        "SRS Burner (GPU Tuning) shows the card's values but changes nothing: Try a setting and Find a safe undervolt need SRS's GPU "
        "service (srs-burnerd), a root service outside the sandbox that SRS does not use from in here; the snap does not have it",
        "For everything, install the SRS package for your distribution. The AppImage shows everything too, but GPU tuning "
        "needs the package's GPU service (the AppImage has none)",
        NULL };
    const srs_runenv *e = srs_runenv_get();
    return e->sandbox == SRS_SB_FLATPAK ? flatpak : e->sandbox == SRS_SB_SNAP ? snap : NULL;
}

int srs_runenv_no_root(void) { return srs_runenv_get()->sandbox != SRS_SB_NONE; }

int srs_exe_beside(const char *name, char *out, size_t n)
{
    char exe[4096], *sl;
    struct stat st;
    ssize_t l;
    if (!out || !n) return 0;
    out[0] = 0;
    l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (l <= 0 || exe[0] != '/') return 0;
    exe[l] = 0;
    /* a replaced file: "/usr/bin/srs-gui (deleted)" (a file really named like that still exists, and is left alone) */
    if (l > 10 && !strcmp(exe + l - 10, " (deleted)") && stat(exe, &st)) exe[l - 10] = 0;
    if (name) {
        size_t dl;
        if (!*name || strchr(name, '/') || !(sl = strrchr(exe, '/'))) return 0;
        dl = (size_t)(sl + 1 - exe);
        if (dl + strlen(name) >= sizeof exe) return 0;
        strcpy(sl + 1, name);
    }
    if (stat(exe, &st) || !S_ISREG(st.st_mode) || access(exe, X_OK) || strlen(exe) >= n) return 0;
    strcpy(out, exe);
    return 1;
}
