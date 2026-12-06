/* cpu_pm.c - the SMU PM table map and reader (SRS 4.0 "see everything", chain C, task 2). See cpu_pm.h.
 *
 * Only the layout checked on real hardware is trusted: PM table version 0x540104 (Zen 4 desktop, Raphael), up to 8 cores,
 * whose per-core lists have 8 places. Positions (32-bit floats): 2 PPT limit (W), 3 PPT now (W), 11 hotspot (C), 70 / 74 / 78
 * FCLK / UCLK / MCLK (MHz), 271 VCORE (V, telemetry), 275 VID (V, requested), 301-308 core voltage, 309-316 core temperature,
 * 317-324 core effective clock (GHz). Checked on a 7800X3D against the Super-I/O Vcore, k10temp Tctl and cpufreq; indices as
 * listed by QTuxTimings / TuxTimings (facts only). The driver has no lock around the PM buffer, so every value is range-checked.
 * The ryzen_smu codename numbers are the driver's own list (enum smu_processor_codename in its smu.h, leogx9r / amkillam fork).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pm.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SRC "checked on a Ryzen 7 7800X3D (2.6.0); QTuxTimings / TuxTimings index list (facts)"
#define RSMU_REAL "/sys/kernel/ryzen_smu_drv"

static const cpm_field fields_540104[] = {
    { CPMF_PPT_LIMIT, "ppt_limit", "PPT limit",           "W",   2,   10, 1000, 1, SRC },
    { CPMF_PPT,       "ppt",       "Package power (PPT)", "W",   3,    0, 1000, 1, SRC },
    { CPMF_HOTSPOT,   "hotspot",   "Hotspot",             "C",  11,    1,  125, 1, SRC },
    { CPMF_FCLK,      "fclk",      "FCLK",                "MHz", 70, 400, 4000, 1, SRC },
    { CPMF_UCLK,      "uclk",      "UCLK",                "MHz", 74, 400, 4000, 1, SRC },
    { CPMF_MCLK,      "mclk",      "MCLK",                "MHz", 78, 400, 4500, 1, SRC },
    { CPMF_VCORE,     "vcore",     "VCORE (SMU telemetry)", "V", 271, 0.2, 1.7, 1, SRC },
    { CPMF_VID,       "vid",       "VID (voltage requested)", "V", 275, 0.2, 1.7, 1, SRC },
};
static const cpm_cfield cfields_540104[] = {
    { CPMC_VOLT,    "volt",    "Core voltage",         "V",   301, 0.2, 1.7, 1, SRC },
    { CPMC_TEMP,    "temp",    "Core temperature",     "C",   309,   1, 125, 1, SRC },
    { CPMC_CLK_EFF, "clk_eff", "Core effective clock", "GHz", 317,   0, 7.5, 1, SRC },   /* 0 = the core slept the whole interval (valid) */
};
#define NF ((int)(sizeof fields_540104 / sizeof fields_540104[0]))
#define NCF ((int)(sizeof cfields_540104 / sizeof cfields_540104[0]))

const cpm_field *cpm_fields(unsigned version, int *n)
{
    if (version != 0x540104u) { if (n) *n = 0; return NULL; }
    if (n) *n = NF;
    return fields_540104;
}

const cpm_cfield *cpm_cfields(unsigned version, int *n)
{
    if (version != 0x540104u) { if (n) *n = 0; return NULL; }
    if (n) *n = NCF;
    return cfields_540104;
}

static int in_range(double x, double lo, double hi) { return x >= lo && x <= hi; }

int cpm_decode(unsigned version, const float *t, int nfloat, int ncore, cpm_vals *out, char *why, size_t wn)
{
    int i, k, nf;
    const cpm_field *f = cpm_fields(version, &nf);
    const cpm_cfield *cf = cpm_cfields(version, &k);
    memset(out, 0, sizeof *out);
    if (!f || !cf) { snprintf(why, wn, "not known for PM table version 0x%06X (only 0x540104, Zen 4 desktop, is checked)", version); return -1; }
    if (ncore < 1 || ncore > CPM_MAXC) { snprintf(why, wn, "not known for %d cores with this table (its per-core lists have %d places)", ncore, CPM_MAXC); return -1; }
    if (nfloat < 325) { snprintf(why, wn, "pm_table too short"); return -1; }
    out->version = version;
    for (i = 0; i < nf; i++) {
        if (f[i].id == CPMF_FCLK || f[i].id == CPMF_UCLK || f[i].id == CPMF_MCLK) continue;   /* the fabric group has its own gate */
        out->v[f[i].id] = t[f[i].index];
        out->have[f[i].id] = in_range(t[f[i].index], f[i].lo, f[i].hi) ? CPM_OK : CPM_OUT_OF_RANGE;
    }
    out->ncore = ncore;
    for (k = 0; k < NCF; k++)
        for (i = 0; i < ncore; i++) {
            double x = t[cf[k].index0 + i];
            out->c[cf[k].id][i] = x;
            out->chave[cf[k].id][i] = in_range(x, cf[k].lo, cf[k].hi) ? CPM_OK : CPM_OUT_OF_RANGE;
        }
    if (out->have[CPMF_VCORE] != CPM_OK && out->have[CPMF_PPT] != CPM_OK && out->have[CPMF_HOTSPOT] != CPM_OK) {
        snprintf(why, wn, "PM table values out of range (layout differs)");
        return -1;
    }
    return 0;
}

int cpm_decode_fabric(unsigned version, int codename, const float *t, int nfloat, cpm_vals *out, char *why, size_t wn)
{
    static const int ids[3] = { CPMF_FCLK, CPMF_UCLK, CPMF_MCLK };
    int i, j, nf, ok = 1;
    const cpm_field *f = fields_540104;
    char cn[32], nm[128];
    nf = NF;
    if (!((version & 0xFFFF00u) == 0x540100u || (!version && codename == 20))) {
        if (codename < 0) snprintf(cn, sizeof cn, "-"); else snprintf(cn, sizeof cn, "%d", codename);
        cpm_codename_text(cn, nm, sizeof nm);
        snprintf(why, wn, "PM table layout not known (codename %s, version 0x%06X)", nm, version);
        return -1;
    }
    if (nfloat < 79) { snprintf(why, wn, "pm_table too short"); return -1; }
    for (i = 0; i < 3; i++)
        for (j = 0; j < nf; j++)
            if (f[j].id == ids[i]) {
                out->v[ids[i]] = t[f[j].index];
                out->have[ids[i]] = in_range(t[f[j].index], f[j].lo, f[j].hi) ? CPM_OK : CPM_OUT_OF_RANGE;
                if (out->have[ids[i]] != CPM_OK) ok = 0;
            }
    /* UCLK and MCLK are coupled: 1:1 or 1:2 */
    if (ok && !(fabs(out->v[CPMF_UCLK] - out->v[CPMF_MCLK]) < 5 || fabs(out->v[CPMF_UCLK] * 2 - out->v[CPMF_MCLK]) < 5)) {
        out->have[CPMF_UCLK] = out->have[CPMF_MCLK] = CPM_OUT_OF_RANGE;
        ok = 0;
    }
    if (!ok) { snprintf(why, wn, "PM table values out of range (layout differs)"); return -1; }
    out->version = version;
    return 0;
}

void cpm_codename_text(const char *num, char *out, size_t sz)
{
    static const char *const names[] = {
        NULL, "Colfax: Threadripper 1000/2000, Zen / Zen+", "Renoir: Ryzen 4000 APU, Zen 2", "Picasso: Ryzen 3000 APU, Zen+",
        "Matisse: Ryzen 3000, Zen 2", "Threadripper", "Castle Peak: Threadripper 3000, Zen 2", "Raven Ridge: Ryzen 2000 APU, Zen",
        "Raven Ridge 2: Zen", "Summit Ridge: Ryzen 1000, Zen", "Pinnacle Ridge: Ryzen 2000, Zen+", "Rembrandt: Ryzen 6000 mobile, Zen 3+",
        "Vermeer: Ryzen 5000, Zen 3", "Van Gogh: Steam Deck APU, Zen 2", "Cezanne: Ryzen 5000 APU, Zen 3", "Milan: EPYC 7003, Zen 3",
        "Dali: Zen", "Lucienne: Ryzen 5000 mobile, Zen 2", "Naples: EPYC 7001, Zen", "Chagall: Threadripper PRO 5000, Zen 3",
        "Raphael: Ryzen 7000, Zen 4", "Phoenix: Ryzen 7040 / 8000G, Zen 4", "Strix Point: Ryzen AI 300, Zen 5",
        "Granite Ridge: Ryzen 9000, Zen 5", "Hawk Point: Ryzen 8040, Zen 4", "Storm Peak: Threadripper 7000, Zen 4",
        "Strix Halo: Ryzen AI Max, Zen 5" };
    char *e;
    long n = strtol(num, &e, 10);
    if (*num && (*e == 0 || *e == '\n') && n > 0 && n < (long)(sizeof names / sizeof names[0]) && names[n])
        snprintf(out, sz, "%ld (%s)", n, names[n]);
    else snprintf(out, sz, "%s", *num ? num : "-");
}

/* up to cap bytes of one file with open / read (never fopen); returns the byte count, or -1 with errno */
static ssize_t slurp(const char *p, void *buf, size_t cap)
{
    size_t got = 0;
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    while (got < cap) {
        ssize_t r = read(fd, (char *)buf + got, cap - got);
        if (r < 0) { if (errno == EINTR) continue; { int e = errno; close(fd); errno = e; } return -1; }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);
    return (ssize_t)got;
}

int cpm_read_dir(const char *dir, unsigned *ver, int *codename, float *t, int max, int *n, int *eacces, char *why, size_t wn)
{
    char p[400], cn[32] = "";
    unsigned char raw[4];
    ssize_t got, tbytes;
    char *nl;
    if (eacces) *eacces = 0;
    *ver = 0; *codename = -1; *n = 0;
    snprintf(p, sizeof p, "%s/pm_table", dir);
    tbytes = slurp(p, t, (size_t)max * sizeof(float));
    if (tbytes < 0) {
        if (errno == ENOENT || errno == ENOTDIR) snprintf(why, wn, "needs the ryzen_smu driver (%s)", dir);
        else { snprintf(why, wn, "pm_table not readable"); if (eacces && (errno == EACCES || errno == EPERM)) *eacces = 1; }
        return -1;
    }
    snprintf(p, sizeof p, "%s/pm_table_version", dir);
    if (slurp(p, raw, 4) == 4) memcpy(ver, raw, 4);
    snprintf(p, sizeof p, "%s/codename", dir);
    got = slurp(p, cn, sizeof cn - 1);
    if (got > 0) {
        cn[got] = 0;
        if ((nl = strchr(cn, '\n'))) *nl = 0;
        if (cn[0]) *codename = atoi(cn);
    }
    *n = (int)((size_t)tbytes / sizeof(float));
    return 0;
}

const char *cpm_report_dir(char *why, size_t wn)
{
    const char *d = getenv("SRS_RSMU_DIR"), *t = getenv("SRS_TESTING");
    if (d && *d) return d;
    if ((t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
        getenv("SRS_BURNERD_SOCKET")) {
        snprintf(why, wn, "test mode: the real CPU is never read");
        return NULL;
    }
    return RSMU_REAL;
}
