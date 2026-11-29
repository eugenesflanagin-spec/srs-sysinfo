/* burner_expert.h - SRS Burner's expert pages (SRS 3.0, design 4.9), READ ONLY: "Power stages (VRM)", "Exact clock floor /
 * ceiling" (a patched kernel) and "Driver power details". Shared by the window (gpu_tune_expert_gui.c), the command line
 * ("sysreport-search burner vrm", "burner expert ...") and the tests; the text pages are drawn by burner_expert_out.c.
 *
 * WHAT THIS FILE NEVER DOES (the owner's rule for the VRM page, design question 17 and 7.t item 2; it holds for all three):
 *   - it never opens /dev/i2c-* or any other device file, never sends I2C or SMBus traffic (not even an identity check:
 *     on these regulator chips an identity check already writes a page register), never loads a kernel module, never
 *     starts a program (no modprobe, no srs-root, no pkexec) and never writes a file;
 *   - it never wakes a graphics card the kernel has put to sleep (of a sleeping card only its ids are read);
 *   - it asks nothing of SRS's GPU service (srs-burnerd) and has no write code of any kind. There is no VRM store.
 * It reads only: the kernel's files under /sys (drm, hwmon, DMI, PCI ids, the amdgpu IP list and firmware versions, the
 * NAMES of the I2C adapters the driver made - a sysfs text, the adapters themselves are never opened), the firmware files'
 * dates under /lib/firmware (stat only, never read), /proc/sys/kernel/osrelease, /proc/stat (when this start of the PC
 * was), the folder names in the kernel's debug folder (/sys/kernel/debug, root only; the two patch files stat only,
 * nothing inside a folder is opened) and the list srs-root left in the user's cache (~/.cache/srs/root/dri-debugfs.txt and
 * collected.txt, written by an earlier Run as root; plain files only, never through a link; this file never starts
 * srs-root). A hwmon chip on an I2C bus (its folder lies under an i2c-N adapter) or on a graphics card is NOT read at all:
 * reading its sensors would make its driver talk over the bus; only its folder names and its driver's name are noted.
 * A card's sleep state is asked again just before its sensor readings.
 *
 * Tests: with SRS_TESTING=1, SRS_TEST_SYSFS_ROOT names a folder that stands for "/" (be_root); without SRS_TESTING=1 it
 * is ignored. tests/burner-expert-test.sh traces every program with strace to prove no /dev/i2c* is ever opened and no
 * module load or program start is ever tried.
 *
 * The facts in the fact table (be_card.fact, the texts in burner_expert.c) are public facts with their sources named:
 * linux-firmware's history of amdgpu/smu_14_0_2.bin and smu_14_0_3.bin, the amdgpu driver's bug tracker, and fpsflow's
 * public notes and patches (gitlab.com/fpsflow/power_limit_removal, GPL-3.0; facts only, no text or code of it is used).
 * Nothing is taken from any closed Windows tool.
 *
 * No GTK, no GLib.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_EXPERT_H
#define BURNER_EXPERT_H

#include <stddef.h>
#include <stdio.h>
#include <time.h>

/* ------------------------------------------------------------------ the VRM page's warning (design 7.t item 2) */
/* ONE text, shown by the window's large warning dialog every time the VRM page is opened, and printed first by
   "sysreport-search burner vrm" (and "burner expert vrm"). The paragraphs: a bold lead-in (may be "") and the text;
   NULL after the last. be_warn_head is the big line at the top, BE_WARN_LAST the line under the paragraphs */
#define BE_WARN_TITLE "Power stages (VRM): read this first"
#define BE_WARN_HEAD  "Warning: this page is about the power stages that feed your graphics card"
#define BE_WARN_LAST  "This warning is shown every time you open this page. Press OK to see the page."
const char *be_warn_par(int i, const char **head);
/* the whole warning as plain text (title, head, paragraphs, last line), wrapped at about 100 columns: what the command line
   prints first */
void be_warn_print(FILE *f);

/* ------------------------------------------------------------------ the expert pages' own setting */
/* Options > Show expert GPU pages (off by default): SRSDEF.ini "Expert GPU Pages = <version>, <date>" (gpu_tune.c
   gtune_expert_get / _set / _withdraw). Turning it on shows the GPU tuning agreement again with one more paragraph
   (be_expert_par) and asks for I ACCEPT. A changed paragraph gets a new version and is asked again */
#define BE_EXPERT_VERSION 1
#define BE_EXPERT_TITLE "Show the expert GPU pages"
const char *be_expert_par(const char **head);

/* ------------------------------------------------------------------ where to read */
/* "" = the real system; with SRS_TESTING=1 the made-up "/" of SRS_TEST_SYSFS_ROOT (absolute, shorter than 200 bytes) */
const char *be_root(void);

/* ------------------------------------------------------------------ the pure parts (also fuzzed) */
/* amdgpu's fw_version/smc_fw_version text ("0x00685000") -> raw "0x00685000" and the firmware's own version "104.80.0"
   (bytes 2, 1, 0). 0 = read; -1 = not a firmware version (raw / ver empty) */
int  be_fw_decode(const char *text, char *raw, size_t rn, char *ver, size_t vn);
/* the GPU firmware file the amdgpu driver asks for, from the power-management block's IP version (MP1 major.minor.rev):
   "amdgpu/smu_14_0_3.bin"; the "kicker" variant for the two devices mainline amdgpu lists (0x744b rev 0x00 and 0x7551 rev
   0xc8, amdgpu_ucode.c). "" = no version known. Only the name: SRS does not ask the kernel which file it loaded */
void be_fw_name(const int ip[3], unsigned device, unsigned revision, char *out, size_t n);
/* is a hwmon label one of a voltage regulator's (contains "VRM", any case)? 1 = yes */
int  be_label_vrm(const char *label);
/* RTM review L45: is a hwmon chip that is not left alone a device OTHER than the motherboard - on USB (its resolved
   device path has a USB bus folder, "/usbN/") or a power supply's driver by name ("corsairpsu")? 1 = yes. A power supply
   labels its own regulator's temperature "vrm temp": not the board's VRM. From the path and the name only (no file read) */
int  be_sensor_elsewhere(const char *devpath, const char *chip);
/* a file's change date -> "YYYY-MM-DD" (UTC), and where it lies against linux-firmware's change of smu_14_0_3.bin (commit
   b8ee4087, 2025-11-19; undone and put back on 2025-12-01): BE_FW_AFTER = on or after 2025-12-01, BE_FW_BEFORE = before
   2025-11-19, BE_FW_WINDOW = in between (its date cannot tell), BE_FW_NODATE = a date no such file can have (before 2025,
   the clock's zero, more than a day after now): no before / after at all. now = time(NULL) (0 = not checked) */
enum { BE_FW_BEFORE = 0, BE_FW_AFTER = 1, BE_FW_WINDOW = 2, BE_FW_NODATE = -2 };
int  be_fw_date(time_t mtime, time_t now, char *out, size_t n);
/* kernel text made safe to show: valid UTF-8, no control characters (C0, DEL, the C1 range U+0080..U+009F); each bad byte
   or character becomes '?'. In place */
void be_clean_text(char *s);
/* does a sysfs path (made-up root stripped) pass through an I2C adapter's folder ("/i2c-4/")? 1 = yes, adapter = "i2c-4" */
int  be_i2c_path(const char *path, char *adapter, size_t n);
/* srs-root's list of the debug folder (dri-debugfs.txt): lines "PCI NAME" for the two files of fpsflow's debugfs.patch
   (amdgpu_soft_min_sclk, amdgpu_soft_min_max_sclk) and "PCI -" for an amdgpu card without them; '#' lines are notes.
   For pci: 1 = srs-root looked at that card (*min / *minmax = 1 when the file is there, else 0); 0 = not in the list */
int  be_debugfs_parse(const char *text, const char *pci, int *min, int *minmax);
/* a folder of the kernel's debug folder dri/: "0".."63" = drm "card<N>", "128".."191" = "renderD<N>" (drm gets it), or a
   PCI address "0000:03:00.0" (pci gets it); 0 = one of them, -1 = neither */
int  be_dri_folder(const char *name, char *drm, size_t dn, char *pci, size_t pn);

/* ------------------------------------------------------------------ Power stages (VRM) */
#define BE_MAXCARDS 8
#define BE_MAXBUS 4
#define BE_MAXSENS 24
enum { BE_FACT_NONE = 0,          /* an AMD card SRS has no checked facts for */
       BE_FACT_RDNA4,             /* SMU 14.0.2 / 14.0.3: the firmware closes the path (linux-firmware 20251125 on) */
       BE_FACT_RDNA4_KICKER,      /* the same block, but the "kicker" file, which did not get the November 2025 change */
       BE_FACT_ASLEEP,            /* an AMD card the kernel put to sleep: nothing beyond its ids was read */
       BE_FACT_NOT_AMD };         /* NVIDIA, Intel, other: SRS has no facts, sends nothing either way */
typedef struct {
    char card[16], pci[16], driver[24];
    unsigned vendor, device, revision, sub_vendor, sub_device;
    const char *vendor_s;         /* "amd", "nvidia", "intel", "other" */
    int asleep;                   /* powered down by the kernel: nothing beyond its ids was read (never woken) */
    const char *family;           /* "Radeon RX 9070 series (Navi 48, RDNA 4)", ... NULL = not in SRS's list */
    int ip[3];                    /* the power-management block (MP1) IP version, -1 = not known */
    char fw_raw[24], fw_ver[24];  /* the running GPU firmware (fw_version/smc_fw_version), "" = not shown */
    char fw_name[64];             /* the firmware file amdgpu asks for ("amdgpu/smu_14_0_3.bin"), "" = not known */
    char fw_file[320];            /* where SRS found it (the kernel's search order), "" = not found */
    char fw_date[16];             /* that file's date, "" = not found */
    int fw_after;                 /* BE_FW_* of that date; -1 = no file found */
    int fact;                     /* BE_FACT_* */
    int nbus;                     /* the I2C adapters the driver made for its firmware ("AMDGPU SMU 0"): their NAMES only */
    char bus[BE_MAXBUS][48], bus_dev[BE_MAXBUS][16];
    int vr_c[3];                  /* gpu_metrics: the regulators' temperatures (gfx, soc, memory), degrees C; -1 = not reported */
} be_card;
typedef struct {
    char chip[32];                /* the hwmon chip's name */
    char label[48];
    char kind[8];                 /* "temp", "fan", "in", "curr", "power" */
    double value;                 /* in the unit below; the sensor's own reading */
    const char *unit;             /* "C", "RPM", "V", "A", "W" */
    int elsewhere;                /* RTM review L45: another device's (USB, a power supply), not the motherboard's */
} be_sensor;
typedef struct {                  /* a hwmon chip on an I2C bus, on USB or on a graphics card: NOTHING of it is read */
    char hwmon[16];               /* "hwmon9" */
    char driver[40];              /* its driver's name (the "driver" link), "" = none */
    char device[40];              /* its device folder ("0-0040"), "" = not known */
    char adapter[48];             /* the I2C adapter it is on ("i2c-0"), "" = none */
    int why;                      /* 1 = on an I2C bus, 2 = part of a graphics card, 3 = on USB (a reading would be a USB request) */
} be_skip;
typedef struct {
    int ncards;
    be_card c[BE_MAXCARDS];
    int rdna4;                    /* a card with the RDNA 4 facts (BE_FACT_RDNA4) is there */
    char board_vendor[80], board_name[96];   /* DMI, "" = not shown */
    int nsens;
    be_sensor s[BE_MAXSENS];      /* the motherboard's (and other non-GPU chips') sensors labelled VRM */
    int nskip;
    be_skip skip[BE_MAXSENS];     /* the chips left alone (on an I2C bus, on a graphics card) */
} be_vrm;
/* read everything the VRM page shows (root: be_root()). Never fails: what is not there stays empty */
void be_vrm_read(const char *root, be_vrm *v);
/* the fact-table text for a card (several sentences; plain words) */
const char *be_fact_text(const be_card *c);

/* ------------------------------------------------------------------ Exact clock floor / ceiling (a patched kernel) */
enum { BE_LOOK_NONE = 0,          /* nobody looked: the debug folder is root's, and there is no list from Run as root */
       BE_LOOK_DIRECT,            /* looked now: the debug folder could be read (SRS runs as root, or it is open) */
       BE_LOOK_ROOTDATA };        /* from the list the last Run as root left */
typedef struct {
    char card[16], pci[16];
    int amd;
    int look;                     /* BE_LOOK_* */
    int has_min, has_minmax;      /* the two files of fpsflow's debugfs.patch: 1 there, 0 not, -1 not known */
} be_clk_card;
typedef struct {
    char kernel[128];             /* /proc/sys/kernel/osrelease */
    int ncards;
    be_clk_card c[BE_MAXCARDS];
    int rootdata;                 /* srs-root's list was there */
    int rootdata_old;             /* ... and it is older than this start of the PC (a kernel installed since may differ) */
    char rootdata_date[64];       /* when it was collected (collected.txt), "" = not known */
    int debugfs;                  /* 1 = the debug folder could be read now, 0 = not (root only), -1 = not there */
} be_clk;
/* home: the user's home folder for srs-root's cache (NULL = $HOME); the cache is HOME/.cache/srs/root */
void be_clk_read(const char *root, const char *home, be_clk *k);

/* ------------------------------------------------------------------ Driver power details */
#define BE_MAXLV 16
typedef struct {
    char card[16], pci[16];
    int amd, asleep, read;        /* read = an awake AMD card whose files were read */
    char limited[80], reasons[200];   /* "limited by" (burner_live.c bl_limited) */
    long long throttle, indep_throttle;   /* gpu_metrics raw bits, -1 = not reported */
    char p_label[2][24];          /* hwmon power1 / power2 labels ("PPT", "fastPPT"), "" = none */
    double p_cap[2], p_def[2], p_min[2], p_max[2], p_now[2];   /* W, -1 = not shown */
    int ntemp;
    char t_label[4][24];
    double t_now[4], t_crit[4], t_emerg[4];   /* C, -1 = not shown */
    char perf_level[32];          /* power_dpm_force_performance_level */
    char profile[48];             /* pp_power_profile_mode: the active one */
    char sclk[96], mclk[96];      /* pp_dpm_sclk / pp_dpm_mclk: the active level's line */
    char *metrics;                /* the whole gpu_metrics as text (gt_metrics_text; malloc), NULL = none */
} be_pwr_card;
typedef struct { int ncards; be_pwr_card c[BE_MAXCARDS]; } be_pwr;
void be_pwr_read(const char *root, be_pwr *p);
void be_pwr_free(be_pwr *p);

/* ------------------------------------------------------------------ the pages as text (burner_expert_out.c; sec.h) */
struct srs_out;
void be_vrm_render(struct srs_out *o, const be_vrm *v);
void be_clk_render(struct srs_out *o, const be_clk *k);
void be_pwr_render(struct srs_out *o, const be_pwr *p);

/* ------------------------------------------------------------------ JSON (the command line's --json) */
void be_vrm_json(FILE *f, const be_vrm *v, int expert_on);
/* "burner vrm --json" with the expert pages off: the warning (first member) and "error": "expert-pages-off" */
void be_vrm_json_off(FILE *f);
void be_clk_json(FILE *f, const be_clk *k);
void be_pwr_json(FILE *f, const be_pwr *p);

#endif
