/* burner_card.h - SRS Burner (GPU Tuning): read a graphics card's tuning state from the kernel's files, READ ONLY.
 * (srs-burnerd's writer, burnerd_write.c, uses this reader for its identity check and its read-back.)
 *
 * Shared by the window and command line (gpu_tune.c) and by SRS's GPU service srs-burnerd (srs_burnerd.c), so both
 * read the amdgpu OverDrive table and the power limit in exactly the same way. Nothing here writes anything, starts
 * a program, or links GLib / GTK: srs-burnerd is a small program of its own.
 *
 * Every path is given a "root" in front ("" = the real system). The window passes its test folder
 * (SRS_TEST_SYSFS_ROOT); srs-burnerd passes one only in its test build (see srs_burnerd.c).
 *
 * A card the kernel has powered down (runtime_status "suspended") is NOT read unless wake is set: reading its
 * OverDrive table or its sensors would wake it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_CARD_H
#define BURNER_CARD_H

#include <limits.h>
#include <stddef.h>

#define BC_NONE INT_MIN             /* a number the card does not give */
#define BC_MAXGPU 8

enum { BC_OD_NONE = 0,              /* no OverDrive table (or the card was not read) */
       BC_OD_OFFSETS = 1,           /* a table SRS reads: a voltage offset; RDNA 4 a core clock offset, RDNA 3 the highest clock */
       BC_OD_OLDER = 2,             /* the older layout (clock and voltage points): recognised, not handled yet */
       BC_OD_UNREADABLE = -1 };     /* there, but this user may not read it */

typedef struct {
    char card[16], pci[16], driver[24];
    char hwmon[24];                 /* the card's hwmon folder name (hwmon4), "" = none */
    unsigned vendor_id, device_id, sub_vendor, sub_device, revision;
    const char *vendor;             /* "amd", "nvidia", "intel", "other" */
    int asleep;                     /* powered down by the kernel and wake not set: nothing below was read */
    int od;                         /* BC_OD_* */
    int vo_mv, sclk_off_mhz, mclk_max_mhz;   /* now in the driver's (staged) table */
    int mclk_min_mhz;               /* the lowest memory clock (OD_MCLK "0:"); the driver refuses a highest one below it */
    int sclk_max_mhz, sclk_min_mhz; /* RDNA 3: the highest and lowest core clock (it has no offset) */
    int r_vo[2], r_sclk[2], r_mclk[2];       /* the driver's own range (OD_RANGE) */
    int r_sclk_abs[2];              /* RDNA 3: the range of the highest core clock */
    int cap_w, cap_min_w, cap_max_w, cap_default_w;   /* power limit (hwmon), whole watts */
    long long cap_uw;               /* the power limit exactly as the driver gives it (microwatts); -1 = none */
    double edge_c, junction_c, power_w, clock_mhz, vddgfx_mv, fan_rpm;   /* live; -1 = not available */
    /* NVIDIA (3.0): filled ONLY inside srs-burnerd, through NVML (burner_nvml.c, the bc_nv_fill hook below), for a card
       with vendor 0x10de and driver "nvidia" that is awake; the window and the command line get these values from the
       service's gpu_capabilities answer, never from NVML themselves. The power limit goes into cap_* above (NVML's
       management limit, its constraints and its default, in whole watts; cap_uw = the exact value in microwatts).
       sclk_off_mhz / r_sclk are NOT used for NVIDIA: the graphics clock offset has its own fields. No serial number and
       no UUID is ever kept here (the UUID is compared inside burner_nvml.c only) */
    int nv;                         /* 1 = NVML read this card and its PCI ids matched the kernel's; 0 = not asked (not an NVIDIA
                                       card, asleep, or not inside the service); -1 = NVML could not: nv_why says why */
    char nv_why[300];
    char nv_name[64];               /* NVML's name of the card */
    int nv_core_off, nv_r_core[2];  /* the graphics (core) clock offset, MHz, P-state 0, and NVML's range for it */
    int nv_mem_off, nv_r_mem[2];    /* the memory clock offset, MHz, P-state 0, and NVML's range */
    int nv_clk_min, nv_clk_max;     /* the lowest and highest graphics clock NVML lists as supported (a clock lock stays inside) */
    int nv_lock_min, nv_lock_max;   /* the clock lock SRS's GPU service set on this card in this boot (its own record: NVML cannot
                                       read a lock back); BC_NONE = none it knows of */
    long long nv_default_mw;        /* NVML's default (factory) power limit exactly, in milliwatts (3.0 phase 11 triple check: the
                                       whole watts in cap_default_w are rounded DOWN, and "never above factory" and the factory
                                       reset use this exact number); -1 = not known */
    unsigned long long nv_reasons;  /* NVML's clock event reasons now (what limits the clock), ~0ULL = not known */
} bc_card;

/* srs-burnerd only (3.0, NVIDIA): called by bc_cards and bc_read_dirs for every card with vendor 0x10de, driver
   "nvidia", that is awake, after its kernel files were read; fills the nv fields above. NULL (the default: the window,
   the command line, the fuzz target, the unit tests) = nothing is asked, nv stays 0 */
extern void (*bc_nv_fill)(bc_card *c);
/* the nv fields of c set to "not asked" (nv 0, every number BC_NONE) */
void bc_nv_clear(bc_card *c);

/* the cards under ROOT/sys/class/drm that have a PCI device, in card-number order; returns how many (at most max) */
int bc_cards(const char *root, bc_card *out, int max, int wake);
/* 3.0 RTM final fixes (p1-F12 / p2-F15): the same, but wake (read a sleeping card, which wakes it) applies only to the
   card at PCI address wake_pci (upper or lower case); every other card is read only if it is awake. wake_pci NULL or ""
   = every card, as bc_cards */
int bc_cards_wake(const char *root, bc_card *out, int max, int wake, const char *wake_pci);
/* 3.0 (the expert pages): the same list with only each card's ids, driver, hwmon name and sleep state (no sensor, no
   OverDrive table, no power limit), as bc_find_card reads them */
int bc_cards_ids(const char *root, bc_card *out, int max);
/* 3.0 phase 12 triple check: is card ("card0") asleep NOW (the same fail-closed rule as the list)? The expert pages ask
   again just before a card's sensor readings: a card can go to sleep after the list was made. 1 = asleep */
int bc_card_asleep(const char *root, const char *card);
/* only the live readings of one card again (its sensors, and c->hwmon); nothing if it is asleep and wake is not set */
void bc_live(const char *root, bc_card *c, int wake);
/* 3.0 phase 10 triple check: one card by PCI address - its ids, driver, hwmon name and sleep state only (no sensor, no
   OverDrive table, no power limit; of the other cards only their ids are read). 0 = found */
int bc_find_card(const char *root, const char *pci, bc_card *out);
/* may the kernel put this card to sleep (power/control "auto", and no screen connected to it: gpu_top.c's rule)? 1 = yes;
   *ms = its autosuspend delay (5000 when not shown) */
int bc_can_sleep(const char *root, const bc_card *c, int *ms);
/* LACT's service: its socket file /run/lactd.sock is there (3.0: the socket alone, no process name needed) */
int bc_lact_running(const char *root);
/* LACT's service is set to start with the system: a lactd.service link in a *.wants folder under /etc/systemd/system
   (3.0 phase 10 triple check: or /run/systemd/system, /usr/lib/systemd/system).
   A folder that is there but cannot be read counts as "set to start" (the start-up profile is then skipped, never
   applied blind) */
int bc_lact_enabled(const char *root);
/* CoreCtrl's root helper: a process named corectrl_helper* (CoreCtrl has no socket file; it talks over D-Bus). 1 = runs,
   0 = not, -1 = the process list (/proc) cannot be read (3.0 triple check: the callers refuse then) */
int bc_corectrl_running(const char *root);
/* 3.0, the fan: CoolerControl runs (a process named coolercontrol*: its daemon, helper or window; 1, 0, -1 as above) or
   its daemon is set to start (a coolercontrold.service link in a *.wants folder under /etc, /run or /usr/lib
   systemd/system; an unreadable folder counts as set to start). The name is matched in any case. SRS's GPU service never changes a fan while either is so: CoolerControl may drive it */
int bc_coolercontrol_running(const char *root);
int bc_coolercontrol_enabled(const char *root);
/* 3.0 RTM (owner F6): does CoolerControl's own settings file set a fan of a graphics card? Many people run CoolerControl
   only for their case fans and use the card's temperature as a source; CoolerControl writes a device's fan only when its
   [device-settings.<uid>] section sets a channel. bc_cc_parse reads the text of config.toml (a small, strict, line-based
   reader: comments, bare and quoted keys, [devices] uid = "name", [device-settings.<uid>] sections and their keys, values
   that span lines in [ ]; nothing else of TOML). 1 = a [device-settings.<uid>] section sets at least one key and the uid
   is a graphics card in [devices] (a name such as amdgpu, radeon, nvidia, geforce, gpu - any case) or is not listed there
   at all (then SRS cannot tell: counted as a card); gpus gets the names ("amdgpu"); 0 = no such section; -1 = the text
   cannot be read this way (why). No network, no API: the file only */
int bc_cc_parse(const char *text, size_t len, char *gpus, size_t gn, char *why, size_t wn);
/* the same for <root>/etc/coolercontrol/config.toml (root only, mode 0600: only SRS's GPU service can read it). A link,
   not a plain file, larger than 1 MiB, or writable by another user than root (or the reader itself) is -1 */
#define BC_CC_CONFIG "/etc/coolercontrol/config.toml"
int bc_cc_config(const char *root, char *gpus, size_t gn, char *why, size_t wn);
/* the rule of SRS's GPU service for the fan: BC_CC_NONE = CoolerControl does not run and is not set to start;
   BC_CC_READS = it runs (or is set to start) but its settings set no graphics card's fan (it only reads the card's
   temperature, at most): the fan may be changed; BC_CC_OWNS = its settings set a graphics card's fan (for EVERY card:
   SRS cannot tell which card a CoolerControl device is); BC_CC_UNKNOWN = the process list or its settings cannot be read
   (the fan is not changed, as before 3.0's RTM). msg says it in plain words ("" for NONE) */
enum { BC_CC_NONE, BC_CC_READS, BC_CC_OWNS, BC_CC_UNKNOWN };
int bc_coolercontrol_fan(const char *root, char *msg, size_t n, char *gpus, size_t gn);   /* gpus (may be NULL): the device names (OWNS) */
const char *bc_cc_word(int state);   /* "none", "reads-only", "controls", "unknown" (the service's status words) */
/* 3.0 phase 10 triple check, for the fan only: LACT runs - its socket, or a process whose name starts with "lact" (any
   case). 1 = runs, 0 = not, -1 = the process list cannot be read (the callers refuse). The voltage / clock / power gate
   (and its "test anyway") keeps bc_lact_running: the socket alone */
int bc_lact_fan_running(const char *root);
/* 3.0, NVIDIA: GreenWithEnvy ("gwe") or nvidia-settings runs (exact process names). 1 = one runs (name says which, in
   plain words), 0 = none, -1 = the process list cannot be read (the callers refuse) */
int bc_nv_tool_running(const char *root, char *name, size_t n);
/* the OverDrive table text -> the fields of c (exposed for the parser tests) */
void bc_od_parse(bc_card *c, const char *text);
/* is s a PCI address in the kernel's form, such as 0000:03:00.0 (hex digits, lower or upper case) */
int bc_pci_ok(const char *s);

/* srs-burnerd's writer: the card's device folder (the /sys/devices/... folder that /sys/class/drm/cardN/device points
   to, resolved ONCE) and its hwmon folder, held open (O_PATH), so every later read and write goes through them
   (openat, no link followed) and never re-resolves a path. -1 = not open */
typedef struct { int dev, hw; } bc_card_dirs;
int  bc_open_dirs(const char *root, const bc_card *c, bc_card_dirs *d);   /* 0 = open */
void bc_close_dirs(bc_card_dirs *d);
/* the card read again through the open folders: its ids and PCI address, its sleep state and, when awake, the
   OverDrive table and the power limit (c->card, c->driver, c->vendor and c->hwmon are kept). 0 = read */
int  bc_read_dirs(const bc_card_dirs *d, bc_card *c);
/* for a write: anything but "active" counts as asleep - powered down, on the way down or up ("suspended",
   "suspending", "resuming"), and also a state the kernel does not give ("unsupported", "error") or a file that cannot
   be read: a write is made only to a card the kernel says is awake */
int  bc_dirs_asleep(const bc_card_dirs *d);

/* the card's OverDrive fan settings, gpu_od/fan_ctrl/<name> (amdgpu_pm.c; SMU 13 / 14 cards with the fan feature).
   They are part of the same driver table as pp_od_clk_voltage: amdgpu shows the STAGED values there, and a commit
   ("c" in pp_od_clk_voltage) sends them to the card with everything else. Only srs-burnerd's fan requests (3.0: bd_write_fan, three of
   them: fan_curve, fan_zero_rpm_enable, fan_zero_rpm_stop_temperature) write them; for every other change srs-burnerd reads
   them as raw text at the start of a plan and again right before every commit, so a fan value another program
   staged in between is never committed by SRS (a value staged before the plan started cannot be told from the
   committed one: the driver shows only the staged table). */
#define BC_FAN_FILES 7
#define BC_FAN_TEXT 512
extern const char *const bc_fan_names[BC_FAN_FILES];   /* fan_curve, acoustic_limit_rpm_threshold, ... */
typedef struct {
    int state[BC_FAN_FILES];        /* 0 = no such file, 1 = read (text), -1 = there but unreadable (or too long) */
    char text[BC_FAN_FILES][BC_FAN_TEXT];
} bc_fan;
/* every fan file, read through the card's held-open folder (no link followed); a card that is not awake is not read
   (every file then counts as unreadable) */
void bc_read_fan(const bc_card_dirs *d, bc_fan *f);
/* 3.0, owner F4: a systemd unit file UNIT is there (under /etc, /run, /usr/lib or /lib systemd/system) or enabled (a link in
   a *.wants folder). 1 = yes */
int bc_unit_there(const char *root, const char *unit);
/* 3.0, owner F4: Tux Burner is on this PC. 2 = its service runs (the socket /run/tux-burnerd.sock, or a process named
   tux-burnerd), 1 = its service (or socket) unit is installed, 3 = only its folder /var/opt/tux-burner is there (no service
   of it set up), 0 = none of these; how says which, in plain words. It only looks (lstat / stat): nothing of Tux Burner's is
   opened, changed or removed */
int bc_tux_burner_found(const char *root, char *how, size_t n);
/* (Fable check 2, M3) after its service was switched off: 1 = a process named tux-burnerd still runs (or its socket is there
   and /proc cannot be read), 2 = only its socket file /run/tux-burnerd.sock is left over (no such process), 0 = neither;
   how says it in plain words, with what to do. It only looks */
int bc_tux_burner_still(const char *root, char *how, size_t n);

#endif
