/* tests/burnerd_fuzz.c - fuzz target for srs-burnerd's request reader, its whole answer path (the six write requests
 * included: they go through the planner and the writer into the made-up card's files) and the OverDrive table reader
 * (design 2.7: "a fuzz target for the request parser and for the OverDrive table parser").
 *
 *   make fuzz-burnerd             libFuzzer (clang -fsanitize=fuzzer,address,undefined), FUZZ_SECONDS, one thread
 *   make test-burnerd             the same function, built with gcc -DBD_FUZZ_REPLAY: every seed file once, then
 *                                 --mutate N mutations of them (a fixed random seed), under ASan + UBSan
 *
 * 3.0 phase 6: each input is also read by the search runner's readers, which read text other programs wrote (the step
 * test's JSON result, the runner's event lines and run records the window reads back): bs_judge, bs_event_parse and
 * bs_record_parse (burner_search.c, over tjson.c) must never read past the input, and their words stay short and printable.
 *
 * Each input is used six ways (also as the limits file and the settings file the service reads, and - phase 5 - as one
 * kernel device event for the reset watch, rw_parse): as a request line (bd_parse); as files of a made-up card plus a request answered by
 * bd_answer on a made-up /sys in a scratch folder (never the real /sys); and as an OverDrive table text. For the second,
 * the input is split at NUL bytes: REQUEST \0 OVERDRIVE-TABLE \0 UEVENT \0 HWMON-VALUE; the parts go into card1's
 * pp_od_clk_voltage, uevent and hwmon files (power1_cap, temp1_input, freq1_input), next to a valid card0 whose files
 * are put back before every input (a write request may change them). The gates say "agreement accepted, default
 * limits", so a write request that names card0 correctly is written into these scratch files (plain files: the
 * writer's text lands at the start of the file). The root is checked to be a scratch folder before every input: an
 * empty root would mean the real /sys, and the target aborts instead.
 * The answer must always be one line of JSON that starts with {"ok": and has no raw control character; anything else
 * aborts.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner_card.h"
#include "burner_fan.h"
#include "burnerd_api.h"
#include "burnerd_req.h"
#include "burnerd_session.h"
#include "burnerd_watch.h"
#include "burner_plan.h"
#include "burner_nvplan.h"
#include "burnerd_nvidia.h"
#include "burner_search.h"
#include "burnerd_boot.h"
#include "burnerd_cpu.h"
#include "burner_profile.h"
#include "burner_live.h"
#include "burner_expert.h"
#include "cpu_hwread.h"
#include "tjson.h"

#include <ftw.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* (3.0 phase 10 triple check) gpu_top.c, linked for burner_live.c's "limited by", names the PCI ids list of lists.c;
   clang's fuzzer build keeps that function although nothing here calls it. The fuzz target reads no ids list: none */
const char *srs_ids_path(const char *file, char *out, size_t n, const char **src);
const char *srs_ids_path(const char *file, char *out, size_t n, const char **src)
{
    (void)file;
    if (n) out[0] = 0;
    if (src) *src = NULL;
    return NULL;
}

static char root[300];

/* (3.0, NVIDIA) two bytes of the input as a number lo .. lo + span - 1 */
static int fz_v(const unsigned char *u, size_t size, size_t *i, int lo, int span)
{
    unsigned hi = *i < size ? u[(*i)++] : 0, lw = *i < size ? u[(*i)++] : 0;
    return (int)((hi << 8 | lw) % (unsigned)span) + lo;
}
/* inputs that named the placeholder session (its own session opened first, the placeholder replaced by the real name),
   and how many of them were answered with "ok": true. The replay fails if there were some and none was answered ok:
   then the open session's paths were not reached at all (as when the name lost its first digit) */
static long sess_named, sess_ok;

static void put_file(const char *rel, const void *b, size_t n)
{
    char p[400];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, rel);
    if (!(f = fopen(p, "wb"))) abort();
    if (n && fwrite(b, 1, n, f) != n) abort();
    fclose(f);
}

static void mk(const char *rel)
{
    char p[400];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    if (mkdir(p, 0700)) abort();
}

static int rm_one(const char *p, const struct stat *st, int fl, struct FTW *ftw) { (void)st; (void)fl; (void)ftw; return remove(p); }
static void rm_root(void) { if (root[0]) nftw(root, rm_one, 16, FTW_DEPTH | FTW_PHYS); }

/* a made-up /sys with two cards, once per process; removed at exit */
static void make_root(void)
{
    static const char *const dirs[] = { "sys", "sys/class", "sys/class/drm", "sys/class/drm/card0", "sys/class/drm/card0/device",
        "sys/class/drm/card0/device/power", "sys/class/drm/card0/device/hwmon", "sys/class/drm/card0/device/hwmon/hwmon0",
        "sys/class/drm/card1", "sys/class/drm/card1/device", "sys/class/drm/card1/device/power", "sys/class/drm/card1/device/hwmon",
        "sys/class/drm/card1/device/hwmon/hwmon1", "proc", "run",
        /* 3.0 (the expert pages): the firmware version, the IP list, a board sensor, the debug folder, srs-root's list */
        "sys/class/drm/card1/device/fw_version", "sys/class/drm/card1/device/ip_discovery", "sys/class/drm/card1/device/ip_discovery/die",
        "sys/class/drm/card1/device/ip_discovery/die/0", "sys/class/drm/card1/device/ip_discovery/die/0/MP1",
        "sys/class/drm/card1/device/ip_discovery/die/0/MP1/0", "sys/class/hwmon", "sys/class/hwmon/hwmon9", "sys/kernel", "sys/kernel/debug",
        "sys/kernel/debug/dri", "sys/kernel/debug/dri/0", ".cache", ".cache/srs", ".cache/srs/root", "lib", "lib/firmware", "lib/firmware/amdgpu", NULL };
    static const char ue[] = "DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n";
    const char *t = getenv("TMPDIR");
    int i;
    snprintf(root, sizeof root, "%s/srs-burnerd-fuzz.XXXXXX", t && t[0] == '/' && strlen(t) < 200 ? t : "/tmp");
    if (!mkdtemp(root)) abort();
    atexit(rm_root);
    for (i = 0; dirs[i]; i++) mk(dirs[i]);
    put_file("sys/class/drm/card0/device/vendor", "0x1002\n", 7);
    put_file("sys/class/drm/card0/device/device", "0x7550\n", 7);
    put_file("sys/class/drm/card0/device/subsystem_vendor", "0x1eae\n", 7);
    put_file("sys/class/drm/card0/device/subsystem_device", "0x8811\n", 7);
    put_file("sys/class/drm/card0/device/uevent", ue, sizeof ue - 1);
    put_file("sys/class/drm/card0/device/power/runtime_status", "active\n", 7);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/power1_cap_min", "212000000\n", 10);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/power1_cap_max", "374000000\n", 10);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/power1_cap_default", "304000000\n", 10);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/temp1_label", "edge\n", 5);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/temp1_input", "27000\n", 6);
    put_file("sys/class/drm/card1/device/vendor", "0x1002\n", 7);
    put_file("sys/class/drm/card1/device/power/runtime_status", "active\n", 7);
    put_file("sys/class/drm/card1/device/hwmon/hwmon1/temp1_label", "junction\n", 9);
    {   /* 4.0 chain C: a made-up Ryzen 7000 and its ryzen_smu folder, so cpu_pm_read and umc_read reach their readers; "smn" is a
           plain scratch file here (a select lands in it and is read back), the lock file is there */
        static const char ci[] = "vendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\n";
        static const unsigned char ver[4] = { 0x04, 0x01, 0x54, 0x00 };
        static float pm[426];
        mk("sys/kernel/ryzen_smu_drv");
        put_file("proc/cpuinfo", ci, sizeof ci - 1);
        put_file("sys/kernel/ryzen_smu_drv/codename", "20\n", 3);
        put_file("sys/kernel/ryzen_smu_drv/pm_table_version", ver, 4);
        put_file("sys/kernel/ryzen_smu_drv/pm_table", pm, sizeof pm);
        put_file("sys/kernel/ryzen_smu_drv/smn", "", 0);
        put_file("run/srs-smn.lock", "", 0);
    }
    {   /* 4.0 chain C, task 11: a made-up EC (ec_sys loaded read-only), so ec_read reaches its reader */
        static unsigned char io[256];
        int k;
        for (k = 0; k < 256; k++) io[k] = (unsigned char)(k ^ 0x5A);
        mk("sys/kernel/debug/ec"); mk("sys/kernel/debug/ec/ec0"); mk("sys/module"); mk("sys/module/ec_sys"); mk("sys/module/ec_sys/parameters");
        put_file("sys/kernel/debug/ec/ec0/io", io, sizeof io);
        put_file("sys/module/ec_sys/parameters/write_support", "N\n", 2);
    }
}

static const char od0[] = "OD_SCLK_OFFSET:\n300Mhz\nOD_MCLK:\n0: 676Mhz\n1: 1375MHz\nOD_VDDGFX_OFFSET:\n-110mV\nOD_RANGE:\n"
                          "SCLK_OFFSET: -500Mhz 1000Mhz\nMCLK: 97Mhz 1500Mhz\nVDDGFX_OFFSET: -200mv 0mv\n";

/* the gates for the fuzz run: the agreement accepted, the default limits (so write requests reach the writer) */
static void fuzz_gates(bd_gates *g) { g->agreement = BD_AGREEMENT_VERSION; }
/* (4.0 Task 7) the CPU gates: sometimes the CPU agreement is accepted, so a cpu_co_session_begin reaches the SMU-tool check and the
   write gate - which refuses (the made-up root has no ryzen_smu driver: read-only, nothing is sent) */
static int fuzz_cpu_agree;
static void fuzz_cpu_gates(bd_cpu_gates *g) { g->conf_ok = 1; g->floor = BP_CPU_FLOOR_DEFAULT; g->agreement = fuzz_cpu_agree ? BD_CPU_AGREEMENT_VERSION : 0; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    bd_request rq;
    bd_buf o = { 0 };
    char err[200], *text;
    bc_card c;
    size_t i;
    if (size > BD_MAX_LINE + 16) return 0;
    if (!bd_parse((const char *)data, size, &rq, err, sizeof err)) {
        if (rq.method < BDM_STATUS || (rq.method > BDM_NVME_PS_READ && !BDM_IS_CPU_TUNE(rq.method))) abort();   /* (4.0: chain A's four CPU CO session methods, then chain C's four reads, ec_read the last of the enum; RQ-D7: chain D's two methods) */
        /* (4.0 Task 7) the CPU CO session: "Core N" and a value in range, never a card, a name or a message; a session named */
        if (BDM_IS_CPU(rq.method) && (rq.has_pci || rq.wake || rq.has_name || rq.co_core < 0 || rq.co_core > 255 || rq.co_value < -50 || rq.co_value > 50 ||
                                      (rq.has_co_floor && (rq.co_floor < -50 || rq.co_floor > 0)) || (rq.ignore_smu_tool != 0 && rq.ignore_smu_tool != 1))) abort();
        if (BDM_IS_CPU(rq.method) && rq.method != BDM_CPU_SESSION_BEGIN && !rq.has_session) abort();
        if (rq.has_co_floor && rq.method != BDM_CPU_SESSION_BEGIN) abort();
        if ((rq.accept_current != 0 && rq.accept_current != 1) || (rq.accept_current && rq.method != BDM_CPU_SESSION_BEGIN)) abort();   /* (Task 8 fix round 1) */
        if ((rq.accept_current_limits != 0 && rq.accept_current_limits != 1) || (rq.accept_current_limits && rq.method != BDM_CPU_SESSION_BEGIN)) abort();   /* (chain D Task 12 fix round 1, I-3) */
        if ((rq.accept_current_boost != 0 && rq.accept_current_boost != 1) || (rq.accept_current_boost && rq.method != BDM_CPU_SESSION_BEGIN)) abort();   /* (chain D final review, M-3) */
        if (!BDM_IS_CPU(rq.method) && ((rq.co_core && rq.method != BDM_CPU_BOOST_SET) || rq.co_value || rq.has_co_floor ||
                                       (rq.ignore_smu_tool && rq.method != BDM_CPU_LIMITS_SET))) abort();   /* RQ-D7: a core goes with cpu_boost_set, ignore_smu_tool with cpu_limits_set */
        /* 4.0 chain C: the four hardware reads name no card, no session, nothing to wake; umc_read names a channel 0 .. 15 and
           nothing else; no other request carries a channel */
        if (BDM_IS_HWREAD(rq.method) && (rq.has_pci || rq.wake || rq.has_session || rq.has_name || rq.want.override_lact)) abort();
        if (rq.method == BDM_UMC_READ && (!rq.has_channel || rq.channel < 0 || rq.channel > BD_UMC_MAX_CHANNEL)) abort();
        if (rq.method != BDM_UMC_READ && (rq.has_channel || rq.channel)) abort();
        /* task 10: only msr_read carries an MSR, and only one of the allow-list - never a denied one (RAPL, an address) */
        if (rq.has_msr && (rq.method != BDM_MSR_READ || !chr_msr_allowed(rq.msr) || chr_msr_denied(rq.msr) || !chr_msr_name(rq.msr))) abort();
        if (!rq.has_msr && rq.msr) abort();
        /* 4.2.2: nvme_ps_read carries no field at all (never a controller, a path or an opcode) */
        if (rq.method == BDM_NVME_PS_READ && (rq.has_channel || rq.has_msr || rq.has_pci || rq.wake || rq.has_session || rq.has_name)) abort();
        /* task 11: ec_read carries no field at all (never a register, a bank or a value) */
        if (rq.method == BDM_EC_READ && (rq.has_channel || rq.has_msr || rq.has_pci || rq.wake || rq.has_session || rq.has_name)) abort();
        {   /* RQ-D7, chain D's own checks (Task 7): cpu_boost_set / cpu_limits_set name a session, never a card, a name or a CO; each field in its range */
            int li, anylim = 0;
            for (li = 0; li < CS_LIM_N; li++) anylim |= rq.has_lim[li];
            if (BDM_IS_CPU_TUNE(rq.method)) {
                if (rq.has_pci || rq.wake || rq.has_name || !rq.has_session || rq.co_value || rq.has_co_floor || rq.accept_current) abort();
                if (rq.ignore_pstate_tool != 0 && rq.ignore_pstate_tool != 1) abort();
                if (rq.method == BDM_CPU_BOOST_SET) {
                    if (anylim || rq.ignore_smu_tool) abort();
                    if (!rq.has_boost && !rq.epp[0] && !rq.has_max) abort();   /* it asks for at least one thing */
                    if (rq.has_boost && rq.boost != 0 && rq.boost != 1) abort();
                    if (rq.epp[0] && !cpw_ps_epp_word_ok(rq.epp)) abort();
                    if (rq.has_max && (rq.max_mhz < 100 || rq.max_mhz > 10000)) abort();
                    if (rq.has_core && (!rq.has_max || rq.co_core < 0 || rq.co_core > 255)) abort();   /* a core goes with a highest clock */
                    if (!rq.has_core && rq.co_core) abort();
                } else {
                    if (!anylim || rq.has_boost || rq.epp[0] || rq.has_max || rq.has_core || rq.ignore_pstate_tool) abort();
                    if ((rq.has_lim[CS_LIM_PPT] && (rq.lim[CS_LIM_PPT] < 1 || rq.lim[CS_LIM_PPT] > 5000)) || (rq.has_lim[CS_LIM_TDC] && (rq.lim[CS_LIM_TDC] < 1 || rq.lim[CS_LIM_TDC] > 2000)) ||
                        (rq.has_lim[CS_LIM_EDC] && (rq.lim[CS_LIM_EDC] < 1 || rq.lim[CS_LIM_EDC] > 2000)) || (rq.has_lim[CS_LIM_TCTL] && (rq.lim[CS_LIM_TCTL] < 30 || rq.lim[CS_LIM_TCTL] > 115))) abort();
                }
            } else if (anylim || rq.has_boost || rq.epp[0] || rq.has_max || rq.has_core || rq.ignore_pstate_tool) abort();   /* no other method carries D's fields */
        }
        if (rq.method == BDM_CPU_CO_READ && (rq.has_pci || rq.wake || rq.has_session || rq.has_name)) abort();   /* no fields at all */
        if (rq.method == BDM_VF_SNAPSHOT && !rq.has_pci) abort();
        if (rq.method == BDM_APPLY_LOCK && (!rq.want.has_lock || rq.want.lock_min_mhz < 1 || rq.want.lock_max_mhz < 1 || rq.want.unlock)) abort();
        if (rq.method == BDM_RESET_LOCK && (!rq.want.unlock || rq.want.has_lock)) abort();
        /* 3.0, the fan: names its card, never wakes one, never carries "test anyway"; a curve has 1 .. 8 points 0 .. 255
           and its typed temperature */
        if (BDM_IS_FAN(rq.method) && (!rq.has_pci || rq.wake || rq.want.override_lact)) abort();
        if (rq.method == BDM_APPLY_FAN_CURVE && (rq.fan_n < 1 || rq.fan_n > BF_MAX_PTS || rq.fan_full_c == BF_NONE)) abort();
        if (rq.method == BDM_APPLY_ZERO_RPM && (!rq.has_zero || (rq.zero_rpm != 0 && rq.zero_rpm != 1))) abort();
        for (i = 0; rq.method == BDM_APPLY_FAN_CURVE && i < (size_t)rq.fan_n; i++) if (rq.fan[i].t_c < 0 || rq.fan[i].t_c > 255 || rq.fan[i].pct < 0 || rq.fan[i].pct > 255) abort();
        if (BDM_IS_WRITE(rq.method) && (!rq.has_pci || rq.wake)) abort();   /* a write names its card and never wakes one */
        if (rq.has_pci && !bc_pci_ok(rq.pci)) abort();
        if ((rq.method == BDM_SESSION_HEARTBEAT || rq.method == BDM_SESSION_END) && (!rq.has_session || strlen(rq.session) != BD_TOKEN_LEN)) abort();
        if (rq.method == BDM_SESSION_END && rq.restore != BD_RESTORE_START && rq.restore != BD_RESTORE_KEEP) abort();
    } else if (!err[0]) abort();   /* a refusal always says why */
    {   /* the same bytes as one kernel device event (NULs inside, as the kernel sends them) */
        rw_event e;
        int r = rw_parse((const char *)data, size, &e);
        if (r < -1 || r > 1) abort();
        if (r == 1) {
            const char *f[4] = { e.kind, e.pci, e.detail, e.task };
            int k;
            if (!e.kind[0] || !bc_pci_ok(e.pci)) abort();
            for (k = 0; k < 4; k++) { const char *q; for (q = f[k]; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q >= 0x7f || *q == '"' || *q == '\\') abort(); }
        }
    }
    {   /* 3.0 RTM (owner F6): the same bytes as CoolerControl's config.toml (bc_cc_parse, NULs inside too): 1, 0 or -1, a
           refusal always says why, the names it gives are short */
        char gpus[200], why[400];
        int r = bc_cc_parse((const char *)data, size, gpus, sizeof gpus, why, sizeof why);
        if (r < -1 || r > 1 || (r < 0 && !why[0]) || (r > 0 && !gpus[0]) || strlen(gpus) >= sizeof gpus || strlen(why) >= sizeof why) abort();
    }
    {   /* 3.0, NVIDIA: the clock lock record's reader, and the NVIDIA planner on a card and a request made of the input's
           bytes - an allowed plan never asks NVML for a value outside NVML's ranges or SRS's NVIDIA limits: the core offset
           at most the ceiling (and past the suggested cap only when confirmed), the memory offset at most its ceiling, the
           power limit never above factory, a lock only inside the supported clocks */
        char *t = malloc(size + 1);
        int mn, mx, k;
        bc_card g;
        bp_want w;
        bp_limits L;
        bn_plan p;
        bn_limits N;
        const char *code;
        char m[600];
        const unsigned char *u = data;
        size_t i = 0;
        if (!t) abort();
        memcpy(t, data, size);
        t[size] = 0;
        if (!bd_nv_lock_parse(t, "11111111-2222-3333-4444-555555555555", &mn, &mx) && (mn < 1 || mx < mn || mx >= 100000)) abort();
        free(t);
#define B() (i < size ? u[i++] : 0)
#define V(lo, span) fz_v(u, size, &i, lo, span)
        memset(&g, 0, sizeof g);
        bc_nv_clear(&g);
        g.vendor = "nvidia";
        snprintf(g.driver, sizeof g.driver, "nvidia");
        g.nv = B() & 1 ? 1 : -1;
        g.asleep = (B() & 7) == 7;
        g.vo_mv = g.sclk_off_mhz = g.mclk_max_mhz = BC_NONE;
        g.nv_r_core[0] = V(-3000, 3001); g.nv_r_core[1] = V(-500, 4000); g.nv_core_off = V(-3000, 6000);
        g.nv_r_mem[0] = V(-5000, 5001); g.nv_r_mem[1] = V(-500, 8000); g.nv_mem_off = V(-5000, 10000);
        g.nv_clk_min = V(0, 3000); g.nv_clk_max = V(0, 4000);
        g.cap_min_w = V(1, 400); g.cap_max_w = V(1, 900); g.cap_default_w = V(1, 900); g.cap_w = V(1, 900);
        if ((B() & 15) == 15) g.cap_default_w = BC_NONE;
        if ((B() & 15) == 15) g.nv_r_core[0] = BC_NONE;
        memset(&w, 0, sizeof w);
        k = B();
        w.reset = (k & 0x3f) == 0x3f;
        w.has_sclk = k & 1; w.sclk_off_mhz = V(-4000, 8000);
        w.has_nvmem = k & 2; w.nvmem_off_mhz = V(-6000, 12000);
        w.has_power = k & 4; w.power_w = V(1, 1000);
        w.has_lock = k & 8; w.lock_min_mhz = V(1, 4000); w.lock_max_mhz = V(1, 4500);
        w.unlock = (k & 16) && !(k & 8);
        w.has_vo = (k & 0xc0) == 0xc0; w.vo_mv = -50;
        w.past_suggested_cap = B() & 1;
        w.above_factory_power = B() & 1;
        w.override_lact = B() & 1;
        bp_limits_default(&L);
        L.ceiling_mhz = V(0, 1200);
        L.allow_lact_override = B() & 1;
        bn_limits_of(&L, &N);
        if (!bn_make(&g, &L, &w, B() & 1, &p, &code, m, sizeof m)) {
            if (g.nv != 1 || g.asleep || p.n > BN_MAX_OPS) abort();
            for (k = 0; k < p.n; k++) {
                const bn_op *o = &p.op[k];
                if (o->op == BN_OP_CORE && !p.reset && (o->a > N.core_ceiling || o->a < g.nv_r_core[0] || o->a > g.nv_r_core[1] ||
                                                        (o->a > N.core_cap && !w.past_suggested_cap))) abort();
                if (o->op == BN_OP_MEM && !p.reset && (o->a > N.mem_ceiling || o->a < g.nv_r_mem[0] || o->a > g.nv_r_mem[1])) abort();
                if (o->op == BN_OP_POWER && (g.cap_default_w == BC_NONE || o->a > g.cap_default_w || o->a < g.cap_min_w || o->a > g.cap_max_w)) abort();
                if (o->op == BN_OP_LOCK && (o->a > o->b || o->a < g.nv_clk_min || o->b > g.nv_clk_max)) abort();
                if (p.reset && o->op != BN_OP_UNLOCK && o->op != BN_OP_UNLOCK_MEM && o->a != 0 && o->op != BN_OP_POWER) abort();
            }
        } else if (!code || !code[0] || !m[0]) abort();
#undef B
#undef V
    }
    {   /* 3.0 phase 6: the search runner's readers (NUL-terminated copy: they read C strings) */
        char *t = malloc(size + 1);
        bs_step_in in;
        bs_step_out out;
        bs_event ev;
        bs_record rec;
        if (!t) abort();
        memcpy(t, data, size);
        t[size] = 0;
        memset(&in, 0, sizeof in);
        in.exit_code = size ? data[0] % 20 : 0;
        in.json = t;
        bs_judge(&in, &out);
        if (out.verdict < BSV_PASS || out.verdict > BSV_LIMIT || !out.failure || strlen(out.detail) >= sizeof out.detail) abort();
        if (out.verdict == BSV_PASS && (in.exit_code != 0 || out.failure[0])) abort();   /* a pass needs exit 0 and a JSON "pass" */
        /* 3.0 phase 8 triple check: every number read is finite, and a speed is no speed (-1) or 0 .. 10^8 */
        if (!isfinite(out.gflops) || !isfinite(out.seconds) || out.gflops > 1e8 || (out.gflops < 0 && out.gflops != -1)) abort();
        /* 3.0 phase 9: a bandwidth is none (-1) or above 0 and at most 10^5 GB/s */
        if (!isfinite(out.bw) || out.bw > BS_BW_MAX_GBS || (out.bw <= 0 && out.bw != -1) || out.probe_mb < 0) abort();
        {
            double dd = 0;
            const char *e = tj_decimal(t, &dd);
            if (!e || (e != t && !isfinite(dd))) abort();
        }
        if (bs_event_parse(t, &ev) && (ev.kind <= BSE_UNKNOWN || ev.kind > BSE_PAUSE_END || !isfinite(ev.gflops) || !isfinite(ev.watts) ||
                                       !isfinite(ev.t_s) || !isfinite(ev.step_t_s) || strlen(ev.text) >= sizeof ev.text || !isfinite(ev.bw) ||
                                       ev.bw > BS_BW_MAX_GBS || (ev.bw <= 0 && ev.bw != -1))) abort();
        {   /* 3.0 phase 9: the memory error counters' reader */
            long long rs = -1;
            int rr = bs_ras_parse(t, &rs);
            if (rr != 0 && rr != 1) abort();
            if (rr && (rs < 0 || rs > 3000000000000000000LL)) abort();
            if (!rr && rs != 0) abort();
        }
        {   /* 3.0: the fan files' readers and SRS's fan rules - a curve the rules allow is never too slow, never misses full
               speed by 85 C, never falls, and stays in the driver's range */
            bf_curve fc;
            bf_value fv;
            bf_pt fp[BF_MAX_PTS];
            int fn = 0, k2, cr = bf_parse_curve(t, &fc), pr;
            char fw[400];
            if (!cr && (fc.n < 1 || fc.n > BF_MAX_PTS)) abort();
            for (k2 = 0; !cr && k2 < fc.n; k2++) if (fc.p[k2].t_c < 0 || fc.p[k2].pct < 0 || fc.p[k2].t_c > 999999 || fc.p[k2].pct > 999999) abort();
            if (!bf_parse_value(t, "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &fv) && (!fv.have || fv.v < 0)) abort();
            pr = bf_parse_points(t, fp, BF_MAX_PTS, &fn, fw, sizeof fw);
            if (pr && !fw[0]) abort();
            if (!pr && (fn < 1 || fn > BF_MAX_PTS)) abort();
            if (!pr && !cr && !bf_check_curve(&fc, fp, fn, fw, sizeof fw)) {
                if (fn != fc.n || fp[fn - 1].pct != 100 || fp[fn - 1].t_c > BF_FULL_C || bf_full_c(fp, fn) == BF_NONE) abort();
                /* 3.0 phase 10 triple check: the first point covers the card from idle up */
                if (fp[0].t_c > (fc.t_lo > BF_FLOOR_FROM_C ? fc.t_lo : BF_FLOOR_FROM_C)) abort();
                for (k2 = 0; k2 < fn; k2++) {
                    if (fp[k2].pct < BF_MIN_PCT || fp[k2].pct < bf_floor_pct(fp[k2].t_c) || fp[k2].t_c < fc.t_lo || fp[k2].t_c > fc.t_hi ||
                        fp[k2].pct < fc.s_lo || fp[k2].pct > fc.s_hi) abort();
                    if (k2 && (fp[k2].t_c <= fp[k2 - 1].t_c || fp[k2].pct < fp[k2 - 1].pct)) abort();
                }
            }
            if (!pr && !cr) {   /* the same points against the made-up RX 9070 XT's curve too */
                bf_curve rc;
                bf_parse_curve("OD_FAN_CURVE:\n0: 25C 15%\n1: 39C 19%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\n"
                               "FAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n", &rc);
                if (!bf_check_curve(&rc, fp, fn, fw, sizeof fw) && (fp[fn - 1].pct != 100 || fp[fn - 1].t_c > BF_FULL_C)) abort();
            }
        }
        {   /* 3.0 (the overclock and the efficiency search): the speed rules never turn a failure into a pass and never pass
               a step without a speed; the answer file of the pause; the table's suggestion */
            char typed[40];
            bs_row rows[8];
            int k, idx, nr = 0, ak;
            memset(&in, 0, sizeof in);
            in.exit_code = size ? data[0] % 20 : 0;
            in.json = t;
            in.speed_rule = size > 1 ? data[1] % 4 : BS_SPEED_DROP;   /* (3.0 phase 9: and the bandwidth rule) */
            in.prev_gflops = size > 2 ? data[2] : 0;
            in.best_gflops = size > 3 ? data[3] : 0;
            in.drop_pct = size > 4 ? data[4] % 12 : 2;
            in.watts = size > 5 ? data[5] - 20 : -1;
            in.watts_limit = size > 6 ? data[6] - 10 : 0;   /* (3.0 phase 8 triple check: the plausibility rule) */
            in.samples = size > 7 ? data[7] % 9 : 0;
            in.watts_samples = size > 8 ? data[8] % 9 : 0;
            in.watts_last_t = size > 9 ? data[9] / 4.0 - 1 : -1;
            in.seconds_planned = size > 10 ? data[10] % 9 : 0;
            in.best_bw = size > 11 ? data[11] * 4.0 - 20 : 0;
            in.probe_mb = size > 12 ? data[12] % 4 * 128 : 0;
            in.vram_load = size > 13 ? data[13] & 1 : 0;
            in.mem_errors = size > 14 ? (data[14] & 3) == 3 : 0;
            in.mem_unclear = size > 15 && (data[15] & 7) == 7 ? "fuzz" : NULL;   /* (3.0 phase 9 triple check) */
            in.probe_reps = size > 16 ? data[16] % 3 * 32 : 0;
            in.value = size > 17 ? 1000 + data[17] : 0;
            in.best_value = size > 18 ? 1000 + data[18] : 0;
            {
                bs_step_out o2;
                bs_judge(&in, &o2);
                if (o2.verdict < BSV_PASS || o2.verdict > BSV_LIMIT || !o2.failure || strlen(o2.detail) >= sizeof o2.detail) abort();
                if (o2.verdict == BSV_PASS && (out.verdict != BSV_PASS || (in.speed_rule != BS_SPEED_NONE && in.speed_rule != BS_SPEED_BANDWIDTH && !(o2.gflops > 0)))) abort();
                /* 3.0 phase 9: a step of the VRAM search passes only with a bandwidth ABOVE the best before it, measured with the
                   same probe, and never with the memory error counters risen; wrong values are never a pass */
                if (o2.verdict == BSV_PASS && in.speed_rule == BS_SPEED_BANDWIDTH &&
                    (!(o2.bw > 0) || (in.best_bw > 0 && !(o2.bw > in.best_bw)) || (in.probe_mb > 0 && o2.probe_mb != in.probe_mb))) abort();
                /* 3.0 phase 9 triple check: ... by MORE than the noise (bs_bw_need_pct), with the same copies per run and its size
                   and copies said; a VRAM load passes only after a whole pass and the closing check; counters that cannot be
                   compared are never a pass */
                if (o2.verdict == BSV_PASS && in.speed_rule == BS_SPEED_BANDWIDTH &&
                    ((in.best_bw > 0 && !(o2.bw > in.best_bw * (1 + bs_bw_need_pct(in.best_value, in.value) / 100.0) - 1e-9)) ||
                     o2.probe_mb < 1 || o2.probe_reps < 1 || (in.probe_reps > 0 && o2.probe_reps != in.probe_reps) || o2.bw < BS_BW_MIN_GBS)) abort();
                if (o2.verdict == BSV_PASS && in.vram_load && (o2.passes < 1 || !o2.closing || o2.iterations < o2.fill_parts || o2.fill_parts < 1)) abort();
                if (o2.verdict == BSV_PASS && in.mem_unclear) abort();
                if (o2.verdict == BSV_PASS && (in.mem_errors || o2.errors > 0)) abort();
                if (in.vram_load && !strcmp(o2.failure, "compute-errors")) abort();   /* the VRAM load's wrong values have their own word */
                if (o2.verdict == BSV_PASS && in.speed_rule == BS_SPEED_TABLE && !(in.watts > 0)) abort();
                /* a table row passes only with a believable power draw for its limit, over enough of the step */
                if (o2.verdict == BSV_PASS && in.speed_rule == BS_SPEED_TABLE &&
                    ((in.watts_limit > 0 && (in.watts < in.watts_limit * 0.30 || in.watts > in.watts_limit * 1.10)) ||
                     (in.samples > 0 && in.watts_samples * 2 < in.samples) || (in.seconds_planned > 0 && in.watts_last_t < in.seconds_planned / 2.0))) abort();
            }
            ak = bs_answer_parse(t, "fuzz-run", typed, sizeof typed);
            if (ak < BS_ANSWER_NONE || ak > BS_ANSWER_DECLINE || strlen(typed) >= sizeof typed || (ak != BS_ANSWER_TYPED && typed[0])) abort();
            if (bs_typed_is(typed, 600) && atoi(typed) != 600) abort();   /* the typed number is that number and nothing else */
            if (bs_typed_is(t, 600) && atoi(t) != 600) abort();
            for (k = 0; k + 3 <= (int)size && nr < 8; k += 3, nr++) { rows[nr].value = 100 + data[k]; rows[nr].gflops = data[k + 1] - 5; rows[nr].watts = data[k + 2] - 5; }
            if (bs_table_suggest(rows, nr, size ? 50 + data[size - 1] % 60 : 90, &idx, typed, sizeof typed)) {
                /* never the first row, never a row at or above the first row's power limit, never one without numbers */
                if (idx < 1 || idx >= nr || rows[idx].value >= rows[0].value || !(rows[idx].gflops > 0) || !(rows[idx].watts > 0)) abort();
            } else if (idx != -1) abort();
        }
        bs_record_parse(t, &rec);
        {   /* 3.0 phase 10 triple check: burner_live.c's readers of text and blobs other programs wrote - a run record as CSV
               (it must END: a stray } once made it loop for ever), "limited by" from a gpu_metrics blob, a sample set; the
               CSV cells never start a formula, the zero-RPM rule never allows a stop temperature above 50 C or not known */
            FILE *dn = fopen("/dev/null", "w"), *mf;
            char w1[100], w2[200], wy[300], cell[64];
            bl_set *set = malloc(sizeof *set);
            bf_value en, stv;
            if (!dn || !set) abort();
            (void)bl_csv_run(t, dn, wy, sizeof wy);
            fclose(dn);
            bl_limited(data, size, w1, sizeof w1, w2, sizeof w2);
            if (strlen(w1) >= sizeof w1 || strlen(w2) >= sizeof w2 || !w1[0]) abort();
            if (size && (mf = fmemopen((void *)t, size, "r"))) {
                if (!bl_set_read(mf, "fuzz", set, wy, sizeof wy) && (set->n < 0 || set->n > BL_MAXS)) abort();
                fclose(mf);
            }
            bl_csv_text(t, cell, sizeof cell);
            if (strlen(cell) >= sizeof cell || (cell[0] && strchr("=+-@\t\r", cell[0])) || (cell[0] == '"' && cell[1] && strchr("=+-@\t\r", cell[1]))) abort();
            if (cell[0] == '"') {   /* a quoted cell keeps its closing quote: an even number of quotes */
                int qn = 0;
                size_t q;
                for (q = 0; cell[q]; q++) qn += cell[q] == '"';
                if (qn % 2) abort();
            }
            memset(&en, 0, sizeof en); memset(&stv, 0, sizeof stv);
            en.have = 1; en.v = size ? data[0] & 1 : 0; en.lo = 0; en.hi = 1;
            stv.have = size > 1 ? data[1] & 1 : 0; stv.v = size > 2 ? data[2] : BF_NONE; stv.lo = 30; stv.hi = 80;
            if (!bf_check_zero(&en, &stv, 1, BF_NONE, wy, sizeof wy) && (!stv.have || stv.v > BF_ZERO_STOP_MAX_C)) abort();
            if (!bf_check_curve_zero(1, &en, stv.have ? 1 : 0, &stv, wy, sizeof wy) && en.v && (!stv.have || stv.v > BF_ZERO_STOP_MAX_C)) abort();
            free(set);
        }
        {   /* 3.0 profiles: the readers of the user's profile files, a search result, a Tux Burner profile, LACT's
               settings file (names only), the service's start-up profile record */
            bpf_profile p;
            char w[300], key[200], *fmt = malloc(8192);
            int k, nn;
            if (!fmt) abort();
            if (!bpf_parse(t, &p, w, sizeof w)) {
                if (!bpf_name_ok(p.name, w, sizeof w) || !bpf_count(&p)) abort();
                for (k = 0; k < BPV_N; k++) if (p.v[k] != BPF_NONE && (p.v[k] < -10000 || p.v[k] > 100000)) abort();
                if (bpf_format(&p, fmt, 8192) == 0) {   /* what is written is read back the same */
                    bpf_profile q;
                    if (bpf_parse(fmt, &q, w, sizeof w) || strcmp(q.name, p.name) || memcmp(q.v, p.v, sizeof q.v) || q.tier != p.tier || q.checked != p.checked ||
                        q.with_have != p.with_have || memcmp(q.with, p.with, sizeof q.with)) abort();   /* (and "checked with": 3.0 phase 8 triple check) */
                }
                if (!bpf_lact_fragment(&p, "srs-fuzz", "1002:7550-1EAE:8811-0000:03:00.0", NULL, "now", fmt, 8192)) {
                    /* SRS's own entry: the name in quotes, and SRS's reader of LACT's file finds exactly that name in it */
                    if (!strstr(fmt, "profiles:\n  'srs-fuzz':\n")) abort();
                    if (bpf_lact_has(fmt, "srs-fuzz", "1002:7550-1EAE:8811-0000:03:00.0", key, sizeof key, NULL) != 1 || bpf_lact_has(fmt, "srs-fuz", NULL, NULL, 0, NULL) != 0) abort();
                }
            }
            if (!bpf_from_result(t, NULL, &p, w, sizeof w)) {
                /* exactly one value, and only one a search of SRS suggests: an undervolt of 0 to -110 mV; a clock offset
                   above 0, above the suggested cap only when the record says the number was typed at the pause; a power
                   limit, which the card's own factory limit must still allow (never more power) */
                if (bpf_count(&p) != 1 || (p.checked && !p.checked_by[0])) abort();
                /* 3.0 phase 9: a memory clock only from a VRAM result, above the memory clock its search started from */
                if (p.v[BPV_MCLK] != BPF_NONE) {
                    const char *sm = strstr(t, "\"start_mclk_mhz\"");
                    if (!strstr(t, "\"vram\"") || !sm || p.v[BPV_MCLK] < 2 || p.v[BPV_MCLK] > 5000) abort();
                    if (!strstr(t, "\"best_mhz\"") || !strstr(t, "\"step\"")) abort();   /* (3.0 phase 9 triple check: one step below its best) */
                }
                if (p.v[BPV_VO] != BPF_NONE && (p.v[BPV_VO] > 0 || p.v[BPV_VO] < -110)) abort();
                if (p.v[BPV_SCLK] != BPF_NONE && (p.v[BPV_SCLK] < 1 || p.v[BPV_SCLK] > 5000 || (p.v[BPV_SCLK] > 500 && !strstr(t, "past_cap_confirmed")))) abort();
                if (p.v[BPV_POWER] != BPF_NONE) {
                    if (p.v[BPV_POWER] < 1 || !strstr(t, "factory_power_w") || !strstr(t, "start_power_w")) abort();
                    if (bpf_result_power_ok(&p, 304, w, sizeof w) && p.v[BPV_POWER] > 304) abort();
                    if (bpf_result_power_ok(&p, BPF_NONE, w, sizeof w)) abort();   /* a card SRS cannot read: never imported */
                }
            }
            if (!bpf_from_tux(t, &p, w, sizeof w)) {   /* never checked, never a power value, never a raised voltage; the model check answers */
                if (p.checked || p.v[BPV_POWER] != BPF_NONE || p.v[BPV_VO] == BPF_NONE || p.v[BPV_VO] > 0 || p.did > 0xffff || p.vid > 0xffff) abort();
                k = bpf_tux_model_ok(&p, 0x1002, 0x7550, w, sizeof w);
                if (k != 0 && k != 1) abort();
                if (k && p.did != 0x7550) abort();   /* never "the same model" for another device id */
            }
            bpf_tux_power(t);
            /* LACT's settings file: yes / no / cannot tell; Windows line ends are always "cannot tell" */
            nn = bpf_lact_has(t, "Game", "1002:7550-1EAE:8811-0000:03:00.0", key, sizeof key, NULL);
            if (nn < -1 || nn > 1 || strlen(key) >= sizeof key) abort();
            if (strchr(t, '\r') && nn != -1) abort();
            if (bpf_lact_has(t, NULL, NULL, NULL, 0, NULL) == 1) abort();   /* no name asked for: never "it has it" */
            bb_record_ok(t, w, sizeof w);
            {   /* (4.0 Task 7) the CPU CO session's record: a trusted one names its fields once each, in range */
                char cw[300] = "";
                int r2 = bcp_record_ok(t, cw, sizeof cw);
                if ((r2 != 0 && r2 != -1) || (r2 && !cw[0])) abort();
                {   /* chain D's lines (Task 7): the same text read with D's ext registered - a trusted record names only kinds this build can return
                       (Task 11: "lim" too, and only with the limits tier), CO first; nothing of D is kept for the next input */
                    unsigned kinds = 0xff;
                    char cw2[300] = "";
                    bcp_register_ext(&cpw_bcp_ext);
                    r2 = cpw_record_touched(t, &kinds, cw2, sizeof cw2);
                    bcp_register_ext(NULL);
                    if ((r2 != 0 && r2 != -1) || (r2 && !cw2[0]) || (r2 == 0 && ((kinds & ~(unsigned)(CPW_K_CO | CPW_K_LIM | CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX))))) abort();
                    if (r2 == -1 && kinds != 0) abort();
                    if (r2 == 0 && (kinds & CPW_K_LIM) && (!strstr(t, "lim_start = ") || !strstr(t, "lim_cur = "))) abort();   /* (Task 11) lim only with its tier */
                }
            }
            free(fmt);
        }
        free(t);
    }
    if (!root[0]) {
        bs_conf bc;
        make_root();
        memset(&bc, 0, sizeof bc);
        bc.root = root;   /* no state folder: nothing is kept on disk */
        bc.gates = fuzz_gates;
        bc.quiet_ms = 1;  /* else "restore": "start" waits the 15 s after the start of the process ("pending") and the return is never fuzzed */
        bs_configure(&bc);
        {   /* (4.0 Task 7) the CPU CO session on the same made-up root (no ryzen_smu driver there: never an SMU command) */
            bcp_conf cc;
            memset(&cc, 0, sizeof cc);
            cc.root = root;
            cc.gates = fuzz_cpu_gates;
            bcp_configure(&cc);
        }
    }
    if (!root[0] || root[0] != '/' || !strcmp(root, "/") || !strstr(root, "srs-burnerd-fuzz.")) abort();   /* never the real /sys */
    bs_forget_all();   /* every input starts with no tuning session and no reset events */
    bcp_forget_all();  /* ... and no CPU CO session */
    fuzz_cpu_agree = size > 2 && (data[2] & 1);
    rw_forget();
    put_file("sys/class/drm/card0/device/pp_od_clk_voltage", od0, sizeof od0 - 1);
    put_file("sys/class/drm/card0/device/hwmon/hwmon0/power1_cap", "374000000\n", 10);
    {   /* REQUEST \0 OVERDRIVE \0 UEVENT \0 HWMON: the card1 files, then the request answered on that made-up /sys */
        const char *part[4] = { "", "", "", "" };
        size_t plen[4] = { 0, 0, 0, 0 }, at = 0;
        int k;
        for (k = 0; k < 4 && at <= size; k++) {
            const uint8_t *z = memchr(data + at, 0, size - at);
            size_t l = z ? (size_t)(z - (data + at)) : size - at;
            part[k] = (const char *)data + at;
            plen[k] = l;
            at += l + 1;
            if (!z) break;
        }
        put_file("sys/class/drm/card1/device/pp_od_clk_voltage", part[1], plen[1]);
        put_file("sys/class/drm/card1/device/uevent", part[2], plen[2]);
        put_file("sys/class/drm/card1/device/hwmon/hwmon1/power1_cap", part[3], plen[3]);
        put_file("sys/class/drm/card1/device/hwmon/hwmon1/temp1_input", part[3], plen[3]);
        put_file("sys/class/drm/card1/device/hwmon/hwmon1/freq1_input", part[3], plen[3]);
        {
            bd_ctx ctx;
            memset(&ctx, 0, sizeof ctx);
            ctx.root = root;
            ctx.uid = 1000;
            ctx.gates = (data[0] & 1) || size < 2 ? fuzz_gates : NULL;   /* sometimes locked: the refusal path too */
            if (size > 1 && (data[1] & 3) == 3) {   /* sometimes another client's tuning session is open on card0 (the gate path) */
                static const char b[] = "{\"method\":\"tuning_session_begin\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                                        "\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\"}";
                bd_ctx c2 = ctx;
                c2.gates = fuzz_gates;
                c2.uid = 1001;
                bd_answer(&c2, b, sizeof b - 1, &o);
                bd_buf_free(&o);
            }
            if (plen[0] >= 32 && memmem(part[0], plen[0], "0123456789abcdef0123456789abcdef", 32)) {
                /* an input that names the placeholder session: its own session is opened first, and the placeholder becomes
                   its real name (so the paths of an open session - heartbeat, end, a change that names it, the return -
                   are fuzzed too) */
                static const char b[] = "{\"method\":\"tuning_session_begin\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\","
                                        "\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\"}";
                static const char ph[] = "0123456789abcdef0123456789abcdef";
                bd_ctx c2 = ctx;
                char *tok, *line = malloc(plen[0] + 1), *q;
                c2.gates = fuzz_gates;
                bd_answer(&c2, b, sizeof b - 1, &o);
                if (!line) abort();
                memcpy(line, part[0], plen[0]);
                line[plen[0]] = 0;
                if (o.b && (tok = strstr(o.b, "\"session\":\"")) && strlen(tok) > 11 + 32) {
                    tok += 11;   /* past "session":" (11 bytes): the name's first digit is the next byte */
                    sess_named++;
                    for (q = line; (q = memmem(q, plen[0] - (size_t)(q - line), ph, 32)); q += 32) memcpy(q, tok, 32);
                }
                bd_buf_free(&o);
                bd_answer(&ctx, line, plen[0], &o);
                if (o.b && !strncmp(o.b, "{\"ok\":true", 10)) sess_ok++;
                free(line);
            } else
            bd_answer(&ctx, part[0], plen[0], &o);
        }
    }
    if (!o.b || o.n < 8 || strncmp(o.b, "{\"ok\":", 6) || o.b[o.n - 1] != '\n') abort();
    for (i = 0; i + 1 < o.n; i++) if ((unsigned char)o.b[i] < 0x20 || (unsigned char)o.b[i] >= 0x7f) abort();
    bd_buf_free(&o);
    {   /* 3.0 (the expert pages, read only): their parsers on the input, and their readers on the made-up /sys with the
           input as card1's firmware version, IP version, profile list, clock list and gpu_metrics, a board sensor's label and
           reading, the debug folder's "name" file and srs-root's list. Every word they keep is short, printable and ends */
        char *t = malloc(size + 1), raw[24], ver[24], pci[16], fwn[64];
        be_vrm *v = malloc(sizeof *v);
        be_clk *k = malloc(sizeof *k);
        be_pwr *p = malloc(sizeof *p);
        int a = -1, b = -1, r, n, ip[3];
        FILE *dn;
        if (!t || !v || !k || !p) abort();
        memcpy(t, data, size);
        t[size] = 0;
        if (!be_fw_decode(t, raw, sizeof raw, ver, sizeof ver) && (strlen(raw) != 10 || strncmp(raw, "0x", 2) || strspn(ver, "0123456789.") != strlen(ver))) abort();
        r = be_debugfs_parse(t, "0000:03:00.0", &a, &b);
        if ((r != 0 && r != 1) || (a != 0 && a != 1) || (b != 0 && b != 1) || (!r && (a || b))) abort();
        {   /* 3.0 phase 12 triple check: the debug folder's names, an I2C bus in a path, the text cleaner, the firmware date */
            char drm[16], ad[48], *cl = strdup(t), fd[16];
            const unsigned char *q;
            int fr;
            if (!be_dri_folder(t, drm, sizeof drm, pci, sizeof pci) && !(drm[0] ? (!strncmp(drm, "card", 4) || !strncmp(drm, "renderD", 7)) : bc_pci_ok(pci))) abort();
            if (be_i2c_path(t, ad, sizeof ad) && strncmp(ad, "i2c-", 4)) abort();
            if (!cl) abort();
            be_clean_text(cl);
            for (q = (const unsigned char *)cl; *q; q++) if (*q < 0x20 || *q == 0x7f || (q[0] == 0xc2 && q[1] >= 0x80 && q[1] < 0xa0)) abort();
            free(cl);
            fr = be_fw_date((time_t)(size >= 4 ? (long long)(data[0] | data[1] << 8 | data[2] << 16) * (data[3] + 1) : 0), 1795737600, fd, sizeof fd);
            if (fr != BE_FW_BEFORE && fr != BE_FW_AFTER && fr != BE_FW_WINDOW && fr != BE_FW_NODATE) abort();
        }
        ip[0] = size ? data[0] % 120 - 10 : 14; ip[1] = size > 1 ? data[1] % 3 : 0; ip[2] = size > 2 ? data[2] % 12 : 3;
        be_fw_name(ip, size > 3 ? data[3] << 8 | (size > 4 ? data[4] : 0) : 0x7550, size > 5 ? data[5] : 0xc0, fwn, sizeof fwn);
        if (fwn[0] && (strncmp(fwn, "amdgpu/smu_", 11) || strstr(fwn, "..") || strchr(fwn + 7, '/'))) abort();
        (void)be_label_vrm(t);
        put_file("sys/class/drm/card1/device/fw_version/smc_fw_version", (const char *)data, size);
        put_file("sys/class/drm/card1/device/ip_discovery/die/0/MP1/0/major", (const char *)data, size);
        put_file("sys/class/drm/card1/device/ip_discovery/die/0/MP1/0/minor", "0\n", 2);
        put_file("sys/class/drm/card1/device/ip_discovery/die/0/MP1/0/revision", "3\n", 2);
        put_file("sys/class/drm/card1/device/pp_power_profile_mode", (const char *)data, size);
        put_file("sys/class/drm/card1/device/pp_dpm_sclk", (const char *)data, size);
        put_file("sys/class/drm/card1/device/gpu_metrics", (const char *)data, size);
        put_file("sys/class/hwmon/hwmon9/name", "fuzzchip\n", 9);
        put_file("sys/class/hwmon/hwmon9/temp1_label", size && data[0] & 1 ? "VRM\n" : (const char *)data, size && data[0] & 1 ? 4 : size);
        put_file("sys/class/hwmon/hwmon9/temp1_input", (const char *)data, size);
        put_file("sys/kernel/debug/dri/0/name", (const char *)data, size);   /* (never read since the phase 12 triple check) */
        put_file(".cache/srs/root/dri-debugfs.txt", (const char *)data, size);
        be_vrm_read(root, v);
        if (v->ncards < 0 || v->ncards > BE_MAXCARDS || v->nsens < 0 || v->nsens > BE_MAXSENS) abort();
        for (n = 0; n < v->ncards; n++) {
            const be_card *c = &v->c[n];
            const char *f[3] = { c->fw_raw, c->fw_ver, c->fw_name };
            int j;
            if (c->nbus < 0 || c->nbus > BE_MAXBUS || c->fw_after < -2 || c->fw_after > 2 || c->fact < BE_FACT_NONE || c->fact > BE_FACT_NOT_AMD) abort();
            for (j = 0; j < 3; j++) if (c->ip[j] < -1 || c->ip[j] > 99) abort();
            for (j = 0; j < 3; j++) { const char *q; for (q = f[j]; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q == 0x7f) abort(); }
            if (!be_fact_text(c)) abort();
        }
        for (n = 0; n < v->nsens; n++) { const char *q; for (q = v->s[n].label; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q == 0x7f) abort(); if (!be_label_vrm(v->s[n].label)) abort(); }
        if (v->nskip < 0 || v->nskip > BE_MAXSENS) abort();
        be_clk_read(root, root, k);
        if (k->ncards < 0 || k->ncards > BE_MAXCARDS || k->debugfs < -1 || k->debugfs > 1) abort();
        for (n = 0; n < k->ncards; n++) if (k->c[n].has_min < -1 || k->c[n].has_min > 1 || k->c[n].has_minmax < -1 || k->c[n].has_minmax > 1) abort();
        be_pwr_read(root, p);
        if (p->ncards < 0 || p->ncards > BE_MAXCARDS) abort();
        for (n = 0; n < p->ncards; n++) { const char *q; for (q = p->c[n].profile; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q == 0x7f) abort(); }
        if ((dn = fopen("/dev/null", "w"))) { be_vrm_json(dn, v, 1); be_clk_json(dn, k); be_pwr_json(dn, p); fclose(dn); }
        be_pwr_free(p);
        free(p); free(k); free(v); free(t);
    }
    if ((text = malloc(size + 1))) {
        memcpy(text, data, size);
        text[size] = 0;
        memset(&c, 0, sizeof c);
        bc_od_parse(&c, text);
        if (c.od < BC_OD_UNREADABLE || c.od > BC_OD_OLDER) abort();
        {   /* the same bytes as the limits file and as the settings file (both are read by the root service) */
            bp_limits L;
            unsigned uids[16];
            int agr = -1, k;
            if (!bp_limits_parse(text, &L, err, sizeof err)) {
                if (L.floor_mv > 0 || L.floor_mv < BP_LOWEST_FLOOR_MV || L.ceiling_mhz < 0 || L.ceiling_mhz > BP_HIGHEST_CEILING_MHZ ||
                    (L.allow_lact_override != 0 && L.allow_lact_override != 1) || L.suggested_cap_mhz > L.ceiling_mhz) abort();
            } else if (!err[0]) abort();
            memcpy(text, data, size);
            text[size] = 0;
            k = bd_parse_settings(text, uids, 16, &agr, "fuzz.conf", err, sizeof err);
            if (k > 16 || agr < 0 || (k < 0 && !err[0])) abort();
            {   /* (3.3, Task 6) and as the CPU file: a trusted result holds only values inside their ranges; an edit keeps the other lines */
                int ca = -1, cf = 0, cfs = -1;
                char out[8192];
                memcpy(text, data, size);
                text[size] = 0;
                if (!bd_parse_cpu_conf(text, &ca, &cf, &cfs, "fuzz-cpu.conf", err, sizeof err)) {
                    if (ca < 0 || ca > 1000000 || cf > 0 || cf < BP_CPU_FLOOR_LOWEST || (cfs != 0 && cfs != 1) || (!cfs && cf != BP_CPU_FLOOR_DEFAULT)) abort();
                } else if (!err[0]) abort();
                {   /* (chain D, Task 5) D's own parser of the four limit keys: a trusted result is in range and not below its floor; the text is not
                       changed; after A's parse (which cuts the buffer at the newlines) and bd_cpu_conf_unsplit it gives the same answer */
                    bd_cpu_lim l1, l2;
                    int k, r1, r2;
                    memcpy(text, data, size);
                    text[size] = 0;
                    r1 = bd_parse_cpu_conf_lim(text, &l1, "fuzz-cpu.conf", err, sizeof err);
                    if (memcmp(text, data, size) || text[size]) abort();
                    if (!r1) {
                        for (k = 0; k < CS_LIM_N; k++) {
                            if ((l1.lim_set[k] != 0 && l1.lim_set[k] != 1) || (l1.lim_set[k] && (l1.lim_max[k] < bd_lim_floor(k) || l1.lim_max[k] > (k == CS_LIM_TCTL ? BD_LIM_TCTL_PARSE_MAX : BD_LIM_PARSE_MAX))) ||
                                (!l1.lim_set[k] && l1.lim_max[k] != bd_lim_default(k))) abort();
                        }
                    } else if (!err[0]) abort();
                    if (!memchr(data, 0, size)) {
                        int ca2, cf2, cfs2;
                        r2 = bd_parse_cpu_conf(text, &ca2, &cf2, &cfs2, "fuzz-cpu.conf", err, sizeof err);
                        bd_cpu_conf_unsplit(text, size);
                        if (memcmp(text, data, size)) abort();   /* put back exactly, whatever A's parser did */
                        if (!r2) {
                            if (bd_parse_cpu_conf_lim(text, &l2, "fuzz-cpu.conf", err, sizeof err) != r1) abort();
                            if (!r1) for (k = 0; k < CS_LIM_N; k++) if (l1.lim_max[k] != l2.lim_max[k] || l1.lim_set[k] != l2.lim_set[k]) abort();
                        }
                    }
                }
                if (size < 3000) {
                    int en = bd_cpu_conf_edit((const char *)data, size, "cpu_co_floor", "-40", out, sizeof out);
                    if (en < -1 || en > (int)sizeof out) abort();
                    en = bd_cpu_conf_edit((const char *)data, size, "cpu_co_floor", NULL, out, sizeof out);
                    if (en < -1 || en > (int)size) abort();
                }
            }
        }
        free(text);
    }
    return 0;
}

#ifdef BD_FUZZ_REPLAY
static unsigned long long rnd = 0x5eed5eedULL;
static unsigned rnext(void) { rnd = rnd * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(rnd >> 33); }

int main(int argc, char **argv)
{
    /* (3.0 phase 10 triple check: 64 left the newest seeds out; 4.0 SYNC: 128 did again once A, C and D's seeds met - 166 -
       so the limit is 512 and a corpus larger than that is an error, never a silent cut) */
    enum { FZ_MAXSEEDS = 512 };
    static unsigned char seeds[FZ_MAXSEEDS][4096];
    size_t lens[FZ_MAXSEEDS];
    int ns = 0, i, mutate = 0, first = 1;
    long runs = 0;
    if (argc > 2 && !strcmp(argv[1], "--mutate")) { mutate = atoi(argv[2]); first = 3; }
    if (argc - first > FZ_MAXSEEDS) { fprintf(stderr, "fuzz replay: %d seed files, more than the %d it holds: raise FZ_MAXSEEDS\n", argc - first, FZ_MAXSEEDS); return 2; }
    for (i = first; i < argc && ns < FZ_MAXSEEDS; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
        lens[ns] = fread(seeds[ns], 1, sizeof seeds[ns], f);
        fclose(f);
        LLVMFuzzerTestOneInput(seeds[ns], lens[ns]);
        ns++;
        runs++;
    }
    if (!ns) { fprintf(stderr, "usage: burnerd-fuzz-replay [--mutate N] SEED-FILE...\n"); return 2; }
    for (i = 0; i < mutate; i++) {
        static unsigned char buf[8192];
        static const char *const tokens[] = { "\"", "\\", "\\u", "{", "}", "[", ",", ":", "true", "null", "-0.5e9", "\"wake\":", "\"pci\":", "\n", "\xff", "\\ud800",
                                              "-150", "1001", "\"override_lact\":true,", "\"past_suggested_cap\":true,", "\"above_factory_power\":true,", "0x1002", "-0",
                                              "\"session\":\"0123456789abcdef0123456789abcdef\",", "\"restore\":\"start\"", "\"since_boot_s\":", "WEDGED=",
                                              "\"accept_no_return\":true,", "\"accept_no_return\":false,",
                                              "SUBSYSTEM=drm", "/drm/card0", "@", "\0", "ACTION=remove", "/0000:03:00.0",
                                              "\"event\":\"step_result\",", "\"verdict\":\"pass\",", "\"tool\":\"srs gpu-burn\",", "\"result\":\"pass\",",
                                              "\"errors\":", "\"max\":{", "\"format\":\"srs-burner-run\",",
                                              "\"format\":\"srs-burner-profile\",", "\"format\":\"srs-burner-result\",", "\"amd\":{", "\"name\":\"x\",",
                                              "profiles:\n", "  ", "\nuid = 0\n", "applying = ", "state = on", "\"tier\":\"balanced\",",
                                              "\"core\":", "\"co\":", "\"co_floor\":", "\"ignore_smu_tool\":true,", "\"accept_current\":true,", "\"accept_current_limits\":true,", "\"accept_current_boost\":true,", "cpu_co_", "\nphase = writing\n", ":-50," };
        unsigned j = rnext() % (unsigned)ns;
        size_t n = lens[j], k, edits = 1 + rnext() % 6;
        memcpy(buf, seeds[j], n);
        for (k = 0; k < edits; k++) {
            unsigned op = rnext() % 4;
            size_t at = n ? rnext() % (n + 1) : 0;
            if (op == 0 && n) buf[at % n] = (unsigned char)rnext();                               /* change a byte */
            else if (op == 1 && n) { memmove(buf + at % n, buf + at % n + 1, n - at % n - 1); n--; } /* drop a byte */
            else if (op == 2) {                                                                    /* put a token in */
                const char *t = tokens[rnext() % (sizeof tokens / sizeof tokens[0])];
                size_t tl = strlen(t);
                if (n + tl < sizeof buf) { memmove(buf + at + tl, buf + at, n - at); memcpy(buf + at, t, tl); n += tl; }
            } else if (n && n * 2 < sizeof buf) { memcpy(buf + n, buf, n); n *= 2; }               /* double it */
        }
        LLVMFuzzerTestOneInput(buf, n);
        runs++;
    }
    if (sess_named && !sess_ok) { fprintf(stderr, "fuzz replay: %ld inputs named the open session, none was answered ok: its paths were not reached\n", sess_named); return 1; }
    printf("fuzz replay: %d seeds, %ld inputs (%ld named the open session, %ld answered ok), no failure\n", ns, runs, sess_named, sess_ok);
    return 0;
}
#endif
