/* sec_cpu.c - SIV processor sections on Linux: [cpu] [cpus] [processors] [processor]
 * [features] [hypervisor] [present] [cpu-bits] [cpuid] [cpuid-000] [cpu-clocks] [cpu-speeds]
 * [cpu-volts] [cpu-levels] [cpu-timer] [microcode] [speculation] [numa] [nodes] [group]
 * [turbo-boost] [amd-cpu] [amd-smu] [cpu-smu] [amd-pmt*] [amd-tel-*] [amd-thm-*] [amd-tmp]
 * [amd-fus] [cpu-oc-data] [cpu-tweak] [msrs] [msr-setup] [msrs-ibm] [cpu-export]
 * 4.3 (stream F, shown by Task 28): [x3d] (x3d_cache.c), [irqmap] (irq_map.c), and amd-pstate's dynamic EPP and floor
 * frequency (pstate_extra.c) at the end of [cpu], only when the kernel offers them.
 * Sources: CPUID (inline), /proc/cpuinfo, /sys/devices/system/cpu, cpufreq/amd_pstate,
 * cpuidle, /sys/devices/system/node, k10temp/zenergy hwmon, /sys/kernel/ryzen_smu_drv (read).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "sec.h"
#include "runenv.h"
#include <sys/stat.h>
#include "bench.h"

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#include <x86intrin.h>
#define SRS_X86 1
#else
/* non-x86 images: CPUID sections report that CPUID is an x86 instruction */
#define __cpuid_count(l, s, a, b, c, d) ((void)(l), (void)(s), (a) = (b) = (c) = (d) = 0)
static unsigned long long __rdtsc(void) { return 0; }
#endif
#include <math.h>
#include "cpu_clock.h"
#include <sched.h>
#include <stdint.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include "cpu_pm.h"   /* 4.0: the PM table map and reader */
#include "cpu_mon.h"   /* 4.0: the CPU monitor sample */
#include "cpu_topo.h"
#include "mce_monitor.h"   /* 4.0: the machine-check monitor */
#include "cpu_hwread.h"   /* 4.0: the MSR Viewer through SRS's GPU service (task 10) */
#include "x3d_cache.h"    /* 4.3 Task 28: [x3d] */
#include "irq_map.h"      /* 4.3 Task 28: [irqmap] */
#include "pstate_extra.h" /* 4.3 Task 28: [cpu]'s amd-pstate extras */

#define SYSCPU "/sys/devices/system/cpu"

static int ncpu(void) { long n = sysconf(_SC_NPROCESSORS_CONF); return n < 1 ? 1 : (int)n; }

static int arg_cpu(srs_out *o) { return o->arg && *o->arg ? atoi(o->arg) : 0; }

/* run CPUID on a given CPU by pinning the calling thread briefly */
static cpu_set_t g_saved;
static int pin_to(int cpu)
{
    cpu_set_t s;
    sched_getaffinity(0, sizeof g_saved, &g_saved);
    CPU_ZERO(&s);
    CPU_SET(cpu, &s);
    return sched_setaffinity(0, sizeof s, &s);
}
static void unpin(void) { sched_setaffinity(0, sizeof g_saved, &g_saved); }

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) { __cpuid_count(leaf, sub, r[0], r[1], r[2], r[3]); }

/* ---------- /proc/cpuinfo ---------- */
typedef struct { char key[64], val[2048]; } kvp;
static int cpuinfo_cpu(int cpu, kvp *out, int max)
{
    char *txt, *p, *save;
    int cur = -1, n = 0;
    if (rd_all("/proc/cpuinfo", &txt) < 0) return 0;
    for (p = strtok_r(txt, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
        char *c = strchr(p, ':'), k[64];
        if (!c) continue;
        snprintf(k, sizeof k, "%.*s", (int)(c - p), p);
        while (*k && (k[strlen(k) - 1] == ' ' || k[strlen(k) - 1] == '\t')) k[strlen(k) - 1] = 0;
        if (!strcmp(k, "processor")) cur = atoi(c + 1);
        if (cur == cpu && n < max) {
            snprintf(out[n].key, sizeof out[n].key, "%s", k);
            snprintf(out[n].val, sizeof out[n].val, "%s", c[1] == ' ' ? c + 2 : c + 1);
            n++;
        }
    }
    free(txt);
    return n;
}
static const char *kv_get(kvp *v, int n, const char *k) { int i; for (i = 0; i < n; i++) if (!strcmp(v[i].key, k)) return v[i].val; return ""; }
static int has_flag(const char *flags, const char *f)
{
    size_t l = strlen(f);
    const char *p = flags;
    while ((p = strstr(p, f))) {
        if ((p == flags || p[-1] == ' ') && (p[l] == ' ' || !p[l])) return 1;
        p += l;
    }
    return 0;
}
static char g_flags[4096];
static const char *flags(void)
{
    kvp v[40];
    int n;
    if (*g_flags) return g_flags;
    n = cpuinfo_cpu(0, v, 40);
    snprintf(g_flags, sizeof g_flags, "%s", kv_get(v, n, "flags"));
    return g_flags;
}

static void freq_str(int cpu, const char *file, char *b, size_t sz)
{
    long v;
    char p[256];
    snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/%s", cpu, file);
    if (rd_long(p, &v)) fmt_hz(v * 1000.0, b, sz); else snprintf(b, sz, "-");
}

/* a cpufreq limit (worked out by the kernel at a 100 MHz base clock) at the real base clock, so it
   matches the measured current clock on a BCLK / eCLK PC (2.6.0, cpu_clock.c) */
static void freq_str_r(int cpu, const char *file, char *b, size_t sz)
{
    long v;
    char p[256];
    snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/%s", cpu, file);
    if (rd_long(p, &v)) fmt_hz(v * 1000.0 * cpu_clock_ratio(), b, sz); else snprintf(b, sz, "-");
}

/* "x 1.040 for the measured 104.0 MHz base clock" note, or nothing at a 100 MHz base clock */
static void clock_ratio_note(srs_out *o, const char *what, int has_current)
{
    char b[400];
    double r = cpu_clock_ratio();
    if (r == 1.0) return;
    so_par(o);
    snprintf(b, sizeof b, "%s: the kernel works these out at a 100 MHz base clock, so they are shown x %.3f for the "
             "measured %.1f MHz base clock (BCLK / eCLK).%s", what, r, r * 100.0,
             has_current ? " Current and Average are measured, so they are already real." : "");
    so_note(o, b);
}

static long topo(int cpu, const char *f)
{
    long v = -1;
    char p[256];
    snprintf(p, sizeof p, SYSCPU "/cpu%d/topology/%s", cpu, f);
    rd_long(p, &v);
    return v;
}

static int apicid(int cpu) { kvp v[40]; int n = cpuinfo_cpu(cpu, v, 40); const char *a = kv_get(v, n, "apicid"); return *a ? atoi(a) : -1; }

static int cpu_is_primary_thread(int cpu)
{
    char b[64];
    rd_fmt(b, sizeof b, SYSCPU "/cpu%d/topology/thread_siblings_list", cpu);
    return atoi(b) == cpu;
}

/* ======================================================================
 * [cpus] summary
 * ====================================================================== */
static void s_cpus(srs_out *o)
{
    static const int tabs[] = { 170 };
    kvp v[40];
    int n = cpuinfo_cpu(0, v, 40), cores = 0, i, pk = 0;
    char b[256];
    for (i = 0; i < ncpu(); i++) { cores += cpu_is_primary_thread(i); if (topo(i, "physical_package_id") + 1 > pk) pk = (int)topo(i, "physical_package_id") + 1; }
    so_siv_header(o, "CPU Summary");
    so_tabs(o, tabs, 1);
    so_kv(o, "Processor", C_BLACK, kv_get(v, n, "model name"));
    so_kv(o, "Vendor", C_VALUE, kv_get(v, n, "vendor_id"));
    snprintf(b, sizeof b, "%s (0x%X)  Model %s (0x%X)  Stepping %s", kv_get(v, n, "cpu family"), atoi(kv_get(v, n, "cpu family")),
             kv_get(v, n, "model"), atoi(kv_get(v, n, "model")), kv_get(v, n, "stepping"));
    so_kv(o, "Family", C_VALUE, b);
    snprintf(b, sizeof b, "%d package%s, %d cores, %d logical processors (%d per core)", pk, pk == 1 ? "" : "s", cores, ncpu(),
             cores ? ncpu() / cores : 1);
    so_kv(o, "Topology", C_TEAL, b);
    so_kv(o, "Microcode", C_PURPLE, kv_get(v, n, "microcode"));
    so_kv(o, "Address sizes", C_VALUE, kv_get(v, n, "address sizes"));
    so_kv(o, "BogoMIPS", C_VALUE, kv_get(v, n, "bogomips"));
    so_kv(o, "TLB size", C_VALUE, kv_get(v, n, "TLB size"));
    so_kv(o, "Power management", C_VALUE, kv_get(v, n, "power management"));
    rd_str(SYSCPU "/cpu0/cpufreq/scaling_driver", b, sizeof b);
    so_kv(o, "Frequency driver", C_ORANGE, b);
    so_board_footer(o);
}

/* ======================================================================
 * [cpu]  per-CPU table (SIV's xxb CPU table, Linux columns)
 * ====================================================================== */
static void s_cpu(srs_out *o)
{
    static const int tabs[] = { 60, 95, 130, 165, 200, 245, 385, 435, 510, 585, 660, 740, 830, 900 };
    static const char *const h[] = { "CPU", "Node", "Pkg", "Die", "Core", "Thread", "Affinity", "APIC", "Current", "Minimum",
                                     "Maximum", "Governor", "EPP", "Ranking", "Highest" };
    int i;
    so_tabs(o, tabs, 14);
    so_row(o, 15, h, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL,
                                    C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    so_par(o);
    for (i = 0; i < ncpu(); i++) {
        char c[15][64], node[32] = "0", **nd;
        const char *cells[15];
        int nn = dir_list(SYSCPU "/cpu0", &nd), j;
        unsigned long long mask = i < 64 ? 1ULL << i : 0;
        dir_free(nd, nn);
        {   /* node: /sys/devices/system/cpu/cpuN/nodeM */
            char d[128], **e;
            int ne, k;
            snprintf(d, sizeof d, SYSCPU "/cpu%d", i);
            ne = dir_list(d, &e);
            for (k = 0; k < ne; k++) if (!strncmp(e[k], "node", 4)) snprintf(node, sizeof node, "%s", e[k] + 4);
            dir_free(e, ne);
        }
        snprintf(c[0], 64, "CPU-%d", i);
        snprintf(c[1], 64, "%s", node);
        snprintf(c[2], 64, "%ld", topo(i, "physical_package_id"));
        snprintf(c[3], 64, "%ld", topo(i, "die_id"));
        snprintf(c[4], 64, "%ld", topo(i, "core_id"));
        snprintf(c[5], 64, "%s", cpu_is_primary_thread(i) ? "0" : "1");
        snprintf(c[6], 64, "%016llX", mask);
        snprintf(c[7], 64, "%04X", apicid(i) < 0 ? 0 : apicid(i));
        freq_str(i, "scaling_cur_freq", c[8], 64);
        freq_str(i, "scaling_min_freq", c[9], 64);
        freq_str(i, "scaling_max_freq", c[10], 64);
        rd_fmt(c[11], 64, SYSCPU "/cpu%d/cpufreq/scaling_governor", i);
        rd_fmt(c[12], 64, SYSCPU "/cpu%d/cpufreq/energy_performance_preference", i);
        rd_fmt(c[13], 64, SYSCPU "/cpu%d/cpufreq/amd_pstate_prefcore_ranking", i);
        rd_fmt(c[14], 64, SYSCPU "/cpu%d/cpufreq/amd_pstate_highest_perf", i);
        for (j = 0; j < 15; j++) cells[j] = *c[j] ? c[j] : "-";
        so_row(o, 15, cells, (const int[]){ C_LABEL, C_VALUE, C_VALUE, C_VALUE, C_VALUE, C_VALUE, C_PURPLE, C_PURPLE, C_BLACK,
                                            C_GRAY, C_GRAY, C_TEAL, C_TEAL, C_ORANGE, C_ORANGE });
    }
    {   /* 4.3 (F5): amd-pstate's dynamic EPP and floor frequency under the table - only when the kernel offers them (no
           released kernel does yet), so on other kernels the item is exactly what it was, without even a blank line */
        pse_info *p = calloc(1, sizeof *p);
        if (p && pse_read(p) >= 0 && (p->dyn_have || p->nfloor > 0)) { so_par(o); pse_render(o, p); }
        free(p);
    }
}

/* ======================================================================
 * [x3d]  X3D V-Cache (4.3, x3d_cache.c): the CCDs, the L3 and cores of each, which has the stacked cache, and the
 * kernel's cache preference switch. A CPU without V-Cache gets its one sentence as a grey note, so the item has nothing
 * to show there and srs-gui's empty-item check hides it (as other optional items hide)
 * ====================================================================== */
static void s_x3d(srs_out *o)
{
    x3d_info x;
    memset(&x, 0, sizeof x);
    if (x3d_read(&x) == 0 && !x.any_vcache) { so_note(o, "This CPU has no 3D V-Cache."); return; }
    x3d_render(o, &x);   /* (an unreadable layout is a grey line there too) */
}

/* ======================================================================
 * [irqmap]  Where interrupts land (4.3, irq_map.c): per device, the cores it may use, the cores it goes to now, its count
 * and the busiest core; whether irqbalance runs. The 10 busiest; "irqmap:all" (srs-gui's Show all) lists every one.
 * Read only (/proc, and systemctl is-active with a 2 s limit)
 * ====================================================================== */
/* irq_render writes through the srs_out callbacks only (irq_map.c stays free of so_* for the $(T43LIB) test links), so its
   text is redacted here, in a srs_out in front of o, as so_t sends it. Besides what the redaction hides, a network device
   named after its MAC (systemd's enx<MAC> / wlx<MAC>: 12 hex digits right after, a whole word; the Device column, from
   /proc/interrupts) keeps the maker's half and the rest becomes X, as a MAC is masked: the MAC rule wants ':' or '-'
   between the pairs, so it would pass "enx001122334455" as it is (4.3 Task 23) */
typedef struct { srs_out out; srs_out *to; } irqmap_red;

static void irqmap_mask_mac_names(char *s)
{
    size_t i, k, l = strlen(s);
    for (i = 0; i + 15 <= l; i++) {
        if (strncmp(s + i, "enx", 3) && strncmp(s + i, "wlx", 3)) continue;
        if (i && isalnum((unsigned char)s[i - 1])) continue;
        for (k = 3; k < 15 && isxdigit((unsigned char)s[i + k]); k++) {}
        if (k < 15 || (i + 15 < l && isalnum((unsigned char)s[i + 15]))) continue;
        memset(s + i + 9, 'X', 6);
        i += 14;
    }
}

static void irqmap_text(srs_out *o, int c, int b, int m, const char *s)
{
    srs_out *to = ((irqmap_red *)o->ctx)->to;
    char *own;
    if (!srs_redact || !s || !*s) { to->text(to, c, b, m, s ? s : ""); return; }
    if (!(own = strdup(s))) { to->text(to, c, b, m, "[hidden: out of memory while hiding identifiers]"); return; }
    irqmap_mask_mac_names(own);
    if (b) so_b(to, c, own);          /* so_*: the redaction, and never the unchecked text when it runs out of memory */
    else if (m) so_m(to, c, own);
    else so_t(to, c, own);
    free(own);
}
static void irqmap_tab(srs_out *o) { srs_out *to = ((irqmap_red *)o->ctx)->to; to->tab(to); }
static void irqmap_par(srs_out *o) { srs_out *to = ((irqmap_red *)o->ctx)->to; to->par(to); }
static void irqmap_tabs(srs_out *o, const int *px, int n) { srs_out *to = ((irqmap_red *)o->ctx)->to; to->tabs(to, px, n); }

static void s_irqmap(srs_out *o)
{
    irq_map *m = calloc(1, sizeof *m);   /* about 256 KB: never on the stack */
    irqmap_red w;
    if (!m) { so_err(o, "Out of memory."); return; }
    memset(&w, 0, sizeof w);
    w.to = o;
    w.out.text = irqmap_text;
    w.out.tab = irqmap_tab;
    w.out.par = irqmap_par;
    w.out.tabs = o->tabs ? irqmap_tabs : NULL;
    w.out.ctx = &w;
    w.out.arg = o->arg;
    w.out.gui = o->gui;
    irq_read(m);
    irq_group(m);
    irq_render(&w.out, m, o->arg && !strcmp(o->arg, "all"));
    free(m);
}

/* ======================================================================
 * [processors]  capabilities + per-CPU APIC/affinity table (SIV layout)
 * ====================================================================== */
static void s_processors(srs_out *o)
{
    static const int tabs[] = { 30, 220, 260, 280, 420, 470, 560, 620 };
    static const int t2[] = { 150, 210, 250, 280, 310, 350, 520, 590, 660 };
    int i, cores = 0, pk = 0;
    char b[256];
    for (i = 0; i < ncpu(); i++) { cores += cpu_is_primary_thread(i); if (topo(i, "physical_package_id") + 1 > pk) pk = (int)topo(i, "physical_package_id") + 1; }
    so_siv_header(o, "CPUs");
    so_tabs(o, tabs, 8);
    so_t(o, C_LABEL, "  Capabilities"); so_par(o); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, pk > 1); so_t(o, C_VALUE, "Multi-processor System"); so_tab(o); so_f(o, C_BLACK, "%d", pk); so_tab(o); so_t(o, C_PURPLE, "|P| physical package"); so_par(o);
    {
        unsigned char is_e[1024];
        int ne = bench_ecores(is_e, ncpu() > 1024 ? 1024 : ncpu());
        so_t(o, C_DEF, "  "); so_check(o, ne > 0); so_t(o, C_VALUE, "Hybrid-processor System"); so_tab(o); so_f(o, C_BLACK, "%d", ne); so_tab(o);
        so_t(o, C_PURPLE, "|e| efficiency logical processors (/sys/devices/cpu_atom)"); so_par(o);
    }
    so_t(o, C_DEF, "  "); so_check(o, cores > 1); so_t(o, C_VALUE, "Multi-core Processor"); so_tab(o); so_f(o, C_BLACK, "%d", cores); so_tab(o);
    so_t(o, C_PURPLE, "|C| processing cores"); so_tab(o); so_f(o, C_BLACK, "%d  processing cores per package", pk ? cores / pk : cores); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, ncpu() > cores); so_t(o, C_VALUE, "Multi-threading Cores"); so_tab(o); so_f(o, C_BLACK, "%d", ncpu()); so_tab(o);
    so_t(o, C_PURPLE, "|L| logical processors"); so_tab(o); so_f(o, C_BLACK, "%d  logical processors per core", cores ? ncpu() / cores : 1); so_par(o);
    so_par(o);
    snprintf(b, sizeof b, "    All CPU Cores and Logical processors present on %s", sys_board());
    so_t(o, C_TEAL, b); so_par(o);
    so_t(o, C_TEAL, "    Relationships between the 3-level sub-IDs (package.core.thread), APIC and the Linux CPU number and affinity mask");
    so_par(o); so_par(o);
    so_tabs(o, t2, 9);
    so_row(o, 10, (const char *const[]){ "Processors", "Sub-ID", "APIC", "Node", "Pkg", "N", "CPU Affinity Mask", "Speed", "ACPI", "CPU Device" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    so_par(o);
    for (i = 0; i < ncpu(); i++) {
        char id[64], ap[16], spd[32], mask[32], acpi[256] = "-", dev[256] = "-", nm[32], pkg[16], num[16], node[16] = "0";
        int prim = cpu_is_primary_thread(i);
        snprintf(nm, sizeof nm, "%sCPU-%d", i == 0 ? "|P|" : prim ? "|C|" : "|L|", i);
        snprintf(id, sizeof id, "%ld.%ld.%d", topo(i, "physical_package_id"), topo(i, "core_id"), prim ? 0 : 1);
        snprintf(ap, sizeof ap, "%04X", apicid(i) < 0 ? 0 : apicid(i));
        snprintf(mask, sizeof mask, "%016llX", i < 64 ? 1ULL << i : 0ULL);
        freq_str(i, "scaling_cur_freq", spd, sizeof spd);
        snprintf(pkg, sizeof pkg, "%ld", topo(i, "physical_package_id"));
        snprintf(num, sizeof num, "%d", i);
        {   /* NUMA node: the cpuN/nodeM link */
            char p[128], **e;
            int ne = (snprintf(p, sizeof p, SYSCPU "/cpu%d", i), dir_list(p, &e)), k;
            for (k = 0; k < ne; k++) if (!strncmp(e[k], "node", 4) && isdigit((unsigned char)e[k][4])) snprintf(node, sizeof node, "%s", e[k] + 4);
            dir_free(e, ne);
        }
        {
            char p[256], link[512];
            ssize_t l;
            snprintf(p, sizeof p, SYSCPU "/cpu%d/firmware_node", i);
            if ((l = readlink(p, link, sizeof link - 1)) > 0) { link[l] = 0; snprintf(acpi, sizeof acpi, "%s", strrchr(link, '/') ? strrchr(link, '/') + 1 : link); }
            snprintf(p, sizeof p, SYSCPU "/cpu%d/firmware_node/path", i);
            rd_str(p, dev, sizeof dev);
        }
        so_row(o, 10, (const char *const[]){ nm, id, ap, node, pkg, num, mask, spd, acpi, dev },
               (const int[]){ prim ? C_LABEL : C_TEAL, C_VALUE, C_PURPLE, C_VALUE, C_VALUE, C_VALUE, C_PURPLE, C_BLACK, C_GRAY, C_GRAY });
    }
    so_board_footer(o);
}

/* ======================================================================
 * caches
 * ====================================================================== */
typedef struct { int level; char type[24], size[24], ways[16], line[16], sets[16], shared[64]; } cacheinfo;
static int caches(int cpu, cacheinfo *c, int max)
{
    int n = 0, i;
    for (i = 0; i < 8 && n < max; i++) {
        char d[256], b[64];
        snprintf(d, sizeof d, SYSCPU "/cpu%d/cache/index%d", cpu, i);
        if (!path_exists(d)) break;
        snprintf(b, sizeof b, "%s/level", d);
        { long v; c[n].level = rd_long(b, &v) ? (int)v : 0; }
        rd_fmt(c[n].type, sizeof c[n].type, "%s/type", d);
        rd_fmt(c[n].size, sizeof c[n].size, "%s/size", d);
        rd_fmt(c[n].ways, sizeof c[n].ways, "%s/ways_of_associativity", d);
        rd_fmt(c[n].line, sizeof c[n].line, "%s/coherency_line_size", d);
        rd_fmt(c[n].sets, sizeof c[n].sets, "%s/number_of_sets", d);
        rd_fmt(c[n].shared, sizeof c[n].shared, "%s/shared_cpu_list", d);
        n++;
    }
    return n;
}

static int count_list(const char *l)   /* "0-7,9" -> 9 */
{
    int n = 0;
    char tmp[256], *t, *save;
    snprintf(tmp, sizeof tmp, "%s", l);
    for (t = strtok_r(tmp, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        int a, b;
        if (sscanf(t, "%d-%d", &a, &b) == 2) n += b - a + 1; else n++;
    }
    return n;
}

static void cache_name(const cacheinfo *c, char *b, size_t sz)
{
    snprintf(b, sz, "L%d %s Cache", c->level, !strcmp(c->type, "Instruction") ? "Code" : !strcmp(c->type, "Data") ? "Data" : "Unified");
}

/* [processor] (arg = CPU number, default all) */
static void processor_block(srs_out *o, int cpu)
{
    kvp v[40];
    int n = cpuinfo_cpu(cpu, v, 40), nc, k, prim = cpu_is_primary_thread(cpu);
    cacheinfo c[8];
    char spd[32], b[512];
    freq_str(cpu, "scaling_cur_freq", spd, sizeof spd);
    snprintf(b, sizeof b, "CPU-%-3d", cpu);
    so_b(o, C_LABEL, b);
    so_t(o, C_BLACK, kv_get(v, n, "model name"));
    snprintf(b, sizeof b, "   Family 0x%X Model 0x%X Stepping %s  APIC %ld.%ld.%d (%s)", atoi(kv_get(v, n, "cpu family")),
             atoi(kv_get(v, n, "model")), kv_get(v, n, "stepping"), topo(cpu, "physical_package_id"), topo(cpu, "core_id"),
             prim ? 0 : 1, prim ? "core" : "logical");
    so_t(o, C_TEAL, b);
    so_par(o);
    so_t(o, C_DEF, "  "); so_t(o, C_BLACK, spd); so_t(o, C_VALUE, " Processor"); so_par(o);
    if (prim) {
        nc = caches(cpu, c, 8);
        for (k = 0; k < nc; k++) {
            char nm[64];
            int sh = count_list(c[k].shared);
            cache_name(&c[k], nm, sizeof nm);
            so_t(o, C_DEF, "  "); so_t(o, C_VALUE, nm);
            so_tab(o);
            {
                char sz[32], inst[16] = "";
                fmt_bytes(atof(c[k].size) * 1024, sz, sizeof sz);
                if (cpu == 0 && sh) snprintf(inst, sizeof inst, "%d x ", ncpu() / sh);
                snprintf(b, sizeof b, "%s-way %s-byte  %s%s  %s sets  shared by %d CPU%s (%s)", c[k].ways, c[k].line, inst, sz,
                         c[k].sets, sh, sh == 1 ? "" : "s", c[k].shared);
            }
            so_t(o, C_BLACK, b);
            so_par(o);
        }
        {
            const char *f = kv_get(v, n, "flags");
            snprintf(b, sizeof b, "  %s  [%s%s%s%s%s%s]", kv_get(v, n, "vendor_id"), has_flag(f, "mmxext") ? "MMX+ " : "MMX ",
                     has_flag(f, "sse4_2") ? "SSE4.2 " : "", has_flag(f, "nx") ? "XD " : "", has_flag(f, "svm") ? "SVM " : has_flag(f, "vmx") ? "VMX " : "",
                     has_flag(f, "avx512f") ? "AVX512" : has_flag(f, "avx2") ? "AVX2" : "", "");
            so_t(o, C_PURPLE, b);
            so_par(o);
        }
    }
}

static void s_processor(srs_out *o)
{
    static const int tabs[] = { 200 };
    int i;
    so_tabs(o, tabs, 1);
    if (o->arg && *o->arg) { processor_block(o, arg_cpu(o)); return; }
    for (i = 0; i < ncpu(); i++) processor_block(o, i);
}

/* [cpu-levels] - cache levels (SIV "Cache-n" buttons; arg = CPU) + idle states */
static void s_cache(srs_out *o)
{
    static const int tabs[] = { 160, 230, 300, 380, 460, 560 };
    int cpu = arg_cpu(o), n, k;
    cacheinfo c[8];
    char t[96];
    snprintf(t, sizeof t, "Cache Levels of CPU-%d", cpu);
    so_siv_header(o, t);
    so_tabs(o, tabs, 6);
    so_row(o, 7, (const char *const[]){ "Cache", "Size", "Ways", "Line", "Sets", "Shared by", "CPUs" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    n = caches(cpu, c, 8);
    for (k = 0; k < n; k++) {
        char nm[64], sh[16];
        cache_name(&c[k], nm, sizeof nm);
        snprintf(sh, sizeof sh, "%d", count_list(c[k].shared));
        so_row(o, 7, (const char *const[]){ nm, c[k].size, c[k].ways, c[k].line, c[k].sets, sh, c[k].shared },
               (const int[]){ C_VALUE, C_BLACK, C_TEAL, C_TEAL, C_GRAY, C_ORANGE, C_PURPLE });
    }
    so_par(o);
    so_note(o, "Cache latency per level is measured by the Latency tool (Benchmarks & Stress > Latency).");
}

/* [cpu-levels]: C-states (cpuidle) */
static void s_cstates(srs_out *o)
{
    static const int tabs[] = { 70, 150, 360, 450, 540, 640 };
    int i, s;
    char drv[64] = "", gov[64] = "";
    so_siv_header(o, "CPU Idle Levels (C-states)");
    rd_str(SYSCPU "/cpuidle/current_driver", drv, sizeof drv);
    rd_str(SYSCPU "/cpuidle/current_governor", gov, sizeof gov);
    so_tabs(o, tabs, 6);
    so_kvf(o, "Driver", C_ORANGE, "%s   governor %s", drv, gov);
    so_par(o);
    so_row(o, 7, (const char *const[]){ "CPU", "State", "Description", "Latency", "Residency", "Usage", "Time" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < ncpu(); i++) {
        for (s = 0; s < 16; s++) {
            char d[128], nm[32], desc[96], lat[32], res[32], use[32], tm[32], cpu[16];
            snprintf(d, sizeof d, SYSCPU "/cpu%d/cpuidle/state%d", i, s);
            if (!path_exists(d)) break;
            rd_fmt(nm, sizeof nm, "%s/name", d);
            rd_fmt(desc, sizeof desc, "%s/desc", d);
            rd_fmt(lat, sizeof lat, "%s/latency", d);
            rd_fmt(res, sizeof res, "%s/residency", d);
            rd_fmt(use, sizeof use, "%s/usage", d);
            rd_fmt(tm, sizeof tm, "%s/time", d);
            { double us = atof(tm); snprintf(tm, sizeof tm, "%.1fs", us / 1e6); }
            strcat(lat, "us"); strcat(res, "us");
            if (s) cpu[0] = 0;
            else snprintf(cpu, sizeof cpu, "CPU-%d", i);
            so_row(o, 7, (const char *const[]){ cpu, nm, desc, lat, res, use, tm },
                   (const int[]){ C_LABEL, C_VALUE, C_GRAY, C_TEAL, C_TEAL, C_BLACK, C_BLACK });
        }
    }
}

/* ======================================================================
 * [features] CPUID decode
 * ====================================================================== */
typedef struct { unsigned leaf, sub; char reg; int bit; const char *name, *desc; } feat;
static const feat feats[] = {
    { 1, 0, 'd', 0, "FPU", "Floating Point Unit" }, { 1, 0, 'd', 1, "VME", "Virtual 8086 Mode Enhancements" },
    { 1, 0, 'd', 2, "DE", "Debugging Extension" }, { 1, 0, 'd', 3, "PSE", "Page Size Extension" },
    { 1, 0, 'd', 4, "TSC", "Time Stamp Counter" }, { 1, 0, 'd', 5, "MSR", "Machine Specific Registers" },
    { 1, 0, 'd', 6, "PAE", "Physical Address Extension" }, { 1, 0, 'd', 7, "MCE", "Machine Check Exception" },
    { 1, 0, 'd', 8, "CX8", "CMPXCHG8B Instruction" }, { 1, 0, 'd', 9, "APIC", "On-chip APIC Hardware" },
    { 1, 0, 'd', 11, "SEP", "Fast System Call" }, { 1, 0, 'd', 12, "MTRR", "Memory Type Range Registers" },
    { 1, 0, 'd', 13, "PGE", "Page Global Enable" }, { 1, 0, 'd', 14, "MCA", "Machine Check Architecture" },
    { 1, 0, 'd', 15, "CMOV", "Conditional Move Instruction" }, { 1, 0, 'd', 16, "PAT", "Page Attribute Table" },
    { 1, 0, 'd', 17, "PSE36", "Page Size Extensions (36-bit)" }, { 1, 0, 'd', 18, "PSN", "Processor Serial Number" },
    { 1, 0, 'd', 19, "CLFSH", "CLFLUSH Instruction" }, { 1, 0, 'd', 21, "DS", "Debug Store" },
    { 1, 0, 'd', 22, "ACPI", "Thermal Monitor and Software Clock Control" }, { 1, 0, 'd', 23, "MMX", "MMX Technology" },
    { 1, 0, 'd', 24, "FXSR", "FXSAVE and FXRSTOR Instructions" }, { 1, 0, 'd', 25, "SSE", "Streaming SIMD Extensions" },
    { 1, 0, 'd', 26, "SSE2", "Streaming SIMD Extensions 2" }, { 1, 0, 'd', 27, "SS", "Self-Snoop" },
    { 1, 0, 'd', 28, "HTT", "Multi-Threading" }, { 1, 0, 'd', 29, "TM", "Thermal Monitor" },
    { 1, 0, 'd', 31, "PBE", "Pending Break Enable" },
    { 1, 0, 'c', 0, "SSE3", "Streaming SIMD Extensions 3" }, { 1, 0, 'c', 1, "PCLMULQDQ", "Carry-less Multiplication" },
    { 1, 0, 'c', 2, "DTES64", "64-bit Debug Store" }, { 1, 0, 'c', 3, "MONITOR", "MONITOR and MWAIT Instructions" },
    { 1, 0, 'c', 4, "DS-CPL", "CPL Qualified Debug Store" }, { 1, 0, 'c', 5, "VMX", "Intel Virtual Machine Extensions" },
    { 1, 0, 'c', 6, "SMX", "Safer Mode Extensions" }, { 1, 0, 'c', 7, "EIST", "Enhanced SpeedStep Technology" },
    { 1, 0, 'c', 8, "TM2", "Thermal Monitor 2" }, { 1, 0, 'c', 9, "SSSE3", "Supplemental SSE3" },
    { 1, 0, 'c', 10, "CNXT-ID", "L1 Context ID" }, { 1, 0, 'c', 11, "SDBG", "Silicon Debug Interface" },
    { 1, 0, 'c', 12, "FMA", "Fused Multiply Add" }, { 1, 0, 'c', 13, "CX16", "CMPXCHG16B Instruction" },
    { 1, 0, 'c', 14, "xTPR", "xTPR Update Control" }, { 1, 0, 'c', 15, "PDCM", "Perfmon and Debug Capability" },
    { 1, 0, 'c', 17, "PCID", "Process Context Identifiers" }, { 1, 0, 'c', 18, "DCA", "Direct Cache Access" },
    { 1, 0, 'c', 19, "SSE4.1", "Streaming SIMD Extensions 4.1" }, { 1, 0, 'c', 20, "SSE4.2", "Streaming SIMD Extensions 4.2" },
    { 1, 0, 'c', 21, "x2APIC", "x2APIC Support" }, { 1, 0, 'c', 22, "MOVBE", "MOVBE Instruction" },
    { 1, 0, 'c', 23, "POPCNT", "POPCNT Instruction" }, { 1, 0, 'c', 24, "TSC-DL", "TSC Deadline Timer" },
    { 1, 0, 'c', 25, "AES", "Advanced Encryption Standard" }, { 1, 0, 'c', 26, "XSAVE", "XSAVE/XRSTOR Instructions" },
    { 1, 0, 'c', 27, "OSXSAVE", "CR4.OSXSAVE Read-Only Copy" }, { 1, 0, 'c', 28, "AVX", "Advanced Vector Extensions" },
    { 1, 0, 'c', 29, "F16C", "Half Precision Convert Instructions" }, { 1, 0, 'c', 30, "RDRAND", "RDRAND Instruction" },
    { 1, 0, 'c', 31, "HVM", "Hypervisor Virtual Machine" },
    { 6, 0, 'a', 0, "DTS", "Digital Thermal Sensor" }, { 6, 0, 'a', 1, "TBT", "Turbo Boost Technology" },
    { 6, 0, 'a', 2, "ARAT", "Always Running APIC Timer" }, { 6, 0, 'c', 0, "PERF", "IA32_MPERF and IA32_APERF" },
    { 7, 0, 'b', 0, "FSGSBASE", "RD/WR FSGSBASE Instructions" }, { 7, 0, 'b', 1, "TSC_ADJ", "IA32_TSC_ADJUST MSR" },
    { 7, 0, 'b', 2, "SGX", "Software Guard Extensions" }, { 7, 0, 'b', 3, "BMI1", "ANDN BEXTR BLSI BLSMK BLSR TZCNT Instructions" },
    { 7, 0, 'b', 4, "HLE", "Hardware Lock Elision" }, { 7, 0, 'b', 5, "AVX2", "Advanced Vector Extensions 2" },
    { 7, 0, 'b', 7, "SMEP", "Supervisor Mode Execution Prevention" }, { 7, 0, 'b', 8, "BMI2", "BZHI MULX PDEP PEXT RORX SARX SHLX SHRX" },
    { 7, 0, 'b', 9, "ERMS", "Enhanced REP MOVSB/STOSB" }, { 7, 0, 'b', 10, "INVPCID", "INVPCID Instruction" },
    { 7, 0, 'b', 11, "RTM", "Restricted Transactional Memory" }, { 7, 0, 'b', 12, "PQM", "Platform QoS Monitoring" },
    { 7, 0, 'b', 15, "PQE", "Platform QoS Enforcement" }, { 7, 0, 'b', 16, "AVX512F", "AVX-512 Foundation" },
    { 7, 0, 'b', 17, "AVX512DQ", "AVX-512 Doubleword and Quadword" }, { 7, 0, 'b', 18, "RDSEED", "RDSEED Instruction" },
    { 7, 0, 'b', 19, "ADX", "Multi-Precision Add-Carry" }, { 7, 0, 'b', 20, "SMAP", "Supervisor Mode Access Prevention" },
    { 7, 0, 'b', 21, "AVX512IFMA", "AVX-512 Integer Fused Multiply-Add" }, { 7, 0, 'b', 23, "CLFLUSHOPT", "CLFLUSHOPT Instruction" },
    { 7, 0, 'b', 24, "CLWB", "Cache Line Write Back" }, { 7, 0, 'b', 26, "AVX512PF", "AVX-512 Prefetch" },
    { 7, 0, 'b', 27, "AVX512ER", "AVX-512 Exponential and Reciprocal" }, { 7, 0, 'b', 28, "AVX512CD", "AVX-512 Conflict Detection" },
    { 7, 0, 'b', 29, "SHA", "SHA Extensions" }, { 7, 0, 'b', 30, "AVX512BW", "AVX-512 Byte and Word" },
    { 7, 0, 'b', 31, "AVX512VL", "AVX-512 Vector Length" },
    { 7, 0, 'c', 1, "AVX512VBMI", "AVX-512 Vector Bit Manipulation" }, { 7, 0, 'c', 2, "UMIP", "User Mode Instruction Prevention" },
    { 7, 0, 'c', 3, "PKU", "Memory Protection Keys" }, { 7, 0, 'c', 4, "OSPKE", "OS has set CR4.PKE" },
    { 7, 0, 'c', 6, "AVX512VBMI2", "AVX-512 Vector Bit Manipulation 2" }, { 7, 0, 'c', 7, "CET_SS", "CET Shadow Stack" },
    { 7, 0, 'c', 8, "GFNI", "Galois Field Instructions" }, { 7, 0, 'c', 9, "VAES", "Vector AES" },
    { 7, 0, 'c', 10, "VPCLMULQDQ", "Vector Carry-less Multiplication" }, { 7, 0, 'c', 11, "AVX512VNNI", "AVX-512 Vector Neural Network" },
    { 7, 0, 'c', 12, "AVX512BITALG", "AVX-512 BITALG Instructions" }, { 7, 0, 'c', 14, "AVX512VPOPCNTDQ", "AVX-512 Vector Population Count" },
    { 7, 0, 'c', 16, "LA57", "5-level Paging" }, { 7, 0, 'c', 22, "RDPID", "RDPID and IA32_TSC_AUX" },
    { 7, 0, 'c', 27, "MOVDIRI", "MOVDIRI Instruction" }, { 7, 0, 'c', 28, "MOVDIR64B", "MOVDIR64B Instruction" },
    { 7, 0, 'd', 2, "AVX512-4VNNIW", "AVX-512 4-register Neural Network" }, { 7, 0, 'd', 3, "AVX512-4FMAPS", "AVX-512 4-register FMA Single" },
    { 7, 0, 'd', 4, "FSRM", "Fast Short REP MOV" }, { 7, 0, 'd', 8, "AVX512-VP2I", "AVX-512 VP2 Intersect" },
    { 7, 0, 'd', 10, "MD_CLEAR", "VERW Clears CPU Buffers" }, { 7, 0, 'd', 14, "SERIALIZE", "SERIALIZE Instruction" },
    { 7, 0, 'd', 15, "HYBRID", "Hybrid Processor" }, { 7, 0, 'd', 18, "PCONFIG", "PCONFIG Instruction" },
    { 7, 0, 'd', 20, "CET_IBT", "CET Indirect Branch Tracking" }, { 7, 0, 'd', 26, "IBRS", "Indirect Branch Restricted Speculation" },
    { 7, 0, 'd', 27, "STIBP", "Single Thread Indirect Branch Predictor" }, { 7, 0, 'd', 28, "L1D_FLUSH", "Level 1 Data Cache Flush" },
    { 7, 0, 'd', 29, "IA32_AC", "IA32_ARCH_CAPABILITIES MSR" }, { 7, 0, 'd', 31, "SSBD", "Speculative Store Bypass Disable" },
    { 7, 1, 'a', 4, "AVX-VNNI", "AVX Vector Neural Network" }, { 7, 1, 'a', 5, "AVX512-BF16", "BFloat16 Vector Neural Network" },
    { 0x80000001, 0, 'c', 0, "LAHF64", "LAHF/SAHF in 64-bit Mode" }, { 0x80000001, 0, 'c', 1, "CMP_LEGACY", "Core Multi-Processing Legacy Mode" },
    { 0x80000001, 0, 'c', 2, "SVM", "AMD Secure Virtual Machine" }, { 0x80000001, 0, 'c', 3, "EXTAPIC", "Extended APIC Space" },
    { 0x80000001, 0, 'c', 4, "CR8L", "LOCK MOV CR0 means MOV CR8" }, { 0x80000001, 0, 'c', 5, "ABM", "Advanced Bit Manipulation (LZCNT)" },
    { 0x80000001, 0, 'c', 6, "SSE4A", "SSE4A Instructions" }, { 0x80000001, 0, 'c', 7, "MISALIGNSSE", "Misaligned SSE Mode" },
    { 0x80000001, 0, 'c', 8, "3DNOWPREF", "PREFETCH and PREFETCHW" }, { 0x80000001, 0, 'c', 9, "OSVW", "OS Visible Workaround" },
    { 0x80000001, 0, 'c', 10, "IBS", "Instruction Based Sampling" }, { 0x80000001, 0, 'c', 11, "XOP", "Extended Operations" },
    { 0x80000001, 0, 'c', 12, "SKINIT", "SKINIT and STGI" }, { 0x80000001, 0, 'c', 13, "WDT", "Watchdog Timer" },
    { 0x80000001, 0, 'c', 15, "LWP", "Light Weight Profiling" }, { 0x80000001, 0, 'c', 16, "FMA4", "4-operand FMA" },
    { 0x80000001, 0, 'c', 17, "TCE", "Translation Cache Extension" }, { 0x80000001, 0, 'c', 21, "TBM", "Trailing Bit Manipulation" },
    { 0x80000001, 0, 'c', 22, "TOPOEXT", "Topology Extensions" }, { 0x80000001, 0, 'c', 23, "PERFCTR_CORE", "Core Performance Counter Extensions" },
    { 0x80000001, 0, 'c', 24, "PERFCTR_NB", "NB Performance Counter Extensions" }, { 0x80000001, 0, 'c', 26, "BPEXT", "Data Breakpoint Extensions" },
    { 0x80000001, 0, 'c', 27, "PTSC", "Performance Time-Stamp Counter" }, { 0x80000001, 0, 'c', 28, "PERFCTR_LLC", "L2I Performance Counter Extensions" },
    { 0x80000001, 0, 'c', 29, "MWAITX", "MONITORX and MWAITX" },
    { 0x80000001, 0, 'd', 11, "SYSCALL", "SYSCALL and SYSRET" }, { 0x80000001, 0, 'd', 20, "NX", "No-Execute Page Protection (XD)" },
    { 0x80000001, 0, 'd', 22, "MMXEXT", "AMD MMX Extensions (MMX+)" }, { 0x80000001, 0, 'd', 25, "FFXSR", "Fast FXSAVE/FXRSTOR" },
    { 0x80000001, 0, 'd', 26, "PAGE1GB", "1GB Pages" }, { 0x80000001, 0, 'd', 27, "RDTSCP", "RDTSCP Instruction" },
    { 0x80000001, 0, 'd', 29, "LM", "Long Mode (AMD64 / x86-64)" }, { 0x80000001, 0, 'd', 30, "3DNOWEXT", "3DNow! Extensions" },
    { 0x80000001, 0, 'd', 31, "3DNOW", "3DNow! Instructions" },
    { 0x80000007, 0, 'd', 8, "INVTSC", "Invariant TSC" }, { 0x80000007, 0, 'd', 9, "CPB", "Core Performance Boost" },
    { 0x80000007, 0, 'd', 12, "PROC_FEEDBACK", "Processor Feedback Interface" },
    { 0x80000008, 0, 'b', 0, "CLZERO", "CLZERO Instruction" }, { 0x80000008, 0, 'b', 4, "RDPRU", "RDPRU Instruction" },
    { 0x80000008, 0, 'b', 9, "WBNOINVD", "WBNOINVD Instruction" }, { 0x80000008, 0, 'b', 12, "AMD_IBPB", "Indirect Branch Prediction Barrier" },
    { 0x80000008, 0, 'b', 14, "AMD_IBRS", "Indirect Branch Restricted Speculation" }, { 0x80000008, 0, 'b', 15, "AMD_STIBP", "Single Thread Indirect Branch Predictor" },
    { 0x80000008, 0, 'b', 24, "AMD_SSBD", "Speculative Store Bypass Disable" }, { 0x80000008, 0, 'b', 26, "AMD_SSB_NO", "Not affected by Speculative Store Bypass" },
    { 0x80000008, 0, 'b', 27, "CPPC", "Collaborative Processor Performance Control" },
    { 0x8000000A, 0, 'd', 0, "NPT", "Nested Paging (AMD RVI)" }, { 0x8000000A, 0, 'd', 3, "NRIPS", "Next RIP Save" },
    { 0x8000000A, 0, 'd', 13, "AVIC", "AMD Virtual Interrupt Controller" }, { 0x8000000A, 0, 'd', 16, "VGIF", "Virtual GIF" },
    { 0x8000001F, 0, 'a', 0, "SME", "Secure Memory Encryption" }, { 0x8000001F, 0, 'a', 1, "SEV", "Secure Encrypted Virtualization" },
    { 0x8000001F, 0, 'a', 3, "SEV-ES", "SEV Encrypted State" }, { 0x8000001F, 0, 'a', 4, "SEV-SNP", "SEV Secure Nested Paging" },
    { 0, 0, 0, 0, NULL, NULL }
};

static int feat_on(const feat *f, unsigned maxb, unsigned maxe)
{
    unsigned r[4];
    if (f->leaf < 0x80000000 ? f->leaf > maxb : f->leaf > maxe) return 0;
    cpuid(f->leaf, f->sub, r);
    return (int)((f->reg == 'a' ? r[0] : f->reg == 'b' ? r[1] : f->reg == 'c' ? r[2] : r[3]) >> f->bit & 1);
}

static void s_features(srs_out *o)
{
    static const int tabs[] = { 110, 420, 530, 840 };
    unsigned r[4], maxb, maxe;
    int i, n = 0, on = 0;
    cpuid(0, 0, r); maxb = r[0];
    cpuid(0x80000000, 0, r); maxe = r[0];
    for (n = 0; feats[n].name; n++) on += feat_on(&feats[n], maxb, maxe);
    so_siv_header(o, "CPUID Features");
    so_tabs(o, tabs, 4);
    so_f(o, C_TEAL, "%d of %d features present on CPU-0  (%s)", on, n, sys_cpu_name());
    so_par(o); so_par(o);
    so_row(o, 4, (const char *const[]){ "Feature", "CPUID Feature Description", "Feature", "CPUID Feature Description" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    so_par(o);
    for (i = 0; i < (n + 1) / 2; i++) {
        int k;
        for (k = 0; k < 2; k++) {
            int idx = i + k * ((n + 1) / 2), f;
            if (idx >= n) break;
            f = feat_on(&feats[idx], maxb, maxe);
            if (k) so_tab(o);
            so_t(o, f ? C_VALUE : C_GRAY, feats[idx].name);
            so_tab(o);
            so_check(o, f);
            so_t(o, f ? C_BLACK : C_GRAY, feats[idx].desc);
        }
        so_par(o);
    }
    so_board_footer(o);
}

/* [present] - SIV lists Windows IsProcessorFeaturePresent(PF_*); Linux equivalents are /proc/cpuinfo flags */
static void s_present(srs_out *o)
{
    static const struct { int pf; const char *name, *flag; } pf[] = {
        { 0, "PF_FLOATING_POINT_PRECISION_ERRATA", "fdiv_bug" }, { 1, "PF_FLOATING_POINT_EMULATED", "-fpu" },
        { 2, "PF_COMPARE_EXCHANGE_DOUBLE", "cx8" }, { 3, "PF_MMX_INSTRUCTIONS_AVAILABLE", "mmx" },
        { 6, "PF_XMMI_INSTRUCTIONS_AVAILABLE", "sse" }, { 7, "PF_3DNOW_INSTRUCTIONS_AVAILABLE", "3dnow" },
        { 8, "PF_RDTSC_INSTRUCTION_AVAILABLE", "tsc" }, { 9, "PF_PAE_ENABLED", "pae" },
        { 10, "PF_XMMI64_INSTRUCTIONS_AVAILABLE", "sse2" }, { 11, "PF_SSE_DAZ_MODE_AVAILABLE", "sse2" },
        { 12, "PF_NX_ENABLED", "nx" }, { 13, "PF_SSE3_INSTRUCTIONS_AVAILABLE", "pni" },
        { 14, "PF_COMPARE_EXCHANGE128", "cx16" }, { 17, "PF_XSAVE_ENABLED", "xsave" },
        { 20, "PF_SECOND_LEVEL_ADDRESS_TRANSLATION", "npt" }, { 21, "PF_VIRT_FIRMWARE_ENABLED", "svm" },
        { 22, "PF_RDWRFSGSBASE_AVAILABLE", "fsgsbase" }, { 23, "PF_FASTFAIL_AVAILABLE", "lm" },
        { 28, "PF_RDRAND_INSTRUCTION_AVAILABLE", "rdrand" }, { 32, "PF_RDTSCP_INSTRUCTION_AVAILABLE", "rdtscp" },
        { 33, "PF_RDPID_INSTRUCTION_AVAILABLE", "rdpid" }, { 35, "PF_MONITORX_INSTRUCTION_AVAILABLE", "mwaitx" },
        { 36, "PF_SSSE3_INSTRUCTIONS_AVAILABLE", "ssse3" }, { 37, "PF_SSE4_1_INSTRUCTIONS_AVAILABLE", "sse4_1" },
        { 38, "PF_SSE4_2_INSTRUCTIONS_AVAILABLE", "sse4_2" }, { 39, "PF_AVX_INSTRUCTIONS_AVAILABLE", "avx" },
        { 40, "PF_AVX2_INSTRUCTIONS_AVAILABLE", "avx2" }, { 41, "PF_AVX512F_INSTRUCTIONS_AVAILABLE", "avx512f" },
        { 42, "PF_ERMS_AVAILABLE", "erms" }, { -1, NULL, NULL } };
    static const int tabs[] = { 60, 400, 520 };
    int i;
    const char *f = flags();
    so_siv_header(o, "Processor Features Present");
    so_tabs(o, tabs, 3);
    so_t(o, C_TEAL, "  CPU-0  "); so_t(o, C_BLACK, sys_cpu_name()); so_par(o); so_par(o);
    so_row(o, 3, (const char *const[]){ "  PF", "Windows feature (SIV)", "Linux flag" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; pf[i].name; i++) {
        int on = pf[i].flag[0] == '-' ? !has_flag(f, pf[i].flag + 1) : has_flag(f, pf[i].flag);
        char n[16];
        snprintf(n, sizeof n, "  |C|%d", pf[i].pf);
        so_t(o, C_GRAY, n); so_tab(o); so_check(o, on); so_t(o, on ? C_BLACK : C_GRAY, pf[i].name); so_tab(o);
        so_t(o, C_PURPLE, pf[i].flag); so_par(o);
    }
    so_board_footer(o);
}

/* [cpu-bits] - SIV shows the registry CPU description + Windows FeatureSet bits; Linux: cpuinfo fields + flags */
/* a long word list (cpuinfo flags) in lines of about 90 characters, every line under the first (2.4: was one long line) */
static void cpu_words(srs_out *o, const char *key, const char *list)
{
    char line[128] = "", w[64];
    const char *p = list;
    int first = 1, k;
    for (;;) {
        while (*p == ' ') p++;
        for (k = 0; *p && *p != ' ' && k < (int)sizeof w - 1; k++) w[k] = *p++;
        w[k] = 0;
        if (*line && (!k || strlen(line) + 1 + (size_t)k > 90)) {
            so_tab(o); so_t(o, C_VALUE, first ? key : ""); so_tab(o); so_m(o, C_PURPLE, line); so_par(o);
            first = 0; line[0] = 0;
        }
        if (!k) break;
        if (*line) strcat(line, " ");
        strcat(line, w);
    }
    if (first) { so_tab(o); so_t(o, C_VALUE, key); so_tab(o); so_m(o, C_PURPLE, "-"); so_par(o); }
}

static void s_cpu_bits(srs_out *o)
{
    static const int tabs[] = { 160, 280 };
    static const char *const keys[] = { "model name", "vendor_id", "cpu family", "model", "stepping", "microcode", "cpu MHz",
                                        "cache size", "physical id", "siblings", "core id", "cpu cores", "apicid", "initial apicid",
                                        "fpu", "fpu_exception", "cpuid level", "wp", "bugs", "bogomips", "TLB size",
                                        "clflush size", "cache_alignment", "address sizes", "power management", NULL };
    kvp v[40];
    int n = cpuinfo_cpu(arg_cpu(o), v, 40), i;
    so_tabs(o, tabs, 2);
    so_f(o, C_LABEL, "CPU-%d", arg_cpu(o)); so_tab(o); so_t(o, C_TEAL, "/proc/cpuinfo"); so_par(o); so_par(o);
    for (i = 0; keys[i]; i++) { so_t(o, C_DEF, ""); so_tab(o); so_t(o, C_VALUE, keys[i]); so_tab(o); so_t(o, C_BLACK, kv_get(v, n, keys[i])); so_par(o); }
    so_par(o);
    cpu_words(o, "flags", kv_get(v, n, "flags"));
    if (*kv_get(v, n, "vmx flags")) cpu_words(o, "vmx flags", kv_get(v, n, "vmx flags"));   /* Intel only */
}

/* ======================================================================
 * [cpuid] raw dump (arg = CPU)
 * ====================================================================== */
static int sub_leaves(unsigned leaf)
{
    switch (leaf) {
    case 4: case 0xB: case 0x1F: case 0x8000001D: return 8;
    case 7: return 2;
    case 0xD: return 20;
    case 0xF: case 0x10: case 0x14: case 0x17: case 0x18: case 0x80000020: case 0x80000026: return 4;
    default: return 1;
    }
}

static void s_cpuid(srs_out *o)
{
    static const int tabs[] = { 120, 200, 290, 380, 470, 560 };
    int cpu = arg_cpu(o);
    unsigned r[4], maxb, maxe, l, s;
    char hz[32], t[128];
    if (cpu >= ncpu()) cpu = 0;
    pin_to(cpu);
    cpuid(0, 0, r); maxb = r[0];
    cpuid(0x80000000, 0, r); maxe = r[0];
    freq_str(cpu, "scaling_cur_freq", hz, sizeof hz);
    snprintf(t, sizeof t, "CPU-%d %s  %s", cpu, sys_cpu_name(), hz);
    so_tabs(o, tabs, 6);
    so_t(o, C_LABEL, t); so_par(o); so_par(o);
    so_row(o, 7, (const char *const[]){ "Leaf", "Sub", "EAX", "EBX", "ECX", "EDX", "ASCII" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (l = 0; l <= maxe && l != 0x80000000 + 0x100; l = (l == maxb ? 0x80000000 : l + 1)) {
        if (l > maxb && l < 0x80000000) l = 0x80000000;
        for (s = 0; s < (unsigned)sub_leaves(l); s++) {
            char c[7][24], asc[17];
            int k;
            cpuid(l, s, r);
            if (s && !r[0] && !r[1] && !r[2] && !r[3]) break;
            snprintf(c[0], 24, "%08X", l);
            snprintf(c[1], 24, "%u", s);
            for (k = 0; k < 4; k++) snprintf(c[2 + k], 24, "%08X", r[k]);
            for (k = 0; k < 16; k++) { unsigned char ch = (unsigned char)(r[k / 4] >> ((k % 4) * 8)); asc[k] = ch >= 32 && ch < 127 ? (char)ch : '.'; }
            asc[16] = 0;
            snprintf(c[6], 24, "%s", asc);
            so_row(o, 7, (const char *const[]){ c[0], c[1], c[2], c[3], c[4], c[5], c[6] },
                   (const int[]){ C_PURPLE, C_GRAY, C_BLACK, C_BLACK, C_BLACK, C_BLACK, C_TEAL });
        }
        if (l == maxe) break;
    }
    unpin();
}

static void s_cpuid0(srs_out *o)
{
    static const int tabs[] = { 200 };
    unsigned r[4];
    char vend[13], brand[49];
    int i;
    cpuid(0, 0, r);
    memcpy(vend, &r[1], 4); memcpy(vend + 4, &r[3], 4); memcpy(vend + 8, &r[2], 4); vend[12] = 0;
    so_tabs(o, tabs, 1);
    so_kvf(o, "Maximum standard leaf", C_PURPLE, "%08X", r[0]);
    so_kv(o, "Vendor string", C_BLACK, vend);
    cpuid(0x80000000, 0, r);
    so_kvf(o, "Maximum extended leaf", C_PURPLE, "%08X", r[0]);
    for (i = 0; i < 3; i++) cpuid(0x80000002 + (unsigned)i, 0, (unsigned *)(brand + i * 16));
    brand[48] = 0;
    for (i = 47; i >= 0 && (brand[i] == ' ' || !brand[i]); i--) brand[i] = 0;
    so_kv(o, "Brand string", C_BLACK, brand);
    cpuid(1, 0, r);
    so_kvf(o, "Signature (leaf 1 EAX)", C_TEAL, "%08X  family %u  model %u  stepping %u", r[0],
           ((r[0] >> 8) & 0xF) + ((r[0] >> 20) & 0xFF), ((r[0] >> 4) & 0xF) | (((r[0] >> 16) & 0xF) << 4), r[0] & 0xF);
}

/* ======================================================================
 * clocks, speeds, timer, volts, microcode, speculation, boost, numa
 * ====================================================================== */
static void clocks_vs_stock(srs_out *o);

static void pmc_show_clocks(srs_out *o);   /* 2.6.0, after the PM table reader below */
static void s_cpu_speeds(srs_out *o)
{
    static const int tabs[] = { 70, 160, 250, 340, 430, 520, 620, 760 };
    int i;
    char drv[64] = "", boost[16] = "";
    so_siv_header(o, "CPU Speeds");
    rd_str(SYSCPU "/cpu0/cpufreq/scaling_driver", drv, sizeof drv);
    rd_str(SYSCPU "/cpufreq/boost", boost, sizeof boost);
    so_tabs(o, tabs, 8);
    so_kvf(o, "Driver", C_ORANGE, "%s   boost %s", drv, *boost ? (atoi(boost) ? "on" : "off") : "-");
    so_par(o);
    so_row(o, 9, (const char *const[]){ "CPU", "Current", "Average", "Minimum", "Maximum", "HW Min", "HW Max", "Governor", "EPP" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < ncpu(); i++) {
        char c[9][64];
        const char *cells[9];
        int k;
        snprintf(c[0], 64, "CPU-%d", i);
        freq_str(i, "scaling_cur_freq", c[1], 64);
        freq_str(i, "cpuinfo_avg_freq", c[2], 64);
        freq_str_r(i, "scaling_min_freq", c[3], 64);
        freq_str_r(i, "scaling_max_freq", c[4], 64);
        freq_str_r(i, "cpuinfo_min_freq", c[5], 64);
        freq_str_r(i, "cpuinfo_max_freq", c[6], 64);
        rd_fmt(c[7], 64, SYSCPU "/cpu%d/cpufreq/scaling_governor", i);
        rd_fmt(c[8], 64, SYSCPU "/cpu%d/cpufreq/energy_performance_preference", i);
        for (k = 0; k < 9; k++) cells[k] = *c[k] ? c[k] : "-";
        so_row(o, 9, cells, (const int[]){ C_LABEL, C_BLACK, C_BLACK, C_GRAY, C_GRAY, C_TEAL, C_TEAL, C_ORANGE, C_ORANGE });
    }
    clock_ratio_note(o, "Minimum, Maximum, HW Min and HW Max", 1);
    pmc_show_clocks(o);
    clocks_vs_stock(o);
}

static double measure_tsc_mhz(void)
{
    struct timespec a, b;
    unsigned long long t0, t1;
    clock_gettime(CLOCK_MONOTONIC_RAW, &a);
    t0 = __rdtsc();
    do clock_gettime(CLOCK_MONOTONIC_RAW, &b); while ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec) < 50e6);
    t1 = __rdtsc();
    return (double)(t1 - t0) / (((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 1e3);
}

static void s_cpu_timer(srs_out *o)
{
    static const int tabs[] = { 200 };
    char cur[64] = "", avail[256] = "", b[128];
    const char *f = flags();
    struct timespec res;
    so_siv_header(o, "CPU Timers");
    so_tabs(o, tabs, 1);
    rd_str("/sys/devices/system/clocksource/clocksource0/current_clocksource", cur, sizeof cur);
    rd_str("/sys/devices/system/clocksource/clocksource0/available_clocksource", avail, sizeof avail);
    so_kv(o, "Clock source", C_ORANGE, cur);
    so_kv(o, "Available", C_VALUE, avail);
    snprintf(b, sizeof b, "%.3f MHz (measured over 50 ms)", measure_tsc_mhz());
    so_kv(o, "TSC frequency", C_BLACK, b);
    so_t(o, C_LABEL, "TSC properties"); so_tab(o);
    so_check(o, has_flag(f, "constant_tsc")); so_t(o, C_VALUE, "constant  ");
    so_check(o, has_flag(f, "nonstop_tsc")); so_t(o, C_VALUE, "nonstop  ");
    so_check(o, has_flag(f, "tsc_known_freq")); so_t(o, C_VALUE, "known freq  ");
    so_check(o, has_flag(f, "rdtscp")); so_t(o, C_VALUE, "RDTSCP");
    so_par(o);
    clock_getres(CLOCK_MONOTONIC, &res);
    so_kvf(o, "CLOCK_MONOTONIC res", C_BLACK, "%ld ns", res.tv_nsec);
    so_kvf(o, "USER_HZ (clock ticks/s)", C_BLACK, "%ld", sysconf(_SC_CLK_TCK));
    {   /* CONFIG_HZ (timer interrupt rate): kernel config from the build tree / /boot, else zcat /proc/config.gz */
        struct utsname u;
        char p[400], *t = NULL, *h;
        const char *const zc[] = { "zcat", "/proc/config.gz", NULL };
        int ok = 0;
        uname(&u);
        snprintf(p, sizeof p, "/usr/lib/modules/%s/build/.config", u.release);
        if (rd_all(p, &t) < 0) { snprintf(p, sizeof p, "/boot/config-%s", u.release); if (rd_all(p, &t) < 0) t = NULL; }
        if (!t && path_exists("/proc/config.gz")) { if (run_out(&t, zc) != 0) { free(t); t = NULL; } }
        if (t && (h = strstr(t, "\nCONFIG_HZ="))) { so_kvf(o, "Kernel HZ (CONFIG_HZ)", C_BLACK, "%ld", atol(h + 11)); ok = 1; }
        if (!ok) so_kv(o, "Kernel HZ (CONFIG_HZ)", C_GRAY, "kernel config not available");
        free(t);
    }
    if (rd_str("/sys/devices/system/clockevents/clockevent0/current_device", b, sizeof b)) so_kv(o, "Clock event", C_VALUE, b);
}

static void s_microcode(srs_out *o)
{
    static const int tabs[] = { 100, 220 };
    int i;
    so_siv_header(o, "CPU Microcode");
    so_tabs(o, tabs, 2);
    so_row(o, 2, (const char *const[]){ "CPU", "Version" }, (const int[]){ C_LABEL, C_LABEL });
    for (i = 0; i < ncpu(); i++) {
        char v[64] = "", n[16];
        rd_fmt(v, sizeof v, SYSCPU "/cpu%d/microcode/version", i);
        snprintf(n, sizeof n, "CPU-%d", i);
        so_row(o, 2, (const char *const[]){ n, *v ? v : "-" }, (const int[]){ C_LABEL, C_PURPLE });
    }
}

static void s_speculation(srs_out *o)
{
    static const int tabs[] = { 260 };
    char **e;
    int n = dir_list(SYSCPU "/vulnerabilities", &e), i;
    so_siv_header(o, "Speculative Execution Mitigations");
    so_tabs(o, tabs, 1);
    for (i = 0; i < n; i++) {
        char v[512], p[256];
        snprintf(p, sizeof p, SYSCPU "/vulnerabilities/%s", e[i]);
        rd_str(p, v, sizeof v);
        so_kv(o, e[i], !strncmp(v, "Not affected", 12) ? C_GREEN : !strncmp(v, "Vulnerable", 10) ? C_RED : C_ORANGE, v);
    }
    dir_free(e, n);
    {
        char cmd[2048] = "";
        rd_str("/proc/cmdline", cmd, sizeof cmd);
        so_par(o);
        so_kv(o, "Kernel command line", C_GRAY, cmd);
    }
}

static void s_turbo(srs_out *o)
{
    static const int tabs[] = { 260 };
    char b[256];
    so_siv_header(o, "Turbo Boost / Core Performance Boost");
    so_tabs(o, tabs, 1);
    so_t(o, C_LABEL, "CPB (CPUID 80000007 EDX bit 9)"); so_tab(o);
    { unsigned r[4]; cpuid(0x80000007, 0, r); so_check(o, (int)(r[3] >> 9 & 1)); }
    so_par(o);
    if (rd_str(SYSCPU "/cpufreq/boost", b, sizeof b)) so_kv(o, "cpufreq boost", atoi(b) ? C_GREEN : C_RED, atoi(b) ? "enabled" : "disabled");
    if (rd_str(SYSCPU "/amd_pstate/status", b, sizeof b)) so_kv(o, "amd_pstate status", C_ORANGE, b);
    if (rd_str(SYSCPU "/amd_pstate/prefcore", b, sizeof b)) so_kv(o, "amd_pstate prefcore", C_ORANGE, b);
    if (rd_str(SYSCPU "/cpu0/cpufreq/amd_pstate_max_freq", b, sizeof b)) { char h[32]; fmt_hz(atof(b) * 1000, h, sizeof h); so_kv(o, "Maximum boost frequency", C_BLACK, h); }
    if (rd_str(SYSCPU "/cpu0/cpufreq/amd_pstate_lowest_nonlinear_freq", b, sizeof b)) { char h[32]; fmt_hz(atof(b) * 1000, h, sizeof h); so_kv(o, "Lowest non-linear frequency", C_BLACK, h); }
    if (rd_str(SYSCPU "/cpu0/cpufreq/cpuinfo_max_freq", b, sizeof b)) { char h[32]; fmt_hz(atof(b) * 1000, h, sizeof h); so_kv(o, "cpuinfo_max_freq", C_BLACK, h); }
}

static void s_amd_cpu(srs_out *o)
{
    static const int tabs[] = { 70, 170, 270, 380, 480, 600 };
    int i;
    char b[128];
    so_siv_header(o, "AMD Ryzen Power Management (amd_pstate / CPPC)");
    so_tabs(o, tabs, 6);
    if (!rd_str(SYSCPU "/amd_pstate/status", b, sizeof b)) { so_err(o, "amd_pstate driver not active"); return; }
    so_kvf(o, "Mode", C_ORANGE, "%s", b);
    so_par(o);
    so_row(o, 7, (const char *const[]){ "CPU", "Highest perf", "Ranking", "Max freq", "Nonlinear", "EPP", "HW prefcore" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < ncpu(); i++) {
        char c[7][64];
        const char *cells[7];
        int k;
        snprintf(c[0], 64, "CPU-%d", i);
        rd_fmt(c[1], 64, SYSCPU "/cpu%d/cpufreq/amd_pstate_highest_perf", i);
        rd_fmt(c[2], 64, SYSCPU "/cpu%d/cpufreq/amd_pstate_prefcore_ranking", i);
        freq_str(i, "amd_pstate_max_freq", c[3], 64);
        freq_str(i, "amd_pstate_lowest_nonlinear_freq", c[4], 64);
        rd_fmt(c[5], 64, SYSCPU "/cpu%d/cpufreq/energy_performance_preference", i);
        rd_fmt(c[6], 64, SYSCPU "/cpu%d/cpufreq/amd_pstate_hw_prefcore", i);
        for (k = 0; k < 7; k++) cells[k] = *c[k] ? c[k] : "-";
        so_row(o, 7, cells, (const int[]){ C_LABEL, C_BLACK, C_ORANGE, C_BLACK, C_GRAY, C_TEAL, C_TEAL });
    }
}

/* AMD SMU via the ryzen_smu driver (read-only attributes; the folder is cpm_report_dir's, 4.0) */

/* the codename as a name: cpm_codename_text (cpu_pm.c, 4.0; the same list 2.6.0 had here) */

/* a ryzen_smu attribute's first line, trimmed (as rd_str gives it), read with open / read through cpu_pm.c; 1 = read */
static int rsmu_str(const char *dir, const char *name, char *buf, size_t sz)
{
    ssize_t n = cpm_read_file(dir, name, buf, sz - 1);
    char *nl;
    size_t l, i = 0;
    if (n <= 0) { buf[0] = 0; return 0; }
    buf[n] = 0;
    if ((nl = strchr(buf, '\n'))) nl[1] = 0;
    l = strlen(buf);
    while (l && isspace((unsigned char)buf[l - 1])) buf[--l] = 0;
    while (buf[i] && isspace((unsigned char)buf[i])) i++;
    if (i) memmove(buf, buf + i, l - i + 1);
    return 1;
}

static void s_amd_smu(srs_out *o)
{
    static const int tabs[] = { 220 };
    /* "version" is the SMU firmware version (the driver has no smu_version attribute) */
    static const char *const attrs[] = { "drv_version", "codename", "version", "mp1_if_version", "pm_table_version", "pm_table_size", NULL };
    static const char *const labels[] = { "Driver version", "Codename", "SMU firmware version", "MP1 interface version", "PM table version", "PM table size", NULL };
    int i;
    char why[200], msg[300];
    const char *dir = cpm_report_dir(why, sizeof why);   /* 4.0: SRS_RSMU_DIR, and never the real driver in a test */
    so_siv_header(o, "AMD SMU");
    so_tabs(o, tabs, 1);
    if (!dir) { so_err(o, why); return; }
    if (!path_exists(dir)) { snprintf(msg, sizeof msg, "ryzen_smu driver not loaded (%s absent)", dir); so_err(o, msg); return; }
    for (i = 0; attrs[i]; i++) {
        char v[128] = "";
        if (!strcmp(attrs[i], "pm_table_version") || !strcmp(attrs[i], "pm_table_size")) {
            unsigned char raw[16];
            ssize_t n = cpm_read_file(dir, attrs[i], raw, sizeof raw);
            if (n == 4) { unsigned x; memcpy(&x, raw, 4); snprintf(v, sizeof v, "0x%08X (%u)", x, x); }
            else if (n == 8) { unsigned long long x; memcpy(&x, raw, 8); snprintf(v, sizeof v, "%llu bytes", x); }
        } else rsmu_str(dir, attrs[i], v, sizeof v);
        if (!strcmp(attrs[i], "codename")) { char t[128]; cpm_codename_text(v, t, sizeof t); snprintf(v, sizeof v, "%s", t); }
        so_kv(o, labels[i], C_BLACK, *v ? v : "-");
    }
    so_par(o);
    so_note(o, "Read-only: this page sends no SMU commands (rsmu_cmd / mp1_smu_cmd / smn are not touched here); the Core Cycler's "
               "CO read sends one read message per core through srs-burnerd.");
}

/* ----------------------------------------------------------------------
 * [cpu-clocks] second table (2.2): each clock at stock (the 100 MHz reference clock) next to what
 * is in effect now, for a PC run with another base clock (BCLK / AM5 eCLK, e.g. 105 MHz).
 * Base clock: measured, the way LSA does it - the invariant TSC runs at the nominal clock, and ACPI
 * CPPC nominal_freq is that clock at a 100 MHz reference, so base = TSC x 100 / nominal_freq.
 * Measured once per run (50 ms). Core clocks follow the base clock; cpufreq's limits are worked out
 * at 100 MHz, so they are scaled by the measured ratio. FCLK / UCLK / MCLK: what the SMU reports in
 * its PM table (ryzen_smu, read-only); software cannot measure them, so no difference is claimed.
 * ---------------------------------------------------------------------- */
static double base_clock_mhz(double *tsc_out, double *nom_out)
{
    return cpu_clock_base_mhz(tsc_out, nom_out);   /* shared with the Performance page (2.6.0) */
}

/* FCLK / UCLK / MCLK in MHz from the PM table: 1 if this table layout is known and the values make
   sense. Known: Zen 4 desktop (Raphael, ryzen_smu codename 20; PM table 0x5401xx): floats 70 / 74 / 78.
   The map and the reader are cpu_pm.c's (4.0); the gate here is the one this function always had: any 0x5401xx table, no
   core-count limit, so FCLK / UCLK / MCLK still show on 12- and 16-core Ryzen 7000. The gate runs on the header, before
   pm_table is read (no SMU transfer for an unknown layout), as before 4.0. */
static int smu_fabric_clocks(double *fclk, double *uclk, double *mclk, char *why, size_t wn)
{
    const char *dir = cpm_report_dir(why, wn);
    cpm_vals v;
    if (!dir) return 0;
    if (cpm_load_fabric(dir, &v, why, wn) != 0) return 0;   /* the layout gate runs before pm_table is read */
    *fclk = v.v[CPMF_FCLK]; *uclk = v.v[CPMF_UCLK]; *mclk = v.v[CPMF_MCLK];
    return 1;
}

/* 2.6.0: CPU telemetry from the SMU PM table (ryzen_smu, read-only; the driver fetches a fresh table on each read).
   Only the layout checked on real hardware is trusted: version 0x540104 (Zen 4 desktop, Raphael) with up to 8 cores,
   whose per-core arrays have 8 slots. Positions (32-bit floats): 2 PPT limit (W), 3 PPT now (W), 11 hotspot (°C),
   271 VCORE (V, telemetry), 275 VID (V, requested), 301-308 core voltage, 309-316 core temperature, 317-324 core
   effective clock (GHz). Checked on a 7800X3D against the Super-I/O Vcore, k10temp Tctl and cpufreq; indices as
   listed by QTuxTimings / TuxTimings (facts only). Every value is range-checked: < 0 = not valid. */
#define PMC_MAXC CPM_MAXC
typedef struct {
    double ppt, ppt_lim, hotspot, vcore, vid;
    int ncore;
    double cv[PMC_MAXC], ct[PMC_MAXC], cf[PMC_MAXC];
} pm_cpu;

static int physical_cores(void)
{
    int i, n = 0, seen[256] = { 0 };
    for (i = 0; i < ncpu() && i < 256; i++) {
        long c = topo(i, "core_id"), pk = topo(i, "physical_package_id");
        if (c >= 0 && c < 256 && pk <= 0 && !seen[c]) { seen[c] = 1; n++; }
    }
    return n;
}

/* a decoded field as this file's code always had it: the value, or -1 = not valid / not mapped */
static double pmc_v(const cpm_vals *v, int id) { return v->have[id] == CPM_OK ? v->v[id] : -1; }

static int pm_cpu_read(pm_cpu *o, char *why, size_t wn)
{
    const char *dir = cpm_report_dir(why, wn);
    int n, i;
    cpm_vals v;
    memset(o, 0, sizeof *o);
    if (!dir) return 0;
    n = physical_cores();
    if (cpm_load(dir, n, &v, why, wn) != 0) return 0;   /* the version / core gates run before pm_table is read */
    o->ppt_lim = pmc_v(&v, CPMF_PPT_LIMIT);
    o->ppt = pmc_v(&v, CPMF_PPT);
    o->hotspot = pmc_v(&v, CPMF_HOTSPOT);
    o->vcore = pmc_v(&v, CPMF_VCORE);
    o->vid = pmc_v(&v, CPMF_VID);
    o->ncore = n;
    for (i = 0; i < n; i++) {
        o->cv[i] = v.chave[CPMC_VOLT][i] == CPM_OK ? v.c[CPMC_VOLT][i] : -1;
        o->ct[i] = v.chave[CPMC_TEMP][i] == CPM_OK ? v.c[CPMC_TEMP][i] : -1;
        /* 0 = the core slept the whole interval: shown "resting (0)", as before (below 0.05 GHz was never shown as a clock) */
        o->cf[i] = v.chave[CPMC_CLK_EFF][i] == CPM_OK && v.c[CPMC_CLK_EFF][i] >= 0.05 ? v.c[CPMC_CLK_EFF][i] : -1;
    }
    return 1;
}

/* "Core 3 (CPU 3, 11)": the logical CPUs whose core_id is k */
static void core_label(int k, char *b, size_t sz)
{
    int i, n = 0;
    size_t l = (size_t)snprintf(b, sz, "Core %d (CPU ", k);
    for (i = 0; i < ncpu() && l < sz; i++)
        if (topo(i, "core_id") == k && topo(i, "physical_package_id") <= 0)
            l += (size_t)snprintf(b + l, sz - l, "%s%d", n++ ? ", " : "", i);
    if (l < sz) snprintf(b + l, sz - l, ")");
}

static const char *const pmc_note = "From the SMU's PM table through the ryzen_smu driver (read-only). The per-core "
    "clock is the effective clock over the SMU's last interval, so a resting core reads lower than cpufreq's request.";

/* the three page blocks (2.6.0) */
static void pmc_show_volts(srs_out *o)
{
    pm_cpu c;
    char why[200], lab[64];
    int i;
    so_par(o);
    so_b(o, C_VALUE, "From the SMU PM table");
    so_par(o);
    if (!pm_cpu_read(&c, why, sizeof why)) { so_kv(o, "SMU telemetry", C_GRAY, why); return; }
    if (c.vcore >= 0) so_kvf(o, "VCORE (SMU telemetry)", C_BLACK, "%.3f V", c.vcore);
    if (c.vid >= 0) so_kvf(o, "VID (voltage requested)", C_BLACK, "%.3f V", c.vid);
    if (c.ppt >= 0 && c.ppt_lim >= 0) so_kvf(o, "Package power (PPT)", C_BLACK, "%.1f W of %.0f W limit", c.ppt, c.ppt_lim);
    else if (c.ppt >= 0) so_kvf(o, "Package power (PPT)", C_BLACK, "%.1f W", c.ppt);
    for (i = 0; i < c.ncore; i++) {
        core_label(i, lab, sizeof lab);
        if (c.cv[i] >= 0) so_kvf(o, lab, C_BLACK, "%.3f V", c.cv[i]);
        else so_kv(o, lab, C_GRAY, "-");
    }
    so_par(o);
    so_note(o, "From the SMU's PM table through the ryzen_smu driver (read-only). VCORE is what the SMU measures, VID what it "
               "asks the voltage regulator for; the board's own Vcore sense (above) can read a little differently.");
}

static void pmc_show_temps(srs_out *o)
{
    pm_cpu c;
    char why[200], lab[64];
    int i;
    so_par(o);
    so_b(o, C_VALUE, "From the SMU PM table");
    so_par(o);
    if (!pm_cpu_read(&c, why, sizeof why)) { so_kv(o, "SMU telemetry", C_GRAY, why); return; }
    if (c.hotspot >= 0) so_kvf(o, "Hotspot", C_BLACK, "%.1f°C", c.hotspot);
    for (i = 0; i < c.ncore; i++) {
        core_label(i, lab, sizeof lab);
        if (c.ct[i] >= 0) so_kvf(o, lab, C_BLACK, "%.1f°C", c.ct[i]);
        else so_kv(o, lab, C_GRAY, "-");
    }
}

static void pmc_show_clocks(srs_out *o)
{
    pm_cpu c;
    char why[200], lab[64];
    int i;
    static const int tabs[] = { 200 };
    so_par(o);
    so_tabs(o, tabs, 1);   /* this page's own tabs are for its 9-column table */
    so_b(o, C_VALUE, "Effective clock per core (SMU PM table)");
    so_par(o);
    if (!pm_cpu_read(&c, why, sizeof why)) { so_kv(o, "SMU telemetry", C_GRAY, why); return; }
    for (i = 0; i < c.ncore; i++) {
        core_label(i, lab, sizeof lab);
        if (c.cf[i] >= 0) so_kvf(o, lab, C_BLACK, "%.0f MHz", c.cf[i] * 1000);
        else so_kv(o, lab, C_GRAY, "resting (0)");
    }
    so_par(o);
    so_note(o, pmc_note);
}

static void cv_row(srs_out *o, const char *name, double stock, double now, int measured, const char *how)
{
    char a[48] = "-", b[48] = "-", d[64] = "-";
    if (stock > 0) snprintf(a, sizeof a, "%.1f MHz", stock);
    if (now > 0) snprintf(b, sizeof b, "%.1f MHz", now);
    if (stock > 0 && now > 0 && measured) snprintf(d, sizeof d, "%+.1f MHz  (%+.1f %%)", now - stock, (now / stock - 1) * 100.0);
    else if (stock > 0 && now > 0) snprintf(d, sizeof d, "not measured");
    so_row(o, 5, (const char *const[]){ name, a, b, d, how },
           (const int[]){ C_LABEL, C_GRAY, C_BLACK, measured && fabs(now - stock) >= 0.5 ? C_ORANGE : C_GRAY, C_GRAY });
}

static void clocks_vs_stock(srs_out *o)
{
    static const int tabs[] = { 150, 270, 390, 560 };
    double tsc = 0, nom = 0, base = base_clock_mhz(&tsc, &nom), r = base > 0 ? base / 100.0 : 0, f = 0, u = 0, m = 0;
    long mx = 0, cur = 0, v;
    char why[200] = "", how[200];
    int i, smu = smu_fabric_clocks(&f, &u, &m, why, sizeof why);
    for (i = 0; i < ncpu(); i++) {
        char p[128];
        snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/cpuinfo_max_freq", i);
        if (rd_long(p, &v) && v > mx) mx = v;
        snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/scaling_cur_freq", i);
        if (rd_long(p, &v) && v > cur) cur = v;
    }
    so_par(o);
    so_tabs(o, tabs, 4);
    so_b(o, C_VALUE, "Stock and in effect now");
    so_par(o);
    so_row(o, 5, (const char *const[]){ "Clock", "Stock", "In effect now", "Difference", "How it is known" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    if (base > 0) snprintf(how, sizeof how, "measured: TSC %.1f MHz x 100 / CPPC nominal %.0f MHz", tsc, nom);
    else snprintf(how, sizeof how, "not measured (needs an invariant TSC and ACPI CPPC nominal_freq)");
    cv_row(o, "Base clock", 100.0, base, base > 0, how);
    cv_row(o, "Core base", nom, nom * r, base > 0, "CPPC nominal frequency x base clock");
    cv_row(o, "Core boost (max)", mx / 1000.0, mx / 1000.0 * r, base > 0, "cpufreq maximum (worked out at 100 MHz) x base clock");
    cv_row(o, "Core now (fastest)", r > 0 ? cur / 1000.0 / r : 0, cur / 1000.0, base > 0, "cpufreq now (APERF/MPERF x the measured TSC rate, so real); stock = same multiplier at 100 MHz");
    if (smu) {
        char rat[64];
        cv_row(o, "FCLK (fabric)", f, f, 0, "SMU PM table (ryzen_smu)");
        cv_row(o, "UCLK (memory controller)", u, u, 0, "SMU PM table (ryzen_smu)");
        cv_row(o, "MCLK (memory)", m, m, 0, "SMU PM table; DDR data rate = 2 x MCLK");
        snprintf(rat, sizeof rat, "DDR-%.0f   UCLK:MCLK %s   FCLK %.0f MHz", m * 2, fabs(u - m) < 5 ? "1:1" : "1:2", f);
        so_par(o);
        so_kv(o, "Memory", C_TEAL, rat);
    } else {
        so_row(o, 5, (const char *const[]){ "FCLK / UCLK / MCLK", "-", "-", "-", why },
               (const int[]){ C_LABEL, C_GRAY, C_GRAY, C_GRAY, C_GRAY });
    }
    so_par(o);
    so_note(o, "Stock = at the standard 100 MHz reference clock. A base clock other than 100 MHz (BCLK, or eCLK on AM5) "
               "speeds up the cores by the same factor.");
    if (smu)
        so_note(o, "FCLK, UCLK and MCLK are the SMU's own figures: software cannot measure them, so no difference is "
                   "claimed. On AM5 an eCLK drives the cores; whether anything else follows it depends on the board's eCLK "
                   "mode, so check these against the BIOS settings.");
}

/* [amd-pmt] PM table layout: version / size / value count (the values themselves are [amd-pmt-0]) */
static void s_amd_pmt_layout(srs_out *o)
{
    static const int tabs[] = { 220 };
    unsigned char raw[8] = { 0 };
    unsigned ver = 0;
    unsigned long long sz = 0;
    char codename[64] = "", why[200], p[400];
    const char *dir = cpm_report_dir(why, sizeof why);   /* 4.0: SRS_RSMU_DIR, and never the real driver in a test */
    so_siv_header(o, "AMD PM Table layout");
    so_tabs(o, tabs, 1);
    if (!dir) { so_err(o, why); return; }
    snprintf(p, sizeof p, "%s/pm_table", dir);
    if (!path_exists(p)) { so_err(o, "ryzen_smu pm_table not available"); return; }
    if (cpm_read_file(dir, "pm_table_version", raw, 4) == 4) memcpy(&ver, raw, 4);   /* the header only: pm_table is not read */
    if (cpm_read_file(dir, "pm_table_size", raw, 8) == 8) memcpy(&sz, raw, 8);
    rsmu_str(dir, "codename", codename, sizeof codename);
    {
        char t[128];
        cpm_codename_text(codename, t, sizeof t);
        so_kv(o, "ryzen_smu codename", C_VALUE, t);
    }
    so_kvf(o, "PM table version", C_BLACK, "0x%06X", ver);
    so_kvf(o, "PM table size", C_BLACK, "%llu bytes (%llu 32-bit values)", sz, sz / 4);
    so_kv(o, "Value type", C_VALUE, "IEEE 754 single-precision floats, little-endian");
    so_par(o);
    so_note(o, "Which value is which depends on the table version and is not published by AMD; see [amd-pmt-0] for the values.");
}

/* [amd-pmt-*] PM table as floats (ryzen_smu pm_table is world-readable on this system) */
static void s_amd_pmt(srs_out *o)
{
    static const int tabs[] = { 80, 160, 280, 360, 440, 560, 640, 720, 840, 920, 1000 };
    unsigned char *buf;
    size_t n, i;
    ssize_t got;
    char why[200], p[400];
    const char *dir = cpm_report_dir(why, sizeof why);   /* 4.0: SRS_RSMU_DIR, and never the real driver in a test */
    so_siv_header(o, "AMD PM Table (SMU power-management table, raw floats)");
    if (!dir) { so_err(o, why); return; }
    snprintf(p, sizeof p, "%s/pm_table", dir);
    if (!path_exists(p)) { so_err(o, "ryzen_smu pm_table not available"); return; }
    buf = malloc(65536);
    got = buf ? cpm_read_file(dir, "pm_table", buf, 65536) : 0;   /* open / read, up to 64 KiB as before */
    if (got < 0) { free(buf); so_err(o, "pm_table not readable as this user"); return; }
    n = (size_t)got;
    so_tabs(o, tabs, 11);
    so_f(o, C_TEAL, "%zu bytes, %zu values; layout depends on pm_table_version (see AMD SMU)", n, n / 4);
    so_par(o); so_par(o);
    for (i = 0; i + 4 <= n; i += 16) {
        size_t k;
        so_f(o, C_PURPLE, "%04zX", i);
        for (k = 0; k < 4 && i + k * 4 + 4 <= n; k++) {
            float v;
            memcpy(&v, buf + i + k * 4, 4);
            so_tab(o);
            so_f(o, C_GRAY, "[%zu]", (i / 4) + k);
            so_tab(o);
            so_f(o, isfinite(v) && fabsf(v) < 1e7f ? C_BLACK : C_GRAY, "%.4g", v);
        }
        so_par(o);
    }
    free(buf);
}

/* [amd-tel-*] package / core power from zenergy or amd_energy. 4.2.1: through sens_cpu_energy (sec_sensors.c), the same
   sampling as Sensors > Power status and MSR Setup - a counter that went down is never shown as negative watts, and a driver
   that holds its value 1 - 2 s reads "waiting" instead of 0 W */
static void s_amd_tel(srs_out *o)
{
    static const int tabs[] = { 160, 260, 360 };
    static const char *const drv[] = { "zenergy", "amd_energy" };
    static sens_zen z[SENS_ZEN_MAX];
    size_t d;
    int found = 0, i;
    so_siv_header(o, "AMD Telemetry (RAPL energy counters)");
    so_tabs(o, tabs, 3);
    for (d = 0; d < sizeof drv / sizeof drv[0]; d++) {
        char chip[64], pw[48], en[32];
        int n = sens_cpu_energy(drv[d], z, SENS_ZEN_MAX, chip, sizeof chip, o->gui ? 0 : SENS_CLI_WAIT);
        if (n < 0) continue;
        found = 1;
        so_row(o, 3, (const char *const[]){ "Plane", "Power", "Energy" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL });
        for (i = 0; i < n; i++) {
            if (z[i].wait) snprintf(pw, sizeof pw, "waiting");
            else if (isnan(z[i].w)) snprintf(pw, sizeof pw, "n/a");
            else snprintf(pw, sizeof pw, "%.2f W", z[i].w);
            if (isnan(z[i].j)) snprintf(en, sizeof en, "n/a");
            else snprintf(en, sizeof en, "%.2f kJ", z[i].j / 1e3);
            so_row(o, 3, (const char *const[]){ z[i].label, pw, en }, (const int[]){ C_VALUE, isnan(z[i].w) ? C_GRAY : C_BLACK, C_GRAY });
        }
    }
    if (!found) so_err(o, "No zenergy / amd_energy hwmon driver loaded");
}

/* [amd-thm-*] [amd-tmp] k10temp */
static void s_amd_thm(srs_out *o)
{
    static const int tabs[] = { 160, 260 };
    char **hw;
    int n = dir_list("/sys/class/hwmon", &hw), i, found = 0;
    so_siv_header(o, "AMD Thermal (k10temp)");
    so_tabs(o, tabs, 2);
    for (i = 0; i < n; i++) {
        char nm[64], p[256];
        int t;
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", hw[i]);
        if (!rd_str(p, nm, sizeof nm) || strcmp(nm, "k10temp")) continue;
        found = 1;
        for (t = 1; t <= 16; t++) {
            char q[256], l[64], v[32];
            snprintf(q, sizeof q, "/sys/class/hwmon/%s/temp%d_input", hw[i], t);
            if (!rd_str(q, v, sizeof v)) continue;
            snprintf(q, sizeof q, "/sys/class/hwmon/%s/temp%d_label", hw[i], t);
            if (!rd_str(q, l, sizeof l)) snprintf(l, sizeof l, "temp%d", t);
            so_kvf(o, l, C_BLACK, "%.1f°C", atof(v) / 1000);
        }
    }
    dir_free(hw, n);
    if (!found) so_err(o, "k10temp not loaded");
    so_par(o);
    so_note(o, "Tctl is the control temperature (may include an offset); TccdN are the per-CCD die sensors.");
    pmc_show_temps(o);   /* 2.6.0 */
}

/* [amd-fus]: the factory per-core values the firmware hands to amd_pstate (CPPC), readable without root */
static void s_amd_fus(srs_out *o)
{
    static const int tabs[] = { 220 };
    static const int ttabs[] = { 60, 120, 230, 310, 400 };
    char b[128], best[256] = "";
    int cpu, top = -1;
    so_siv_header(o, "AMD Fuses");
    so_tabs(o, tabs, 1);
    if (rd_str(SYSCPU "/amd_pstate/status", b, sizeof b)) so_kv(o, "amd_pstate driver", C_VALUE, b);
    if (!path_exists(SYSCPU "/cpu0/cpufreq/amd_pstate_highest_perf")) {
        so_kv(o, "Per-core data", C_GRAY, "not available: this CPU is not run by the amd_pstate driver");
    } else {
        if (rd_str(SYSCPU "/amd_pstate/prefcore", b, sizeof b)) so_kv(o, "Preferred cores (kernel)", C_VALUE, b);
        if (rd_str(SYSCPU "/cpu0/cpufreq/amd_pstate_hw_prefcore", b, sizeof b)) so_kv(o, "Preferred cores (CPU)", C_VALUE, b);
        so_par(o);
        so_head(o, "Per-core factory values");
        so_tabs(o, ttabs, 5);
        so_row(o, 6, (const char *const[]){ "CPU", "Core", "Highest perf", "Ranking", "Max MHz", "Lowest non-linear MHz" },
               (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
        so_par(o);
        for (cpu = 0; cpu < 1024; cpu++) {
            char p[256], c1[16], c2[16], c3[24] = "-", c4[24] = "-", c5[24] = "-", c6[24] = "-";
            long v;
            snprintf(p, sizeof p, SYSCPU "/cpu%d", cpu);
            if (!path_exists(p)) break;
            snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/amd_pstate_highest_perf", cpu);
            if (!rd_long(p, &v)) continue;   /* offline CPU */
            snprintf(c3, sizeof c3, "%ld", v);
            snprintf(c1, sizeof c1, "%d", cpu);
            v = topo(cpu, "core_id");
            if (v >= 0) snprintf(c2, sizeof c2, "%ld", v); else snprintf(c2, sizeof c2, "-");
            snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/amd_pstate_prefcore_ranking", cpu);
            if (rd_long(p, &v)) { snprintf(c4, sizeof c4, "%ld", v); if (v > top) top = (int)v; }
            snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/amd_pstate_max_freq", cpu);
            if (rd_long(p, &v)) snprintf(c5, sizeof c5, "%ld", v / 1000);
            snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/amd_pstate_lowest_nonlinear_freq", cpu);
            if (rd_long(p, &v)) snprintf(c6, sizeof c6, "%ld", v / 1000);
            so_row(o, 6, (const char *const[]){ c1, c2, c3, c4, c5, c6 },
                   (const int[]){ C_LABEL, C_GRAY, C_VALUE, C_BLACK, C_VALUE, C_GRAY });
        }
        so_par(o);
        so_tabs(o, tabs, 1);
        if (top >= 0) {   /* the CPUs with the highest ranking */
            for (cpu = 0; cpu < 1024; cpu++) {
                char p[256];
                long v;
                snprintf(p, sizeof p, SYSCPU "/cpu%d", cpu);
                if (!path_exists(p)) break;
                snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/amd_pstate_prefcore_ranking", cpu);
                if (rd_long(p, &v) && v == top) { size_t l = strlen(best); snprintf(best + l, sizeof best - l, "%s%d", l ? ", " : "", cpu); }
            }
            so_kvf(o, "Best ranked CPUs", C_GREEN, "%s (ranking %d)", best, top);
        }
        so_par(o);
        so_note(o, "Ranking is the factory quality order of the cores, set by AMD when the CPU was made and reported by the firmware: a higher number "
                   "means the core reaches higher clocks. Linux uses it for \"preferred cores\": single-threaded work goes to the best cores first. "
                   "Highest perf is the top performance level (CPPC scale) the firmware allows for the core. "
                   "Lowest non-linear MHz is the lowest clock that still saves power in step with the speed lost.");
    }
    so_par(o);
    so_kv(o, "Fuse registers", C_GRAY, "not read: the physical fuse registers (CCD and core disable, part options) need SMN access");
}

static void s_cpu_oc(srs_out *o)
{
    static const int tabs[] = { 200 };
    so_tabs(o, tabs, 1);
    so_kv(o, "Status", C_ORANGE, "Not present on this system");
    so_kv(o, "Reason", C_GRAY, "IA32_OC_MAILBOX is an Intel interface; on AMD see [amd-cpu] and [turbo-boost]");
}

static void s_cpu_tweak(srs_out *o)
{
    static const int tabs[] = { 260 };
    char b[256];
    so_siv_header(o, "CPU Tunables (read-only view)");
    so_tabs(o, tabs, 1);
    if (rd_str(SYSCPU "/cpu0/cpufreq/scaling_governor", b, sizeof b)) so_kv(o, "Governor (cpu0)", C_ORANGE, b);
    if (rd_str(SYSCPU "/cpu0/cpufreq/scaling_available_governors", b, sizeof b)) so_kv(o, "Available governors", C_VALUE, b);
    if (rd_str(SYSCPU "/cpu0/cpufreq/energy_performance_preference", b, sizeof b)) so_kv(o, "EPP (cpu0)", C_ORANGE, b);
    if (rd_str(SYSCPU "/cpu0/cpufreq/energy_performance_available_preferences", b, sizeof b)) so_kv(o, "Available EPP", C_VALUE, b);
    if (rd_str(SYSCPU "/cpufreq/boost", b, sizeof b)) so_kv(o, "Boost", C_ORANGE, atoi(b) ? "on" : "off");
    if (rd_str(SYSCPU "/smt/control", b, sizeof b)) so_kv(o, "SMT control", C_ORANGE, b);
    if (rd_str(SYSCPU "/smt/active", b, sizeof b)) so_kv(o, "SMT active", C_BLACK, b);
    if (rd_str(SYSCPU "/isolated", b, sizeof b)) so_kv(o, "Isolated CPUs", C_BLACK, *b ? b : "none");
    if (rd_str(SYSCPU "/nohz_full", b, sizeof b)) so_kv(o, "nohz_full CPUs", C_BLACK, *b ? b : "none");
    if (rd_str("/proc/sys/kernel/sched_autogroup_enabled", b, sizeof b)) so_kv(o, "sched_autogroup", C_BLACK, b);
    so_par(o);
    so_note(o, "srs-gui shows these; changing them is left to tuned / cpupower / LACT.");
}

/* SRS 3.1 (the owner's request): the MSRs item's second table, "Values in decimal (and units)": the same registers and
   CPUs as the hex table above it, every value in decimal (thousands separators), and the fields people read as numbers:
   - MPERF / APERF: counts; APERF / MPERF is the average clock against the clock MPERF counts at (the kernel's
     arch/x86/kernel/cpu/aperfmperf.c, v6.12: "BusyMHz = delta_APERF / delta_MPERF * freq_base"); a clock in MHz only
     where SRS reads the nominal clock (ACPI CPPC nominal_freq, which the kernel works out at a 100 MHz base clock, times
     cpu_clock_ratio() for the measured BCLK / eCLK - MPERF counts at the TSC rate, which includes it), never a made-up one;
   - (4.0: the RAPL energy counters, 0xC0010299 - 0xC001029B, are never read or shown: the PLATYPUS owner rule; rows an older
     srs-root cached are filtered out by msrs_allowed_rows() before any decode;)
   - PSTATE_CURRENT_LIMIT (MSRC001_0061): PstateMaxVal bits 6:4 and CurPstateLimit bits 2:0; PSTATE_CONTROL
     (MSRC001_0062) PstateCmd bits 2:0; PSTATE_STATUS (MSRC001_0063) CurPstate bits 2:0. Checked against AMD's own
     register definitions: PPR for AMD Family 19h Model 61h, Revision B1 (Zen 4 desktop; document 56713 Rev 3.05, Mar 8
     2023, pp. 208-209: Core::X86::Msr::PStateCurLim / PStateCtl / PStateStat) and the BKDG for AMD Family 15h Models
     00h-0Fh (42301 Rev 3.14, pp. 568-569) give the same four fields; the other families' PPRs were not fetched. All four
     are non-boosted P-state numbers, 0 = P0. Linux decodes two of them: tools/power/cpupower/utils/helpers/amd.c (v6.12)
     psmax = (val >> 4) & 0x7 from 0xc0010061; drivers/cpufreq/acpi-cpufreq.c (v6.12) masks MSR_AMD_PERF_CTL (0xc0010062)
     with AMD_MSR_RANGE 0x7;
   - CPPC_CAP1 / CPPC_REQUEST: the byte fields as arch/x86/include/asm/msr-index.h (v6.12) defines them and
     drivers/cpufreq/amd-pstate.c uses them: CAP1 lowest [7:0], lowest non-linear [15:8], nominal [23:16], highest
     [31:24]; REQ max [7:0], min [15:8], desired [23:16], energy-performance preference [31:24];
   - the bit-field registers (EFER, HWCR, PSTATE_DEF_n, CPPC_ENABLE, HW_PSTATE_STATUS): decimal too, with a
     note that MSR Setup decodes their fields.
   Read from the same srs-root cache (msrs.txt); "n/a" stays n/a. Nothing is ever written to an MSR. */
#define MD_ROWS 32
#define MD_CPUS 256
#define MD_LINES (MD_ROWS * 6)
typedef struct { char name[40]; char val[MD_CPUS][24]; } mdrow;

static void md_sep(unsigned long long v, char *b, size_t n)   /* 1234567 -> "1,234,567" */
{
    char d[32], *p = b;
    int l, i;
    snprintf(d, sizeof d, "%llu", v);
    l = (int)strlen(d);
    for (i = 0; i < l && (size_t)(p - b) + 2 < n; i++) {
        if (i && (l - i) % 3 == 0) *p++ = ',';
        *p++ = d[i];
    }
    *p = 0;
}

static void md_sepf(double v, int dec, char *b, size_t n)   /* 4660.34 -> "4,660.34" */
{
    char f[16] = "", w[40];
    double ip;
    if (!(v >= 0) || v > 1e18) { snprintf(b, n, "?"); return; }
    ip = floor(v);
    if (dec > 0) {
        double s = pow(10, dec);
        long long fr = llround((v - ip) * s);
        if (fr >= (long long)s) { ip += 1; fr = 0; }
        snprintf(f, sizeof f, ".%0*lld", dec, fr);
    } else ip = floor(v + 0.5);
    md_sep((unsigned long long)ip, w, sizeof w);
    snprintf(b, n, "%s%s", w, f);
}

/* one line of the table: the label, then each CPU's cell padded to its column */
static void md_line(srs_out *o, const char *label, char cells[][48], int ncpu, const int *w)
{
    static char line[16384];
    size_t l;
    int c;
    snprintf(line, sizeof line, "%-34s", label);
    for (c = 0; c < ncpu; c++) {
        l = strlen(line);
        if (l + (size_t)w[c] + 2 >= sizeof line) break;
        snprintf(line + l, sizeof line - l, " %-*s", w[c], cells[c]);
    }
    l = strlen(line);
    while (l && line[l - 1] == ' ') line[--l] = 0;
    so_m(o, C_BLACK, line);
    so_par(o);
}

static int md_hex(const mdrow *r, int cpu, unsigned long long *out)
{
    if (!r || !r->val[cpu][0] || !strcmp(r->val[cpu], "n/a")) return 0;
    *out = strtoull(r->val[cpu], NULL, 16);
    return 1;
}

/* 4.0: srs-root's msrs.txt without the rows SRS does not show: the header line, then each row whose MSR is on SRS's own list
   (chr_msr_allowed). Never APIC_BASE (an address) or the RAPL energy counters (owner rule, PLATYPUS) - whatever an older srs-root
   cached. txt is cut up (strtok); returns malloc'd text (NULL = out of memory) and *left = the rows left out */
static char *msrs_allowed_rows(char *txt, int *left)
{
    size_t L = strlen(txt), w = 0;
    char *keep = malloc(L + 2), *line, *save = NULL;
    int first = 1;
    *left = 0;
    if (!keep) return NULL;
    for (line = strtok_r(txt, "\n", &save); line; line = strtok_r(NULL, "\n", &save), first = 0) {
        char *e;
        unsigned long m = strtoul(line, &e, 16);
        if (!first && (strncmp(line, "0x", 2) || e == line + 2 || (*e != ' ' && *e != '\t') || m > 0xFFFFFFFFul || !chr_msr_allowed((unsigned)m))) {
            (*left)++;
            continue;
        }
        w += (size_t)snprintf(keep + w, L + 2 - w, "%s\n", line);   /* L + 2: a last row with no newline in txt gets one here */
    }
    keep[w] = 0;
    return keep;
}

static void msr_decimal(srs_out *o, const char *text)
{
    static mdrow rows[MD_ROWS];
    static char all[MD_LINES][MD_CPUS][48];
    static char lab[MD_LINES][40];
    char hdr[MD_CPUS][16], *t, *save = NULL, *line;
    int nrow = 0, ncpu = 0, w[MD_CPUS] = {0}, r, c, nl = 0, l;
    const mdrow *ap = NULL, *mp = NULL;
    double nominal = 0;
    if (!text || !(t = strdup(text))) return;
    line = strtok_r(t, "\n", &save);
    if (line) {   /* header: "MSR Name CPU-0 CPU-1 ..." */
        char *k, *s2 = NULL;
        int i = 0;
        for (k = strtok_r(line, " ", &s2); k; k = strtok_r(NULL, " ", &s2), i++)
            if (i >= 2 && ncpu < MD_CPUS) snprintf(hdr[ncpu++], sizeof hdr[0], "%s", k);
    }
    while ((line = strtok_r(NULL, "\n", &save)) && nrow < MD_ROWS) {
        char *k, *s2 = NULL;
        int i = 0;
        memset(&rows[nrow], 0, sizeof rows[nrow]);
        for (k = strtok_r(line, " ", &s2); k; k = strtok_r(NULL, " ", &s2), i++) {
            if (i == 1) snprintf(rows[nrow].name, sizeof rows[nrow].name, "%s", k);
            else if (i >= 2 && i - 2 < ncpu) snprintf(rows[nrow].val[i - 2], sizeof rows[nrow].val[0], "%s", k);
        }
        if (rows[nrow].name[0]) nrow++;
    }
    free(t);
    if (!nrow || !ncpu) return;
    for (r = 0; r < nrow; r++) {
        if (!strcmp(rows[r].name, "APERF")) ap = &rows[r];
        if (!strcmp(rows[r].name, "MPERF")) mp = &rows[r];
    }
    {   /* the nominal clock MPERF counts at, where SRS reads it (ACPI CPPC nominal_freq, MHz); tests give a made-up one */
        char b[32];
        const char *tm = getenv("SRS_TEST_MSR_NOMINAL_MHZ"), *ts = getenv("SRS_TESTING");
        if (ts && !strcmp(ts, "1")) nominal = tm ? atof(tm) : 0;
        else if (rd_str("/sys/devices/system/cpu/cpu0/acpi_cppc/nominal_freq", b, sizeof b))
            nominal = atof(b) * cpu_clock_ratio();   /* nominal_freq is worked out at a 100 MHz base clock: at the measured one (BCLK / eCLK) */
    }
#define MD_NEWLINE(name) do { snprintf(lab[nl], sizeof lab[0], "%s", name); for (c = 0; c < ncpu; c++) snprintf(all[nl][c], 48, "n/a"); } while (0)
#define MD_FIELD(label, shift, mask, fmt) do { MD_NEWLINE(label); \
        for (c = 0; c < ncpu; c++) { if (md_hex(x, c, &v)) snprintf(all[nl][c], 48, fmt, (v >> (shift)) & (mask)); } \
        nl++; } while (0)
    for (r = 0; r < nrow && nl + 6 < MD_LINES; r++) {
        const mdrow *x = &rows[r];
        unsigned long long v;
        MD_NEWLINE(x->name);
        for (c = 0; c < ncpu; c++)
            if (md_hex(x, c, &v)) {
                char d[40];
                md_sep(v, d, sizeof d);
                snprintf(all[nl][c], 48, "%s", d);
            }
        nl++;
        if (x == ap && mp) {   /* the ratio (and the clock where the nominal clock is known) */
            unsigned long long a, m;
            MD_NEWLINE("  APERF / MPERF");
            for (c = 0; c < ncpu; c++) if (md_hex(ap, c, &a) && md_hex(mp, c, &m) && m) snprintf(all[nl][c], 48, "%.3f", (double)a / (double)m);
            nl++;
            if (nominal > 0) {
                MD_NEWLINE("  average clock");
                for (c = 0; c < ncpu; c++)
                    if (md_hex(ap, c, &a) && md_hex(mp, c, &m) && m) {
                        char d[40];
                        md_sepf(nominal * (double)a / (double)m, 0, d, sizeof d);
                        snprintf(all[nl][c], 48, "%s MHz", d);
                    }
                nl++;
            }
        }
        if (!strcmp(x->name, "PSTATE_CURRENT_LIMIT")) {
            MD_FIELD("  highest P-state number allowed", 4, 0x7ULL, "P%llu");
            MD_FIELD("  current limit", 0, 0x7ULL, "P%llu");
        } else if (!strcmp(x->name, "PSTATE_CONTROL")) MD_FIELD("  P-state asked for", 0, 0x7ULL, "P%llu");
        else if (!strcmp(x->name, "PSTATE_STATUS")) MD_FIELD("  current P-state", 0, 0x7ULL, "P%llu");
        else if (!strcmp(x->name, "CPPC_CAP1")) {
            MD_FIELD("  highest perf", 24, 0xffULL, "%llu");
            MD_FIELD("  nominal perf", 16, 0xffULL, "%llu");
            MD_FIELD("  lowest non-linear perf", 8, 0xffULL, "%llu");
            MD_FIELD("  lowest perf", 0, 0xffULL, "%llu");
        } else if (!strcmp(x->name, "CPPC_REQUEST")) {
            MD_FIELD("  max perf", 0, 0xffULL, "%llu");
            MD_FIELD("  min perf", 8, 0xffULL, "%llu");
            MD_FIELD("  desired perf", 16, 0xffULL, "%llu");
            MD_FIELD("  energy preference (EPP)", 24, 0xffULL, "%llu");
        }
    }
#undef MD_FIELD
#undef MD_NEWLINE
    so_par(o);
    so_head(o, "Values in decimal (and units)");
    so_note(o, "The same registers and CPUs as above, as plain numbers: counters and energy are easier to read in decimal, with units where they have one.");
    for (c = 0; c < ncpu; c++) w[c] = (int)strlen(hdr[c]);
    for (l = 0; l < nl; l++) for (c = 0; c < ncpu; c++) if ((int)strlen(all[l][c]) > w[c]) w[c] = (int)strlen(all[l][c]);
    {
        static char cells[MD_CPUS][48];
        for (c = 0; c < ncpu; c++) snprintf(cells[c], sizeof cells[0], "%s", hdr[c]);
        md_line(o, "Register", cells, ncpu, w);
    }
    for (l = 0; l < nl; l++) md_line(o, lab[l], all[l], ncpu, w);
    so_par(o);
    so_note(o, "MPERF and APERF count since the CPU started: APERF / MPERF is the average clock against the nominal clock over that time "
               "(two readings a moment apart give the clock now: Sensors, The Big Top).");
    if (nominal > 0) {
        char d[40], b[200];
        md_sepf(nominal, 0, d, sizeof d);
        snprintf(b, sizeof b, "Average clock = APERF / MPERF x the nominal clock %s MHz (ACPI CPPC nominal_freq, at the measured base clock).", d);
        so_note(o, b);
    }
    so_note(o, "The RAPL energy counters are not shown: SRS never reads them (the PLATYPUS attack), and rows an older srs-root cached are left out.");
    so_note(o, "P-states: P0 is the fastest, a higher number is slower. CPPC perf values are on the CPU's own 0-255 scale.");
    so_note(o, "Registers made of bit fields (EFER, HWCR, PSTATE_DEF_n, CPPC_ENABLE, HW_PSTATE_STATUS) are shown in decimal "
               "for completeness; their flags and fields are decoded in MSR Setup (msr-setup).");
}

static void s_msrs(srs_out *o)
{
    static const int tabs[] = { 200 };
    const char *cache = so_root_file("msrs.txt");
    so_siv_header(o, "Model Specific Registers");
    so_tabs(o, tabs, 1);
    if (cache) {
        static const char *const what[][2] = {
            { "MPERF / APERF", "clock counters: their ratio is the real average clock against the base clock" },
            { "EFER", "extended features in use: long mode, no-execute, AMD-V (SVM)" },
            { "HWCR", "hardware configuration: boost (CPB) disable bit and other switches" },
            { "PSTATE_CURRENT_LIMIT", "the highest and lowest P-state the CPU may use right now" },
            { "PSTATE_CONTROL / STATUS", "the P-state asked for and the one in effect (legacy P-states)" },
            { "PSTATE_DEF_0..2", "P-state definitions: frequency (FID / DFS) and voltage ID; MSR Setup shows them in MHz" },
            { "HW_PSTATE_STATUS", "the hardware P-state in effect" },
            { "CPPC_CAP1", "CPPC performance levels: highest, nominal, lowest non-linear, lowest" },
            { "CPPC_ENABLE / REQUEST", "CPPC switched on, and the performance range the OS asks for" },
            { "RAPL energy counters", "not read (SRS never reads RAPL)" },
        };
        char *t, *kept;
        size_t k;
        int left = 0;
        if (rd_all(cache, &t) >= 0) {
            if ((kept = msrs_allowed_rows(t, &left))) {
                so_lines(o, C_BLACK, kept);
                msr_decimal(o, kept);   /* 3.1: the decimal table under the hex one */
                if (left) so_note(o, "Registers SRS does not show (an address or the RAPL energy counters) are left out.");
                free(kept);
            }
            free(t);
        }
        so_par(o);
        so_head(o, "What the registers are");
        for (k = 0; k < sizeof what / sizeof what[0]; k++) so_kv(o, what[k][0], C_GRAY, what[k][1]);
        so_note(o, "Decoded values: MSR Setup (msr-setup). Read once by srs-root; nothing is ever written to an MSR.");
        return;
    }
    so_kv(o, "Status", C_ORANGE, "Needs root");
    so_kv(o, "Source", C_PURPLE, "/dev/cpu/*/msr (msr module), read by the srs-root helper (Menu > Run as root)");
}

/* MSR Setup (2.3.1): how SRS gets MSRs, and a plain-English reading of the cached ones (srs-root's msrs.txt, read as root
   once; nothing is ever written). AMD family 17h / 19h: PStateDef CpuFid[7:0], CpuDfsId[13:8], MHz = Fid / Dfs * 200
   (checked on a Ryzen 7 7800X3D, family 19h: 0x4ab248a8 = 4200 MHz, 0x479e4878 = 3000 MHz). Voltages are not shown: the VID
   encoding changed with SVI3 and could not be checked here. */
typedef struct { char name[40]; unsigned long long v[256]; int have[256]; } msrrow;
static int msr_cpu_of(const char *hdr) { return strncmp(hdr, "CPU-", 4) ? -1 : atoi(hdr + 4); }
static const msrrow *msr_find(const msrrow *r, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++) if (!strcmp(r[i].name, name)) return &r[i];
    return NULL;
}
/* MSR Setup's decoders of one register (4.0, task 10: shared with the MSR Viewer, [msr-view]): b = the decoded fields of value
   v of MSR msr in plain words; the return value is the colour to show them in, -1 = no decoder for this MSR (b is ""). family:
   the CPU family on an AMD CPU, -1 on any other vendor (the P-state MHz layout is family 17h / 19h's; SVM in EFER is AMD's).
   The service never decodes: only SRS does, here */
static int msr_fields(int family, unsigned msr, unsigned long long v, char *b, size_t n)
{
    b[0] = 0;
    if (msr >= 0xC0010064u && msr <= 0xC001006Bu) {   /* PSTATE_DEF_n: CpuFid[7:0], CpuDfsId[13:8], MHz = Fid / Dfs x 200 */
        unsigned fid = (unsigned)(v & 0xff), dfs = (unsigned)((v >> 8) & 0x3f);
        if (!(v >> 63)) { snprintf(b, n, "not used"); return C_GRAY; }
        if (family != 0x17 && family != 0x19) { snprintf(b, n, "enabled; MHz not decoded for this CPU family yet"); return C_VALUE; }
        if (dfs) { snprintf(b, n, "enabled, %u MHz (FID %u / DFS %u x 200)", fid * 200 / dfs, fid, dfs); return C_GREEN; }
        snprintf(b, n, "enabled, divider 0 - not decoded");
        return C_ORANGE;
    }
    switch (msr) {
    case 0xC0010015u:   /* HWCR */
        snprintf(b, n, "%s (HWCR CpbDis bit 25 = %llu)", (v >> 25 & 1) ? "off - boost disabled" : "on", v >> 25 & 1);
        return (v >> 25 & 1) ? C_ORANGE : C_GREEN;
    case 0xC0000080u:   /* EFER: SVM is AMD's; Intel's VMX is not in EFER */
        if (family < 0) return -1;
        snprintf(b, n, "%s (SVME bit 12 = %llu)", (v >> 12 & 1) ? "on - the kernel or a hypervisor has enabled SVM on this CPU" : "off on this CPU right now",
                 v >> 12 & 1);
        return C_VALUE;
    case 0xC00102B1u:   /* CPPC_ENABLE */
        snprintf(b, n, "%s (CPPC_ENABLE bit 0)", (v & 1) ? "enabled" : "not enabled");
        return C_VALUE;
    case 0xC0010061u:   /* PSTATE_CURRENT_LIMIT (the MSRs item's decimal table reads the same fields) */
        snprintf(b, n, "highest P-state number allowed P%llu, current limit P%llu", (v >> 4) & 7, v & 7);
        return C_VALUE;
    case 0xC0010062u: snprintf(b, n, "P-state asked for: P%llu", v & 7); return C_VALUE;
    case 0xC0010063u: snprintf(b, n, "current P-state: P%llu", v & 7); return C_VALUE;
    case 0xC00102B0u:   /* CPPC_CAP1 */
        snprintf(b, n, "highest perf %llu, nominal %llu, lowest non-linear %llu, lowest %llu", v >> 24 & 0xff, v >> 16 & 0xff, v >> 8 & 0xff, v & 0xff);
        return C_VALUE;
    case 0xC00102B3u:   /* CPPC_REQUEST */
        snprintf(b, n, "max perf %llu, min %llu, desired %llu, energy preference (EPP) %llu", v & 0xff, v >> 8 & 0xff, v >> 16 & 0xff, v >> 24 & 0xff);
        return C_VALUE;
    default:
        return -1;
    }
}

/* the label MSR Setup shows msr_fields' words under */
static const char *msr_field_label(unsigned msr, char *b, size_t n)
{
    if (msr >= 0xC0010064u && msr <= 0xC001006Bu) snprintf(b, n, "P-state P%u", msr - 0xC0010064u);
    else if (msr == 0xC0010015u) snprintf(b, n, "Core Performance Boost");
    else if (msr == 0xC0000080u) snprintf(b, n, "AMD-V (SVM) in EFER");
    else if (msr == 0xC00102B1u) snprintf(b, n, "CPPC");
    else if (msr == 0xC0010061u) snprintf(b, n, "P-state limits");
    else if (msr == 0xC0010062u || msr == 0xC0010063u) snprintf(b, n, "P-state");
    else if (msr == 0xC00102B0u) snprintf(b, n, "CPPC levels");
    else if (msr == 0xC00102B3u) snprintf(b, n, "CPPC request");
    else snprintf(b, n, "Decoded");
    return b;
}

static void msr_setup_body(srs_out *o)
{
    static const int tabs[] = { 230 };
    static const int t2[] = { 70, 150, 230, 330, 450 };
    char mfp[1200] = "", cfp[1200] = "", *txt = NULL, when[80] = "", rel[300];
    const char *mf, *cf;
    if ((mf = so_root_file("msrs.txt"))) snprintf(mfp, sizeof mfp, "%s", mf);   /* so_root_file has one static buffer */
    if ((cf = so_root_file("collected.txt"))) snprintf(cfp, sizeof cfp, "%s", cf);
    mf = *mfp ? mfp : NULL;
    cf = *cfp ? cfp : NULL;
    static msrrow rows[32];
    int nrow = 0, ncpu = 0, cols[256], i, builtin = 0, fam = -1;
    struct utsname u;
    so_siv_header(o, "MSR Setup");
    so_tabs(o, tabs, 1);
    if (uname(&u) == 0) {   /* msr built into the kernel, or a module */
        char mb[400], *b = NULL;
        snprintf(mb, sizeof mb, "/lib/modules/%s/modules.builtin", u.release);
        if (rd_all(mb, &b) > 0) builtin = strstr(b, "/msr.ko") != NULL;
        free(b);
    }
    so_kv(o, "msr driver", path_exists("/dev/cpu/0/msr") ? C_GREEN : C_ORANGE,
          path_exists("/dev/cpu/0/msr") ? (builtin ? "built into the kernel (/dev/cpu/N/msr present)" : "module loaded (/dev/cpu/N/msr present)")
          : (builtin ? "built in, but /dev/cpu/N/msr is missing" : "module not loaded (srs-root loads it when it reads the MSRs)"));
    so_kv(o, "cpuid driver", C_BLACK, path_exists("/dev/cpu/0/cpuid") ? "available" : "not loaded");
    so_kv(o, "Running as root now", C_BLACK, geteuid() == 0 ? "yes" : "no - MSRs come from the root cache below");
    so_kv(o, "Access", C_GRAY, "root only; srs-gui reads MSRs through srs-root once and never writes them");
    if (cf && rd_str(cf, when, sizeof when)) so_kv(o, "MSRs last read", C_VALUE, when);
    so_kv(o, "Cache", C_GRAY, mf ? mf : "~/.cache/srs/root/msrs.txt (not there yet)");
    if (!mf || rd_all(mf, &txt) <= 0) {
        so_par(o);
        so_note(o, "No MSR cache yet. Read them once with Menu > Run as root (one password prompt, read-only); then this page decodes them.");
        free(txt);
        return;
    }
    {   /* 4.0: never a RAPL row (owner rule, PLATYPUS), whatever an older srs-root cached */
        int left = 0;
        char *kept = msrs_allowed_rows(txt, &left);
        free(txt);
        if (!(txt = kept)) return;
    }
    {   /* parse: header "MSR Name CPU-a CPU-b ..." (in the file's order), then one row per MSR */
        char *save = NULL, *line = strtok_r(txt, "\n", &save);
        int nc = 0;
        if (line) {
            char *t, *s2 = NULL;
            int k = 0;
            for (t = strtok_r(line, " ", &s2); t; t = strtok_r(NULL, " ", &s2), k++)
                if (k >= 2 && nc < 256) { cols[nc] = msr_cpu_of(t); if (cols[nc] + 1 > ncpu) ncpu = cols[nc] + 1; nc++; }
        }
        while ((line = strtok_r(NULL, "\n", &save)) && nrow < 32) {
            char *t, *s2 = NULL;
            int k = 0;
            memset(&rows[nrow], 0, sizeof rows[nrow]);
            for (t = strtok_r(line, " ", &s2); t; t = strtok_r(NULL, " ", &s2), k++) {
                if (k == 1) snprintf(rows[nrow].name, sizeof rows[nrow].name, "%s", t);
                else if (k >= 2 && k - 2 < nc && cols[k - 2] >= 0 && cols[k - 2] < 256 && strcmp(t, "n/a")) {
                    rows[nrow].v[cols[k - 2]] = strtoull(t, NULL, 16);
                    rows[nrow].have[cols[k - 2]] = 1;
                }
            }
            if (rows[nrow].name[0]) nrow++;
        }
    }
    free(txt);
    so_kvf(o, "In the cache", C_VALUE, "%d registers x %d CPUs - every value: the MSRs item", nrow, ncpu);
    so_kv(o, "Refresh", C_GRAY, "Menu > Run as root");
    so_par(o);
    so_head(o, "Decoded (CPU 0 unless a table says otherwise; raw value in brackets)");
    so_tabs(o, tabs, 1);
    {
        kvp ci[40];
        int nci = cpuinfo_cpu(0, ci, 40);
        /* PStateDef with CpuFid[7:0] / CpuDfsId[13:8] x 200 MHz is the family 17h / 19h (Zen 1-4) layout, checked on
           a 7800X3D; other families (Zen 5 = 1Ah) encode it differently, so their raw value is shown undecoded (msr_fields) */
        if (strstr(kv_get(ci, nci, "vendor_id"), "AMD")) fam = atoi(kv_get(ci, nci, "cpu family"));
    }
    for (i = 0; i < 8; i++) {   /* P-state definitions (msr_fields: shared with the MSR Viewer) */
        char nm[24], lbl[40], fb[160];
        const msrrow *r;
        int col;
        snprintf(nm, sizeof nm, "PSTATE_DEF_%d", i);
        if (!(r = msr_find(rows, nrow, nm)) || !r->have[0]) continue;
        if ((col = msr_fields(fam, 0xC0010064u + (unsigned)i, r->v[0], fb, sizeof fb)) >= 0)
            so_kvf(o, msr_field_label(0xC0010064u + (unsigned)i, lbl, sizeof lbl), col, "%s (0x%016llx)", fb, r->v[0]);
    }
    {
        static const struct { const char *name; unsigned msr; } dec[] = { { "HWCR", 0xC0010015u }, { "EFER", 0xC0000080u }, { "CPPC_ENABLE", 0xC00102B1u } };
        const msrrow *r;
        char lbl[40], fb[160];
        size_t k;
        int col;
        for (k = 0; k < sizeof dec / sizeof dec[0]; k++)
            if ((r = msr_find(rows, nrow, dec[k].name)) && r->have[0] && (col = msr_fields(fam, dec[k].msr, r->v[0], fb, sizeof fb)) >= 0)
                so_kvf(o, msr_field_label(dec[k].msr, lbl, sizeof lbl), col, "%s (0x%016llx)", fb, r->v[0]);
        so_kv(o, "RAPL energy counters", C_GRAY, "not read (SRS never reads RAPL)");   /* PLATYPUS: no energy unit, no watts from an old cache */
    }
    {   /* CPPC_CAP1 per CPU, ordered by highest performance like the kernel's amd_pstate preferred-core ranking */
        const msrrow *r = msr_find(rows, nrow, "CPPC_CAP1");
        int order[256], n = 0, a, b;
        if (r) {
            static const char *const head[] = { "CPU", "Highest", "Nominal", "Lowest nonlinear", "Lowest", "Rank" };
            char rk[16];
            for (a = 0; a < ncpu && a < 256; a++) if (r->have[a]) order[n++] = a;
            for (a = 1; a < n; a++)   /* by highest perf (bits 31:24), high first; CPU number breaks ties */
                for (b = a; b > 0 && ((r->v[order[b]] >> 24) & 0xff) > ((r->v[order[b - 1]] >> 24) & 0xff); b--) { int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t; }
            so_par(o);
            so_head(o, "CPPC capabilities per CPU (CPPC_CAP1, highest performance first)");
            so_tabs(o, t2, 5);
            for (a = 0; a < 6; a++) { so_b(o, C_LABEL, head[a]); if (a < 5) so_tab(o); }
            so_par(o);
            for (a = 0; a < n; a++) {
                unsigned long long v = r->v[order[a]] & 0xffffffffULL;   /* the low 32 bits */
                snprintf(rk, sizeof rk, "%d", a + 1);
                so_f(o, C_VALUE, "CPU-%d", order[a]); so_tab(o);
                so_f(o, C_GREEN, "%llu", v >> 24 & 0xff); so_tab(o);
                so_f(o, C_VALUE, "%llu", v >> 16 & 0xff); so_tab(o);
                so_f(o, C_VALUE, "%llu", v >> 8 & 0xff); so_tab(o);
                so_f(o, C_VALUE, "%llu", v & 0xff); so_tab(o);
                so_t(o, C_GRAY, rk); so_par(o);
            }
            so_note(o, "The CPUs with the highest value are the ones the scheduler prefers (amd_pstate preferred cores).");
        }
    }
    snprintf(rel, sizeof rel, "Raw values of every register and CPU: the MSRs item. Nothing here was written to any register.");
    so_par(o);
    so_note(o, rel);
}

/* 4.2.1: CPU power on MSR Setup, from the zenergy hwmon driver (sec_sensors.c sens_cpu_energy: the counters Sensors > Power
   status samples, sampled the same way; on the GUI never more than 200 ms of waiting, the page refreshes every 2 s). Never the RAPL MSRs (PLATYPUS) and never powercap: without zenergy one line says why */
static void msr_setup_power(srs_out *o)
{
    static const int tabs[] = { 230 };
    static sens_zen z[SENS_ZEN_MAX];
    char chip[64], key[48];
    int n = sens_cpu_energy("zenergy", z, SENS_ZEN_MAX, chip, sizeof chip, o->gui ? 0 : SENS_CLI_WAIT), i, nsock = 0, ncore = 0, nok = 0, nwait = 0;
    double sum = 0, lo = NAN, hi = NAN;
    so_par(o);
    so_tabs(o, tabs, 1);
    if (n < 0) {
        so_kv(o, "CPU power", C_GRAY, "not shown here: the zenergy driver is not loaded. Sensors > Power status shows what this PC can measure.");
        return;
    }
    so_head(o, "CPU power (zenergy driver)");
    so_tabs(o, tabs, 1);
    if (n == 0) {
        so_kv(o, "CPU power", C_ORANGE, "the zenergy driver is loaded but shows no energy counters. See Sensors > Power status.");
        return;
    }
    for (i = 0; i < n; i++) {
        if (z[i].socket) nsock++;
        else ncore++;
        if (z[i].wait) nwait++;
        if (isnan(z[i].w)) continue;
        if (!z[i].socket) { sum += z[i].w; nok++; }
        if (isnan(lo) || z[i].secs < lo) lo = z[i].secs;
        if (isnan(hi) || z[i].secs > hi) hi = z[i].secs;
    }
    for (i = 0; i < n; i++) {
        if (z[i].socket) {
            if (nsock > 1) snprintf(key, sizeof key, "Package power (socket %d)", z[i].num);
            else snprintf(key, sizeof key, "Package power");
        } else {
            if (i == nsock) {
                if (nok == ncore) so_kvf(o, "All cores", C_VALUE, "%.2f W (%d cores)", sum, ncore);
                else if (nok) so_kvf(o, "All cores", C_VALUE, "%.2f W (%d of %d cores read)", sum, nok, ncore);
            }
            snprintf(key, sizeof key, "Core %d", z[i].num);
        }
        if (z[i].wait) so_kv(o, key, C_GRAY, "waiting for the next reading");
        else if (isnan(z[i].w)) so_kv(o, key, C_GRAY, "n/a - no usable reading this time (the counter went down or read too high); open the page again");
        else so_kvf(o, key, z[i].socket ? C_VALUE : C_BLACK, z[i].socket ? "%.1f W" : "%.2f W", z[i].w);
    }
    if (!isnan(lo)) {
        if (hi - lo > 0.05) so_kvf(o, "Averaged over", C_GRAY, "%.2f - %.2f s (between two readings of each energy counter)", lo, hi);
        else so_kvf(o, "Averaged over", C_GRAY, "%.2f s (between two readings of each energy counter)", hi);
    }
    if (nwait) so_note(o, o->gui ? "Waiting: the driver keeps each value for 1 - 2 s and has not made a new one since SRS first read it. "
                                   "The page reads again by itself every 2 s; the watts then cover the longer time."
                                 : "Waiting: the driver keeps each value for 1 - 2 s and made no new one in time. Save the report again.");
    so_kvf(o, "Source", C_GRAY, "zenergy driver (%s): the CPU's own energy counters, readable by normal users through the driver. "
           "SRS does not read the RAPL MSRs.", chip);
    if (nsock && ncore) so_note(o, "The package counter also counts the parts outside the cores (cache, memory controller, I/O), so it is higher than all cores together.");
}

/* MSR Setup: the MSR part, then the CPU power (4.2.1: on every path, also with no MSR cache) */
static void s_msr_setup(srs_out *o)
{
    msr_setup_body(o);
    msr_setup_power(o);
}

static void s_cpu_volts(srs_out *o)
{
    static const int tabs[] = { 200, 300 };
    char **hw;
    int n = dir_list("/sys/class/hwmon", &hw), i;
    so_siv_header(o, "CPU Voltages");
    so_tabs(o, tabs, 2);
    for (i = 0; i < n; i++) {
        char nm[64], p[256];
        int k;
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", hw[i]);
        if (!rd_str(p, nm, sizeof nm)) continue;
        if (strncmp(nm, "nct", 3) && strncmp(nm, "it87", 4) && strncmp(nm, "asus", 4) && strcmp(nm, "zenpower")) continue;
        for (k = 0; k < 20; k++) {
            char q[256], l[64] = "", v[32];
            snprintf(q, sizeof q, "/sys/class/hwmon/%s/in%d_input", hw[i], k);
            if (!rd_str(q, v, sizeof v)) continue;
            snprintf(q, sizeof q, "/sys/class/hwmon/%s/in%d_label", hw[i], k);
            rd_str(q, l, sizeof l);
            if (k > 1 && !*l) continue;   /* in0 is Vcore on Nuvoton/ITE boards */
            {
                char key[96];
                snprintf(key, sizeof key, "%s %s", nm, *l ? l : k == 0 ? "in0 (Vcore sense)" : "in1");
                so_kvf(o, key, C_BLACK, "%.3f V", atof(v) / 1000);
            }
        }
    }
    dir_free(hw, n);
    pmc_show_volts(o);   /* 2.6.0: SMU VCORE / VID / per-core voltages, or why not */
}

/* NUMA */
static void s_numa(srs_out *o)
{
    static const int tabs[] = { 90, 260, 400, 540 };
    char **e;
    int n = dir_list("/sys/devices/system/node", &e), i;
    so_siv_header(o, "NUMA Nodes");
    so_tabs(o, tabs, 4);
    so_row(o, 5, (const char *const[]){ "Node", "CPUs", "Memory", "Free", "Distances" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < n; i++) {
        char p[256], cpus[256] = "", dist[256] = "", mem[64] = "-", fr[64] = "-", *mi;
        if (strncmp(e[i], "node", 4)) continue;
        snprintf(p, sizeof p, "/sys/devices/system/node/%s/cpulist", e[i]); rd_str(p, cpus, sizeof cpus);
        snprintf(p, sizeof p, "/sys/devices/system/node/%s/distance", e[i]); rd_str(p, dist, sizeof dist);
        snprintf(p, sizeof p, "/sys/devices/system/node/%s/meminfo", e[i]);
        if (rd_all(p, &mi) >= 0) {
            char *a = strstr(mi, "MemTotal:"), *b = strstr(mi, "MemFree:");
            if (a) fmt_bytes(atof(a + 9) * 1024, mem, sizeof mem);
            if (b) fmt_bytes(atof(b + 8) * 1024, fr, sizeof fr);
            free(mi);
        }
        so_row(o, 5, (const char *const[]){ e[i], cpus, mem, fr, dist }, (const int[]){ C_LABEL, C_PURPLE, C_BLACK, C_TEAL, C_GRAY });
    }
    dir_free(e, n);
}

/* [group] - Windows processor groups; Linux equivalent: CPU sets */
static void s_group(srs_out *o)
{
    static const int tabs[] = { 200 };
    static const char *const sets[] = { "online", "offline", "possible", "present", "isolated", "nohz_full", "kernel_max", NULL };
    int i;
    so_siv_header(o, "CPU Groups (Linux CPU sets)");
    so_tabs(o, tabs, 1);
    for (i = 0; sets[i]; i++) {
        char p[256], v[256] = "";
        snprintf(p, sizeof p, SYSCPU "/%s", sets[i]);
        rd_str(p, v, sizeof v);
        so_kv(o, sets[i], C_PURPLE, *v ? v : "none");
    }
    {
        cpu_set_t s;
        char b[512] = "";
        int k;
        sched_getaffinity(0, sizeof s, &s);
        for (k = 0; k < ncpu(); k++) if (CPU_ISSET(k, &s)) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, "%s%d", *b ? "," : "", k); }
        so_kv(o, "This process affinity", C_BLACK, b);
    }
}

/* one "what is limited" entry: "  - text", folded at about 100 characters (the panel does not wrap lines) */
static void limit_line(srs_out *o, const char *t)
{
    const char *p = t;
    int first = 1;
    while (*p) {
        size_t n = strlen(p), cut = n;
        if (n > 100) { for (cut = 100; cut > 40 && p[cut] != ' '; cut--) ; if (p[cut] != ' ') cut = n; }
        so_t(o, C_VALUE, first ? "  - " : "    ");
        so_f(o, C_VALUE, "%.*s", (int)cut, p);
        so_par(o);
        p += cut;
        while (*p == ' ') p++;
        first = 0;
    }
}

static void s_hypervisor(srs_out *o)
{
    static const int tabs[] = { 140 };
    const char *f = flags();
    char b[256] = "";
    int groups = 0;
    char **e;
    so_siv_header(o, "Virtualization and Hypervisor Information");
    so_tabs(o, tabs, 1);
    so_t(o, C_LABEL, "  CPU-0"); so_tab(o); so_t(o, C_BLACK, sys_cpu_name()); so_par(o); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "npt") || has_flag(f, "ept")); so_t(o, C_VALUE, "SLAT    Intel EPT or AMD RVI Support"); so_par(o); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "hypervisor")); so_t(o, C_VALUE, "HVM     Running under a hypervisor"); so_par(o); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "vmx")); so_t(o, C_VALUE, "VT-x    Intel Virtualization (VMX) Support"); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "ept")); so_t(o, C_VALUE, "EPT     Intel Extended Page Table Support"); so_par(o); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "svm")); so_t(o, C_VALUE, "AMD-V   AMD Virtualization (SVM) Support"); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "npt")); so_t(o, C_VALUE, "RVI     AMD Rapid Virtualization Indexing Support"); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "avic")); so_t(o, C_VALUE, "AVIC    AMD Virtual Interrupt Controller"); so_par(o);
    so_t(o, C_DEF, "  "); so_check(o, has_flag(f, "sev")); so_t(o, C_VALUE, "SEV     Secure Encrypted Virtualization"); so_par(o);
    so_par(o);
    so_kv(o, "/dev/kvm", C_BLACK, path_exists("/dev/kvm") ? "present (KVM available)" : "absent");
    if ((groups = dir_list("/sys/kernel/iommu_groups", &e)) > 0) { snprintf(b, sizeof b, "%d IOMMU groups", groups); dir_free(e, groups); }
    so_kv(o, "IOMMU", C_BLACK, *b ? b : "disabled / none");
    if (rd_str("/sys/module/kvm_amd/parameters/nested", b, sizeof b)) so_kv(o, "kvm_amd nested", C_BLACK, b);
    {   /* where SRS itself runs: a virtual machine and / or a Flatpak or Snap sandbox, named, with what that limits */
        const srs_runenv *e = srs_runenv_get();
        const char *const *l;
        int i;
        so_par(o);
        so_b(o, C_LABEL, "Where SRS is running"); so_par(o);
        if (e->vm) {
            so_kvf(o, "Virtual machine", C_ORANGE, "yes: %s", e->vm_name);
            so_kvf(o, "  how SRS knows", C_GRAY, "%s%s%s%s%s%s%s", e->vm_flag ? "the processor's hypervisor flag" : "",
                   e->vm_flag && *e->vm_cpuid ? "; " : "", *e->vm_cpuid ? "CPUID signature \"" : "", e->vm_cpuid, *e->vm_cpuid ? "\"" : "",
                   (e->vm_flag || *e->vm_cpuid) && *e->vm_dmi ? "; " : "", *e->vm_dmi ? "the machine's name (DMI)" : "");
            if (*e->vm_dmi) so_kv(o, "  machine name", C_GRAY, e->vm_dmi);
        } else if (e->xen_dom0)
            so_kv(o, "Virtual machine", C_BLACK, "no: this is the real PC, as Xen's control domain (dom0); it has the real hardware");
        else
            so_kv(o, "Virtual machine", C_BLACK, "no: this is the real PC (no hypervisor flag, no virtual machine name in DMI)");
        if (e->sandbox) so_kvf(o, "Sandbox", C_ORANGE, "yes: %s%s%s%s", e->sb_name, *e->sb_app ? " (" : "", e->sb_app, *e->sb_app ? ")" : "");
        else if (e->snap_classic) so_kvf(o, "Sandbox", C_BLACK, "no: a snap with classic confinement (%s), which is not sandboxed", e->sb_app);
        else so_kv(o, "Sandbox", C_BLACK, "no: not inside Flatpak or Snap");
        if (e->vm) {
            so_par(o);
            so_b(o, C_LABEL, "What is limited in a virtual machine"); so_par(o);
            for (l = srs_runenv_vm_limits(), i = 0; l[i]; i++) limit_line(o, l[i]);
        }
        if ((l = srs_runenv_sandbox_limits())) {
            so_par(o);
            snprintf(b, sizeof b, "What is limited inside the %s sandbox", e->sb_name);
            so_b(o, C_LABEL, b); so_par(o);
            for (i = 0; l[i]; i++) limit_line(o, l[i]);
        }
    }
    so_board_footer(o);
}

/* [cpu-export] - what srs-gui exports about the CPU (same data SIV hands to LCD/OSD tools) */
static void s_cpu_export(srs_out *o)
{
    static const int tabs[] = { 200 };
    int i;
    double maxf = 0;
    so_tabs(o, tabs, 1);
    so_kv(o, "CPU.Name", C_BLACK, sys_cpu_name());
    for (i = 0; i < ncpu(); i++) { long v; char p[128]; snprintf(p, sizeof p, SYSCPU "/cpu%d/cpufreq/scaling_cur_freq", i); if (rd_long(p, &v) && v > maxf) maxf = v; }
    so_kvf(o, "CPU.Clock.Max", C_BLACK, "%.0f MHz", maxf / 1000);
    so_kvf(o, "CPU.Count", C_BLACK, "%d", ncpu());
    so_note(o, "Use \"srs-gui -save=[cpu-export]=FILE\" to write this to a file for other tools.");
}

/* [power-states] - P-states (amd_pstate / CPPC), C-states summary, system sleep states */
static void s_power_states(srs_out *o)
{
    static const int tabs[] = { 260 };
    char b[256], h[32];
    int s;
    so_siv_header(o, "CPU Power States");
    so_tabs(o, tabs, 1);
    so_b(o, C_VALUE, "Performance states (CPPC)"); so_par(o);
    if (rd_str(SYSCPU "/cpu0/cpufreq/amd_pstate_highest_perf", b, sizeof b)) so_kv(o, "Highest perf (cpu0)", C_BLACK, b);
    if (rd_str(SYSCPU "/cpu0/acpi_cppc/nominal_perf", b, sizeof b)) so_kv(o, "Nominal perf", C_BLACK, b);
    if (rd_str(SYSCPU "/cpu0/acpi_cppc/lowest_nonlinear_perf", b, sizeof b)) so_kv(o, "Lowest non-linear perf", C_BLACK, b);
    if (rd_str(SYSCPU "/cpu0/acpi_cppc/lowest_perf", b, sizeof b)) so_kv(o, "Lowest perf", C_BLACK, b);
    if (rd_str(SYSCPU "/cpu0/acpi_cppc/nominal_freq", b, sizeof b)) { fmt_hz(atof(b) * 1e6 * cpu_clock_ratio(), h, sizeof h); so_kv(o, "Nominal frequency", C_BLACK, h); }
    if (rd_str(SYSCPU "/cpu0/acpi_cppc/lowest_freq", b, sizeof b)) { fmt_hz(atof(b) * 1e6 * cpu_clock_ratio(), h, sizeof h); so_kv(o, "Lowest frequency", C_BLACK, h); }
    if (rd_str(SYSCPU "/cpu0/cpufreq/cpuinfo_max_freq", b, sizeof b)) { fmt_hz(atof(b) * 1e3 * cpu_clock_ratio(), h, sizeof h); so_kv(o, "Maximum (boost) frequency", C_BLACK, h); }
    clock_ratio_note(o, "Nominal, lowest and maximum frequency", 0);
    if (rd_str(SYSCPU "/cpu0/cpufreq/cpuinfo_transition_latency", b, sizeof b)) so_kvf(o, "Transition latency", C_GRAY, "%s ns", b);
    so_par(o);
    so_b(o, C_VALUE, "Idle states (cpu0)"); so_par(o);
    for (s = 0; s < 16; s++) {
        char d[128], nm[32], desc[96], lat[32], dis[8] = "0";
        snprintf(d, sizeof d, SYSCPU "/cpu0/cpuidle/state%d", s);
        if (!path_exists(d)) break;
        rd_fmt(nm, sizeof nm, "%s/name", d);
        rd_fmt(desc, sizeof desc, "%s/desc", d);
        rd_fmt(lat, sizeof lat, "%s/latency", d);
        rd_fmt(dis, sizeof dis, "%s/disable", d);
        so_kvf(o, nm, atoi(dis) ? C_GRAY : C_BLACK, "%s  exit latency %s us%s", desc, lat, atoi(dis) ? "  (disabled)" : "");
    }
    so_par(o);
    so_b(o, C_VALUE, "System sleep states"); so_par(o);
    if (rd_str("/sys/power/state", b, sizeof b)) so_kv(o, "Supported", C_BLACK, b);
    if (rd_str("/sys/power/mem_sleep", b, sizeof b)) so_kv(o, "Suspend type", C_BLACK, b);
    if (rd_str("/sys/power/disk", b, sizeof b)) so_kv(o, "Hibernate mode", C_BLACK, b);
}

/* [numa-speeds] - SIV measures per-node memory speed; here: node layout + the last Latency run (never runs it) */
static void s_numa_speeds(srs_out *o)
{
    static const int tabs[] = { 220 };
    char path[1100], *txt;
    const char *h = getenv("HOME");
    so_siv_header(o, "NUMA Memory Speed");
    so_tabs(o, tabs, 1);
    {
        char **e;
        int n = dir_list("/sys/devices/system/node", &e), i, nodes = 0;
        for (i = 0; i < n; i++) nodes += !strncmp(e[i], "node", 4);
        dir_free(e, n);
        so_kvf(o, "NUMA nodes", C_BLACK, "%d%s", nodes, nodes == 1 ? " (uniform memory access - every CPU sees the same latency)" : "");
    }
    snprintf(path, sizeof path, "%s/.cache/srs/bench-latency.txt", h ? h : "");
    if (rd_all(path, &txt) >= 0) {
        struct stat st;
        char when[64] = "";
        if (stat(path, &st) == 0) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&st.st_mtime));
        so_kv(o, "Last Latency run", C_VALUE, *when ? when : "date not known");
        so_par(o);
        so_lines(o, C_BLACK, txt);
        free(txt);
    } else {
        so_kv(o, "Memory latency", C_ORANGE, o->gui ? "Not measured yet - press Run above (the Memory Latency benchmark), or Benchmarks & Stress > Memory Latency"
                                                     : "Not measured yet - Benchmarks & Stress > Memory Latency, then Run");
    }
}

/* [cpu-monitor] 4.0: the CPU Monitor page (cpu_mon.c): limits and what holds the CPU back, per core clock / voltage /
   temperature / rank, EPP, eCLK. Read as this user; the PM table through cpm_report_dir (SRS_RSMU_DIR; never the real driver in a test) */
static void s_cpu_monitor(srs_out *o)
{
    cpm_sample s;
    const char *ts = getenv("SRS_TESTING"), *tr = getenv("SRS_TEST_SYSFS_ROOT");
    /* tests: a made-up /sys (SRS_TESTING=1 and an absolute SRS_TEST_SYSFS_ROOT, as cpu_topo.c's rule), so the item does not depend on this PC's cores */
    cpm_sample_read(NULL, ts && !strcmp(ts, "1") && tr && tr[0] == '/' && tr[1] && strlen(tr) < 200 ? tr : "", &s);
    cpm_render_monitor(o, &s, NULL);
}

/* [machine-checks] 4.0: machine-check reports in the kernel log since boot, per core, bank and kind, in plain words (mce_monitor.c).
   Read as this user (/dev/kmsg), once per rendering; a log this user cannot read, lost lines and a wrapped log are said, never "none" */
/* [msr-view] 4.0 (task 10): the MSR Viewer - every named MSR of SRS's list (cpu_hwread.c) on every CPU, read NOW by SRS's GPU
   service through the read-only descriptors systemd opened for it, in hex, with MSR Setup's decoders (msr_fields). ON DEMAND
   ONLY (ruling C1-7): each MSR read wakes its CPU, so this item (refresh 0) is the only caller of chr_msr_read(_within) - never the
   Monitor, a check, a sampler or a timer. When the service cannot read them, srs-root's list from the last Run as root */
static void s_msr_view(srs_out *o)
{
    chr_msr *m;
    chr_status st;
    int n = 0, i, c, fam = -1;
    so_head(o, "MSR Viewer");
    so_note(o, "Model-specific registers on every CPU, read just now by SRS's GPU service: only SRS's own list of named "
               "registers, never one that holds a kernel or physical address and never the RAPL energy counters. systemd opens the "
               "msr files read-only for the service, so it cannot write an MSR. Each read wakes its CPU for a moment, so they are "
               "read only when this page is made or refreshed.");
    if (!(m = calloc(CHR_MSR_NAMED, sizeof *m))) { so_kv(o, "Not read", C_ORANGE, "out of memory"); return; }
    if (chr_msr_read_within(0, CHR_MSR_ITEM_WAIT_MS, m, CHR_MSR_NAMED, &n, &st)) {
        char *txt = NULL;
        const char *mf = so_root_file("msrs.txt");
        so_kv(o, "Not read", C_ORANGE, st.why);
        so_par(o);
        if (mf && rd_all(mf, &txt) > 0) {
            /* fix round 1 (review I2): only the rows SRS shows - the header line, then each row whose MSR is on SRS's list
               (chr_msr_allowed): never APIC_BASE (an address) or the RAPL energy counters (PLATYPUS), whatever the file holds */
            int left = 0;
            char *keep = msrs_allowed_rows(txt, &left);
            if (keep) {
                so_head(o, "From the last Run as root (srs-root's MSR list)");
                so_lines(o, C_BLACK, keep);
                if (left) so_note(o, "Registers SRS does not show (an address or the RAPL energy counters) are left out.");
                so_note(o, "Read once by srs-root (Menu > Run as root), not now. Decoded: MSR Setup (msr-setup).");
                free(keep);
            }
        } else so_note(o, "There is no MSR cache from Run as root either (Menu > Run as root reads them once, read-only).");
        free(txt);
        free(m);
        return;
    }
    {
        kvp ci[40];
        int nci = cpuinfo_cpu(0, ci, 40);
        if (strstr(kv_get(ci, nci, "vendor_id"), "AMD")) fam = atoi(kv_get(ci, nci, "cpu family"));
    }
    so_kvf(o, "CPUs read", C_VALUE, "%d", n ? m[0].ncpu : 0);
    if (st.age_ms > 0) so_kvf(o, "Read", C_GRAY, "up to %d ms ago (SRS's GPU service reads each MSR at most once a second per user)", st.age_ms);
    so_par(o);
    for (i = 0; i < n; i++) {
        const chr_msr *r = &m[i];
        char key[64], line[200], fb[200], lbl[48];
        unsigned long long dv[4] = { 0 };
        int nd = 0, nok = 0, same = 1, d, col;
        snprintf(key, sizeof key, "0x%08X %s", r->msr, r->name);
        for (c = 0; c < r->ncpu; c++) if (r->ok[c]) { if (nok++ && r->v[c] != dv[0]) same = 0; if (nok == 1) dv[0] = r->v[c]; }
        if (r->ncpu && nok == r->ncpu && same) so_kvf(o, key, C_VALUE, "0x%016llX (all %d CPUs)", dv[0], r->ncpu);
        else if (!nok) so_kvf(o, key, C_GRAY, "not readable (all %d CPUs: this CPU does not have it)", r->ncpu);
        else {   /* one value per CPU, four to a line */
            size_t l = 0;
            int on = 0;
            line[0] = 0;
            for (c = 0; c < r->ncpu; c++) {
                char cell[48];
                if (r->ok[c]) snprintf(cell, sizeof cell, "CPU %d 0x%016llX", r->cpu[c], r->v[c]);
                else snprintf(cell, sizeof cell, "CPU %d not readable", r->cpu[c]);
                l = strlen(line);
                snprintf(line + l, sizeof line - l, "%s%s", on ? ", " : "", cell);
                if (++on == 4 || c == r->ncpu - 1) { so_kv(o, key, C_VALUE, line); key[0] = 0; line[0] = 0; on = 0; }
            }
        }
        for (nd = 0, c = 0; c < r->ncpu; c++) {   /* the decoded fields of each distinct value (at most four) */
            if (!r->ok[c]) continue;
            for (d = 0; d < nd && dv[d] != r->v[c]; d++) {}
            if (d == nd && nd < 4) dv[nd++] = r->v[c];
        }
        for (d = 0; d < nd; d++) {
            if ((col = msr_fields(fam, r->msr, dv[d], fb, sizeof fb)) < 0) break;
            snprintf(line, sizeof line, "  %s", msr_field_label(r->msr, lbl, sizeof lbl));
            if (nd > 1) so_kvf(o, line, col, "%s (0x%016llX)", fb, dv[d]);
            else so_kv(o, line, col, fb);
        }
    }
    so_par(o);
    so_note(o, "\"not readable\": the CPU does not have that register (the read failed), so no number is shown. Raw values only; "
               "the CPU's machine-check banks (MCAn_*) are on SRS's list too, asked one register at a time, and are not shown here: "
               "Machine Checks (machine-checks) explains the reports the kernel logged.");
    free(m);
}

/* (fix round 1, I-2) srs-gui sets this hook: the journal (journalctl may take seconds) is never read on its main loop */
const mcm_counts *(*srs_mce_async)(void);

static void s_machine_checks(srs_out *o)
{
    ct_core c[CT_MAX_CORES];
    mcm_counts k;
    int n = ct_cores(c, CT_MAX_CORES);
    mcm *m;
    if (o->gui && srs_mce_async) {   /* the window: the kernel log here (fast), the journal's part from the window's worker thread */
        const mcm_counts *full;
        m = mcm_open(c, n > 0 ? n : 0, &k);
        if (mcm_wants_journal(m)) {
            if ((full = srs_mce_async()) && full->checked) k = *full;   /* the reading that just ended */
            else if (full) snprintf(k.journal_why, sizeof k.journal_why, "%s", full->why[0] ? full->why : "the systemd journal could not be read");
            else k.journal_pending = 1;                /* still reading: the kernel log's counts, and it says so */
        }
    } else m = mcm_open_opts(c, n > 0 ? n : 0, &k, MCM_OPEN_JOURNAL);   /* (n4) a wrapped log: the journal's older lines too */
    so_head(o, "Machine Checks");
    mcm_render(o, &k);
    mcm_close(m);
}

const srs_item sec_cpu[] = {
    { "cpus", "hardware", "CPU Summary", B_LINUX, 0, "/proc/cpuinfo", s_cpus, 0, "cpu" },
    { "cpu", "xxb", "CPU Table", B_LINUX, 0, "/sys/devices/system/cpu, cpufreq, amd_pstate", s_cpu, 2000, "cpu" },
    { "processors", "hardware", "Processors", B_LINUX, 0, "/sys/devices/system/cpu/*/topology, /proc/cpuinfo", s_processors, 0, "cpu" },
    { "processor", "hardware", "Processor", B_LINUX, 0, "/proc/cpuinfo, cpu*/cache", s_processor, 0, "cpu" },
    { "x3d", "hardware", "X3D V-Cache", B_LINUX, 0, "/sys/devices/system/cpu/*/cache/index3; amd_x3d_vcache's amd_x3d_mode; amd_pstate prefcore", s_x3d, 0, "cpu" },
    { "irqmap", "hardware", "Where Interrupts Land", B_LINUX, 0, "/proc/interrupts; /proc/irq/N/smp_affinity_list, effective_affinity_list; irqbalance", s_irqmap, 0, "cpu" },
    { "features", "hardware", "CPUID Features", B_LINUX, 0, "CPUID", s_features, 0, "cpu" },
    { "present", "hardware", "Processor Features Present", B_LINUX, 0, "/proc/cpuinfo flags", s_present, 0, "cpu" },
    { "cpu-bits", "windows", "CPU Description", B_LINUX, 0, "/proc/cpuinfo", s_cpu_bits, 0, "cpu" },
    { "cpuid", "hardware", "CPUID", B_LINUX, 0, "CPUID (all leaves)", s_cpuid, 0, "cpu" },
    { "cpuid-000", "hardware", "CPUID Leaf 0", B_LINUX, 0, "CPUID", s_cpuid0, 0, "cpu" },
    { "cache", "hardware", "Cache Levels", B_LINUX, 0, "/sys/devices/system/cpu/cpu*/cache", s_cache, 0, "cpu" },
    { "cpu-levels", "hardware", "CPU Idle Levels", B_LINUX, 0, "cpuidle", s_cstates, 0, "cpu" },
    { "cpu-speeds", "hardware", "CPU Speeds", B_LINUX, 0, "cpufreq", s_cpu_speeds, 1000, "cpu" },
    { "cpu-clocks", "hardware", "CPU Clocks", B_LINUX, 0, "cpufreq", s_cpu_speeds, 1000, "cpu" },
    { "cpu-timer", "hardware", "CPU Timers", B_LINUX, 0, "clocksource, TSC", s_cpu_timer, 0, "cpu" },
    { "cpu-volts", "hardware", "CPU Voltages", B_LINUX, 0, "Super-I/O hwmon in0", s_cpu_volts, 1000, "cpu" },
    { "cpu-monitor", "hardware", "CPU Monitor", B_LINUX, 0, "cpufreq, k10temp, ryzen_smu PM table (read-only)", s_cpu_monitor, 1000, "cpu" },
    { "machine-checks", "hardware", "Machine Checks", B_LINUX, 0, "/dev/kmsg (the kernel log, read-only; when it has wrapped, journalctl -k -b 0)", s_machine_checks, 0, "cpu" },
    { "msr-view", "hardware", "MSR Viewer", B_LINUX, 0, "srs-burnerd msr_read (/dev/cpu/*/msr, read-only descriptors)", s_msr_view, 0, "cpu" },
    { "microcode", "hardware", "Microcode", B_LINUX, 0, "/sys/devices/system/cpu/cpu*/microcode", s_microcode, 0, "cpu" },
    { "speculation", "windows", "Speculation Control", B_LINUX, 0, "/sys/devices/system/cpu/vulnerabilities", s_speculation, 0, "cpu" },
    { "turbo-boost", "hardware", "Turbo Boost", B_LINUX, 0, "cpufreq boost, amd_pstate", s_turbo, 0, "cpu" },
    { "amd-cpu", "hardware", "AMD Ryzen Power Management", B_LINUX, 0, "amd_pstate", s_amd_cpu, 0, "cpu" },
    { "amd-smu", "hardware", "AMD SMU", B_LINUX, 0, "/sys/kernel/ryzen_smu_drv", s_amd_smu, 0, "cpu" },
    { "cpu-smu", "hardware", "CPU SMU", B_LINUX, 0, "/sys/kernel/ryzen_smu_drv", s_amd_smu, 0, "cpu" },
    { "amd-pmt", "hardware", "AMD PM Table", B_LINUX, 0, "/sys/kernel/ryzen_smu_drv/pm_table_version; pm_table_size", s_amd_pmt_layout, 0, "cpu" },
    { "amd-pmt-0", "hardware", "AMD PM Table 0", B_LINUX, 0, "/sys/kernel/ryzen_smu_drv/pm_table", s_amd_pmt, 0, "cpu" },
    { "amd-tel-0", "hardware", "AMD Telemetry 0", B_LINUX, 0, "zenergy hwmon", s_amd_tel, 2000, "cpu" },
    { "amd-thm-0", "hardware", "AMD Thermal 0", B_LINUX, 0, "k10temp", s_amd_thm, 2000, "cpu" },
    { "amd-tmp", "hardware", "AMD Temperatures", B_LINUX, 0, "k10temp", s_amd_thm, 2000, "cpu" },
    { "amd-fus", "hardware", "AMD Fuses", B_LINUX, 0, "/sys/devices/system/cpu/cpu*/cpufreq/amd_pstate_* (fuse registers via SMN not read)", s_amd_fus, 0, "cpu" },
    { "cpu-oc-data", "hardware", "CPU OC Data", B_ABSENT, 0, "Intel OC mailbox", s_cpu_oc, 0, "cpu" },
    { "cpu-tweak", "hardware", "CPU Tunables", B_LINUX, 0, "cpufreq, smt, isolcpus", s_cpu_tweak, 0, "cpu" },
    { "msrs", "hardware", "MSRs", B_LINUX, 1, "/dev/cpu/*/msr (root)", s_msrs, 0, "cpu" },
    { "msr-setup", "hardware", "MSR Setup", B_LINUX, 0, "/dev/cpu/*/msr; zenergy hwmon (CPU power)", s_msr_setup, 2000, "cpu" },
    { "numa", "hardware", "NUMA", B_LINUX, 0, "/sys/devices/system/node", s_numa, 0, "cpu" },
    { "nodes", "hardware", "Nodes", B_LINUX, 0, "/sys/devices/system/node", s_numa, 0, "cpu" },
    { "group", "hardware", "CPU Groups", B_LINUX, 0, "/sys/devices/system/cpu online/possible/isolated", s_group, 0, "cpu" },
    { "hypervisor", "hardware", "Hypervisor", B_LINUX, 0, "/proc/cpuinfo flags, /dev/kvm, iommu; CPUID 0x40000000, /sys/class/dmi/id, /.flatpak-info, $SNAP", s_hypervisor, 0, "cpu" },
    { "power-states", "hardware", "CPU power states", B_LINUX, 0, "amd_pstate / acpi_cppc, cpuidle, /sys/power", s_power_states, 0, "cpu" },
    { "numa-speeds", "hardware", "NUMA memory speed", B_LINUX, 0, "/sys/devices/system/node + last Latency run", s_numa_speeds, 0, "cpu" },
    { "cpu-export", "hardware", "CPU Export", B_LINUX, 0, "cpufreq", s_cpu_export, 0, "cpu" },
    { NULL, NULL, NULL, B_LINUX, 0, NULL, NULL, 0, NULL }
};
