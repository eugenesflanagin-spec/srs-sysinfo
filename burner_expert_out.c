/* burner_expert_out.c - SRS Burner's expert pages drawn as SRS text (sec.h srs_out): the same words in the window's pages
 * (gpu_tune_expert_gui.c) and on the command line ("burner vrm", "burner expert clock-limits / power-details"). Read
 * only: it only formats what burner_expert.c read. The VRM page's large warning is NOT drawn here: the window shows it
 * in its own dialog before the page, and the command line prints it before this text (be_warn_print).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_expert.h"
#include "sec.h"

#include <stdio.h>
#include <string.h>

/* a paragraph: the window's view wraps it itself; on the command line it is wrapped at about 100 columns */
static void para(srs_out *o, int color, int bold, const char *lead, const char *text)
{
    char b[3000];
    const char *s;
    int col = 0;
    snprintf(b, sizeof b, "%s%s%s", lead ? lead : "", lead && *lead ? " " : "", text);
    if (o->gui) {
        if (lead && *lead) { so_b(o, color, lead); so_t(o, color, " "); so_t(o, color, text); }
        else if (bold) so_b(o, color, text);
        else so_t(o, color, text);
        so_par(o);
        so_par(o);   /* a blank line after every paragraph */
        return;
    }
    for (s = b; *s; ) {
        size_t w = strcspn(s, " ");
        char word[600];
        if (col && col + 1 + (int)w > 100) { so_par(o); col = 0; }
        if (col) { so_t(o, color, " "); col++; }
        snprintf(word, sizeof word, "%.*s", (int)(w < sizeof word ? w : sizeof word - 1), s);
        if (bold) so_b(o, color, word); else so_t(o, color, word);
        col += (int)w;
        s += w;
        while (*s == ' ') s++;
    }
    so_par(o);
    so_par(o);   /* a blank line after every paragraph */
}

static const int tabs[] = { 230, 900 };

/* ------------------------------------------------------------------ Power stages (VRM) */
void be_vrm_render(srs_out *o, const be_vrm *v)
{
    char b[2400];
    int i, k;
    so_tabs(o, tabs, 2);
    so_head(o, "Power stages (VRM) - detection only");
    para(o, C_GREEN, 1, NULL, "This page only reads. It sends no I2C or SMBus traffic, opens no I2C device, loads no kernel module "
                              "and changes nothing: nothing on this page writes anywhere.");
    if (!v->ncards) { so_kv(o, "Graphics cards", C_GRAY, "none found (nothing under /sys/class/drm with a PCI device)"); so_par(o); }
    for (i = 0; i < v->ncards; i++) {
        const be_card *c = &v->c[i];
        snprintf(b, sizeof b, "Graphics card %s - PCI %s", c->card, c->pci[0] ? c->pci : "?");
        so_b(o, C_PURPLE, b);
        so_par(o);
        if (c->family) snprintf(b, sizeof b, "%s, ids %04x:%04x rev %02x", c->family, c->vendor, c->device, c->revision);
        else snprintf(b, sizeof b, "%s graphics card, ids %04x:%04x rev %02x (driver %s)", !strcmp(c->vendor_s, "amd") ? "AMD" :
                      !strcmp(c->vendor_s, "nvidia") ? "NVIDIA" : !strcmp(c->vendor_s, "intel") ? "Intel" : "A", c->vendor, c->device,
                      c->revision, c->driver[0] ? c->driver : "none");
        so_kv(o, "Card", C_VALUE, b);
        if (c->asleep) so_kv(o, "Asleep", C_GRAY, "the card is powered down to save energy: nothing more of it is read (that could wake it)");
        if (!strcmp(c->vendor_s, "amd") && !c->asleep) {
            if (c->ip[0] >= 0) snprintf(b, sizeof b, "%d.%d.%d (the power-management firmware block, as the driver lists it)", c->ip[0], c->ip[1], c->ip[2]);
            else snprintf(b, sizeof b, "not shown by the driver");
            so_kv(o, "Firmware block (SMU)", C_VALUE, b);
            if (c->fw_ver[0]) snprintf(b, sizeof b, "%s (%s)", c->fw_ver, c->fw_raw); else snprintf(b, sizeof b, "not shown by the driver");
            so_kv(o, "Running firmware", C_VALUE, b);
            if (!c->fw_name[0]) snprintf(b, sizeof b, "not known (the firmware block's version is not shown)");
            else if (c->fw_file[0] && c->fw_after == BE_FW_NODATE)
                snprintf(b, sizeof b, "%s - found at %s, dated %s (a date no such file can have: no usable date)", c->fw_name, c->fw_file, c->fw_date);
            else if (c->fw_file[0]) snprintf(b, sizeof b, "%s - found at %s, dated %s", c->fw_name, c->fw_file, c->fw_date);
            else snprintf(b, sizeof b, "%s - not found under /lib/firmware", c->fw_name);
            so_kv(o, "Firmware file", C_VALUE, b);
            if (c->vr_c[0] >= 0 || c->vr_c[1] >= 0 || c->vr_c[2] >= 0) {
                static const char *const nm[3] = { "graphics", "SoC", "memory" };
                size_t l = 0;
                b[0] = 0;
                for (k = 0; k < 3; k++)
                    if (c->vr_c[k] >= 0) l += (size_t)snprintf(b + l, sizeof b - l, "%s%s %d C", l ? ", " : "", nm[k], c->vr_c[k]);
                so_kv(o, "Regulator temperatures", C_VALUE, b);
            } else so_kv(o, "Regulator temperatures", C_GRAY, c->asleep ? "not read (asleep)" : "not reported by the firmware");
            if (c->nbus) {
                size_t l = 0;
                b[0] = 0;
                for (k = 0; k < c->nbus; k++) l += (size_t)snprintf(b + l, sizeof b - l, "%s%s (%s)", k ? ", " : "", c->bus[k], c->bus_dev[k]);
                snprintf(b + l, sizeof b - l, " - the driver lists them; SRS never opens them");
                so_kv(o, "Firmware I2C buses", C_VALUE, b);
            } else so_kv(o, "Firmware I2C buses", C_GRAY, "none listed by the driver");
        }
        so_kv(o, "Regulator controller", C_GRAY, "not known to SRS (finding out would mean asking the chip, which SRS never does)");
        if (c->fact == BE_FACT_RDNA4) {
            /* 3.0 phase 12 triple check: the verdict claims no more than its sources - the threshold is the day the change
               was put back (2025-12-01), a date in between or one no such file can have gives no before / after, 14.0.2
               has its own words (its update was not separately confirmed), and the running firmware's version is named
               but cannot decide it (SRS knows no checked version number for the change) */
            static const char caveat[] = " A file's date is when it was packaged or copied, not how old the firmware inside it is, "
                                         "and the copy the kernel loaded at start-up may be another one (for example from the "
                                         "initramfs). SRS cannot confirm it without asking the chip, which it never does.";
            char run[240], what[300];
            int is2 = c->ip[2] == 2;
            if (c->fw_ver[0]) snprintf(run, sizeof run, " The running firmware is %s; SRS knows no checked version number for the change, "
                                                         "so that number cannot settle it.", c->fw_ver);
            else run[0] = 0;
            if (is2) snprintf(what, sizeof what, "For this firmware block (14.0.2) linux-firmware updated the file in the same batch as the RX "
                                                 "9070 series' change of November 2025 (put back on 2025-12-01), but that it closes the path to "
                                                 "the regulator chips was not separately confirmed.");
            else snprintf(what, sizeof what, "On RX 9070 series cards (firmware block 14.0.3), linux-firmware's change of November 2025 (put "
                                             "back on 2025-12-01) is reported to close the path to the regulator chips.");
            if (c->fw_after == BE_FW_AFTER)
                snprintf(b, sizeof b, "%s Your firmware file is dated %s, after that, which suggests that the firmware on this system has "
                                      "the %s too%s%s%s", what, c->fw_date, is2 ? "update" : "change",
                         is2 ? "; whether it closes the path on this card is not confirmed." : ": then no program can reach the regulator "
                                                                                                "chips through this card's driver.", run, caveat);
            else if (c->fw_after == BE_FW_BEFORE)
                snprintf(b, sizeof b, "%s Your firmware file is dated %s, before it. SRS does not test whether the path is open - that would "
                                      "mean talking to the chips - and it never does.%s%s", what, c->fw_date, run, caveat);
            else if (c->fw_after == BE_FW_WINDOW)
                snprintf(b, sizeof b, "%s Your firmware file is dated %s, between the change (2025-11-19) and the day it was put back after "
                                      "being undone (2025-12-01), so its date does not tell whether it has the change. SRS does not test "
                                      "it - that would mean talking to the chips - and it never does.%s%s", what, c->fw_date, run, caveat);
            else if (c->fw_after == BE_FW_NODATE)
                snprintf(b, sizeof b, "%s Your firmware file's date (%s) is one no such file can have (before 2025, or later than today), so "
                                      "SRS cannot tell from it whether this system has the %s.%s SRS cannot confirm it without asking the "
                                      "chip, which it never does.", what, c->fw_date, is2 ? "update" : "change", run);
            else
                snprintf(b, sizeof b, "%s SRS could not find the firmware file to date it, so it cannot say whether this system's firmware "
                                      "has the %s.%s SRS cannot confirm which firmware runs without asking the chip, which it never does.",
                         what, is2 ? "update" : "change", run);
            para(o, C_ORANGE, 0, "In plain words:", b);
        }
        para(o, C_GRAY, 0, "What is known:", be_fact_text(c));
    }
    so_b(o, C_PURPLE, "Motherboard");
    so_par(o);
    if (v->board_vendor[0] || v->board_name[0]) snprintf(b, sizeof b, "%s %s", v->board_vendor, v->board_name);
    else snprintf(b, sizeof b, "not shown (no DMI board data)");
    so_kv(o, "Board", C_VALUE, b);
    for (i = k = 0; i < v->nsens; i++) if (!v->s[i].elsewhere) k++;   /* the board's own (RTM review L45: not another device's) */
    if (!k) so_kv(o, "VRM sensors", C_GRAY, v->nsens ? "none of the motherboard's sensors is labelled VRM (on many boards they need an extra driver, "
                                                      "such as asus-ec-sensors on many ASUS boards); another device's are below" :
                                           "none of this PC's sensors is labelled VRM (on many boards they need an extra "
                                           "driver, such as asus-ec-sensors on many ASUS boards)");
    if (v->nskip) {   /* on an I2C bus or on a graphics card: nothing of them was read */
        size_t l = 0;
        b[0] = 0;
        for (i = 0; i < v->nskip && l < sizeof b - 120; i++) {
            const be_skip *k2 = &v->skip[i];
            l += (size_t)snprintf(b + l, sizeof b - l, "%s%s (%s, %s%s)", i ? ", " : "", k2->driver[0] ? k2->driver : "a chip", k2->hwmon,
                                  k2->why == 1 ? "on an I2C bus" : k2->why == 3 ? "on USB - not read (detection only)" : "on a graphics card",
                                  k2->adapter[0] ? (k2->why == 1 ? ": " : "") : "");
            if (k2->why == 1 && k2->adapter[0] && l < sizeof b) { l--; l += (size_t)snprintf(b + l, sizeof b - l, "%s)", k2->adapter); }
        }
        if (l < sizeof b)
            snprintf(b + l, sizeof b - l, " - this page reads nothing of %s: reading %s sensors would make %s talk over the bus %s on",
                     v->nskip > 1 ? "them" : "it", v->nskip > 1 ? "their" : "its", v->nskip > 1 ? "their drivers" : "its driver", v->nskip > 1 ? "they are" : "it is");
        so_kv(o, "Not read", C_GRAY, b);
    }
    for (i = 0; i < v->nsens; i++) {
        const be_sensor *s = &v->s[i];
        if (s->elsewhere && (!i || !v->s[i - 1].elsewhere))   /* (sorted: the board's first) */
            para(o, C_GRAY, 0, "Not the motherboard's:", "the driver of another device - one on USB, or a power supply's - also labels a "
                                                          "sensor VRM. That is the device's own regulator (in a power supply, its own "
                                                          "power stage), not the motherboard's VRM: do not judge the board's power stages by it.");
        snprintf(b, sizeof b, !strcmp(s->unit, "RPM") ? "%.0f %s (%s%s, read only)" : !strcmp(s->unit, "C") ? "%.1f %s (%s%s, read only)" :
                 "%.3f %s (%s%s, read only)", s->value, s->unit, s->chip, s->elsewhere ? ", another device" : "");
        {
            char k2[80];
            snprintf(k2, sizeof k2, "VRM sensor: %s", s->label);
            so_kv(o, k2, C_VALUE, b);
        }
    }
    so_kv(o, "Regulator controller", C_GRAY, "not known to SRS: it has no list of which controller a motherboard uses, and it never "
                                             "asks the chip");
    so_par(o);
    so_b(o, C_PURPLE, "The method other tools use, and why SRS does not offer it");
    so_par(o);
    para(o, C_DEF, 0, NULL, "The regulator controller is told to report less current than really flows. The GPU's firmware then "
                            "believes the card draws less power than it does, so the card can draw more before its power and current "
                            "limits step in. Thermal protection still works - the card still slows down when it gets too hot - but the "
                            "power and current limits no longer protect the card, its power cables and connectors, or the power "
                            "supply.");
    if (v->rdna4)   /* only with a card the RDNA 4 facts are about, and only as reported */
        para(o, C_DEF, 0, NULL, "SRS does not offer this. The risk of permanent damage is high, a mistake cannot always be undone, and on "
                                "RX 9070 series cards firmware from late 2025 on is reported to have closed the path. SRS contains no code "
                                "that writes to a regulator, and keeps no regulator settings anywhere.");
    else
        para(o, C_DEF, 0, NULL, "SRS does not offer this. The risk of permanent damage is high, and a mistake cannot always be undone. SRS "
                                "contains no code that writes to a regulator, and keeps no regulator settings anywhere.");
}

/* ------------------------------------------------------------------ Exact clock floor / ceiling */
void be_clk_render(srs_out *o, const be_clk *k)
{
    char b[800];
    int i, amd = 0, unknown = 0;
    so_tabs(o, tabs, 2);
    so_head(o, "Exact clock floor / ceiling - needs a patched kernel");
    para(o, C_DEF, 0, "In plain words:", "the stock amdgpu driver lets SRS move the core clock offset, but it offers no exact "
                                         "lowest and highest core clock in MHz. A kernel patch by fpsflow (debugfs.patch) adds two "
                                         "such controls, as files only root can use in the kernel's debug folder: "
                                         "amdgpu_soft_min_sclk and amdgpu_soft_min_max_sclk.");
    para(o, C_DEF, 0, NULL, "SRS does not ship kernel patches. This page only checks whether those two files are there and says so; it "
                            "never reads them or writes them. Writing them is a decision for a later version.");
    para(o, C_ORANGE, 0, "Good to know:", "as fpsflow's patch reads, the same patch also raises the driver's own highest clock level "
                                          "to 160 % of the card's game clock for everything - not just for the two new files.");
    so_kv(o, "Kernel", C_VALUE, k->kernel[0] ? k->kernel : "not shown");
    so_kv(o, "Debug folder", k->debugfs == 1 ? C_VALUE : C_GRAY, k->debugfs == 1 ? "readable now (SRS looked itself)" :
          k->debugfs == 0 ? "only root can open it (normal on most systems)" : "not there (debugfs is not mounted)");
    if (k->rootdata) {
        snprintf(b, sizeof b, "there (from the last Run as root%s%s)%s", k->rootdata_date[0] ? ": " : "", k->rootdata_date,
                 k->rootdata_old ? " - from before this start of the PC: a kernel installed since then may differ" : "");
        so_kv(o, "List from Run as root", k->rootdata_old ? C_ORANGE : C_VALUE, b);
    } else so_kv(o, "List from Run as root", C_GRAY, "not there yet");
    for (i = 0; i < k->ncards; i++) {
        const be_clk_card *c = &k->c[i];
        char key[64];
        snprintf(key, sizeof key, "%s (PCI %s)", c->card, c->pci[0] ? c->pci : "?");
        if (!c->amd) { so_kv(o, key, C_GRAY, "not an AMD card: the patch is for the amdgpu driver"); continue; }
        amd++;
        if (c->look == BE_LOOK_NONE) { so_kv(o, key, C_GRAY, "not known (only root can look)"); unknown++; }
        else {
            const char *how = c->look == BE_LOOK_DIRECT ? "looked now" : "from the last Run as root";
            if (c->has_min == 1 || c->has_minmax == 1)
                snprintf(b, sizeof b, "patched kernel: %s%s%s %s there (%s)",
                         c->has_min == 1 ? "amdgpu_soft_min_sclk" : "", c->has_min == 1 && c->has_minmax == 1 ? " and " : "",
                         c->has_minmax == 1 ? "amdgpu_soft_min_max_sclk" : "", c->has_min == 1 && c->has_minmax == 1 ? "are" : "is", how);
            else snprintf(b, sizeof b, "not patched: neither file is there (%s)", how);
            so_kv(o, key, c->has_min == 1 || c->has_minmax == 1 ? C_ORANGE : C_VALUE, b);
        }
    }
    if (!k->ncards) so_kv(o, "Graphics cards", C_GRAY, "none found");
    else if (!amd) so_kv(o, "Graphics cards", C_GRAY, "no AMD card: nothing to look for");
    so_par(o);
    if (unknown) para(o, C_DEF, 0, "Not known?", "the kernel's debug folder can be read only by root. Run as root (in the menu, one "
                                               "password) lets SRS look once. For this page it only notes whether these two files are "
                                               "there; it never opens them. This page never asks for root itself.");
    so_note(o, "The two names are those of fpsflow's debugfs.patch (gitlab.com/fpsflow/power_limit_removal, commit 508533d, as "
               "read in November 2026); they were not checked against a running patched kernel.");
}

/* ------------------------------------------------------------------ Driver power details */
static void w(char *b, size_t n, double v) { if (v < 0) snprintf(b, n, "-"); else snprintf(b, n, "%.0f W", v); }

void be_pwr_render(srs_out *o, const be_pwr *p)
{
    char b[1200], x[5][32];
    int i, k;
    so_tabs(o, tabs, 2);
    so_head(o, "Driver power details - read only");
    para(o, C_DEF, 0, "In plain words:", "what the driver and the card's firmware say about power right now: which limit holds the "
                                         "card back, the power limits, the temperatures and their limits, and every value of the "
                                         "firmware's readings (gpu_metrics). Nothing is changed here, and a card that is asleep is "
                                         "not woken up to be read.");
    if (!p->ncards) so_kv(o, "Graphics cards", C_GRAY, "none found");
    for (i = 0; i < p->ncards; i++) {
        const be_pwr_card *c = &p->c[i];
        snprintf(b, sizeof b, "Graphics card %s - PCI %s", c->card, c->pci[0] ? c->pci : "?");
        so_b(o, C_PURPLE, b);
        so_par(o);
        if (!c->amd) { so_kv(o, "Details", C_GRAY, "shown for AMD cards in this version"); so_par(o); continue; }
        if (c->asleep) { so_kv(o, "Asleep", C_GRAY, "the card is powered down to save energy: not read, so it stays asleep"); so_par(o); continue; }
        snprintf(b, sizeof b, "%s%s%s%s", c->limited, c->reasons[0] ? " (the firmware's names: " : "", c->reasons, c->reasons[0] ? ")" : "");
        so_kv(o, "Limited by now", C_ORANGE, b);
        if (c->throttle >= 0 || c->indep_throttle >= 0) {
            snprintf(x[0], sizeof x[0], "0x%llx", (unsigned long long)(c->throttle < 0 ? 0 : c->throttle));
            snprintf(x[1], sizeof x[1], "0x%llx", (unsigned long long)(c->indep_throttle < 0 ? 0 : c->indep_throttle));
            snprintf(b, sizeof b, "throttle_status %s, indep_throttle_status %s", c->throttle < 0 ? "-" : x[0], c->indep_throttle < 0 ? "-" : x[1]);
            so_kv(o, "Firmware limiter bits", C_VALUE, b);
        }
        for (k = 0; k < 2; k++) {
            char key[64];
            if (c->p_cap[k] < 0 && c->p_now[k] < 0) continue;
            w(x[0], sizeof x[0], c->p_cap[k]); w(x[1], sizeof x[1], c->p_def[k]); w(x[2], sizeof x[2], c->p_min[k]);
            w(x[3], sizeof x[3], c->p_max[k]); w(x[4], sizeof x[4], c->p_now[k]);
            snprintf(key, sizeof key, "Power %s", c->p_label[k][0] ? c->p_label[k] : k ? "2" : "1");
            snprintf(b, sizeof b, "draws %s now; limit %s (factory %s; the driver allows %s .. %s)", x[4], x[0], x[1], x[2], x[3]);
            so_kv(o, key, C_VALUE, b);
        }
        for (k = 0; k < c->ntemp; k++) {
            char key[64];
            size_t l = (size_t)snprintf(b, sizeof b, "%.0f C now", c->t_now[k]);
            if (c->t_crit[k] >= 0) l += (size_t)snprintf(b + l, sizeof b - l, "; critical mark %.0f C", c->t_crit[k]);
            if (c->t_emerg[k] >= 0) snprintf(b + l, sizeof b - l, "; emergency mark %.0f C", c->t_emerg[k]);
            snprintf(key, sizeof key, "Temperature %s", c->t_label[k]);
            so_kv(o, key, C_VALUE, b);
        }
        so_kv(o, "Performance level", C_VALUE, c->perf_level[0] ? c->perf_level : "not shown");
        so_kv(o, "Power profile", C_VALUE, c->profile[0] ? c->profile : "not shown");
        so_kv(o, "Core clock level now", C_VALUE, c->sclk[0] ? c->sclk : "not shown");
        so_kv(o, "Memory clock level now", C_VALUE, c->mclk[0] ? c->mclk : "not shown");
        if (c->metrics && c->metrics[0]) {
            so_kv(o, "Firmware readings", C_VALUE, "gpu_metrics, every field the driver gives:");
            so_lines(o, C_GRAY, c->metrics);
        } else so_kv(o, "Firmware readings", C_GRAY, "not given by the driver (no gpu_metrics, or a layout SRS does not know)");
        so_par(o);
    }
}
