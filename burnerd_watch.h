/* burnerd_watch.h - srs-burnerd's reset watch (SRS 3.0 phase 5, design table 2.9 rows "reset watch" and "quiet wait").
 *
 * Where the service learns of a GPU reset: the kernel's own device events (uevents), received on a netlink socket
 * (NETLINK_KOBJECT_UEVENT, the kernel's group). In Linux 7.4 amdgpu has the DRM core send a "change" event for the
 * card (drm_dev_wedged_event) after these recoveries: a reset of one ring (per-queue reset), a soft reset of one IP
 * block, a full reset (amdgpu_device_gpu_recover), and the resets of user queues (amdgpu_userq)
 * and of compute queues (kfd). WEDGED=none = recovered; WEDGED=<method> = the card still needs recovery. A card that
 * disappears sends "remove". NOT every hang sends one: a job timeout that the driver's "soft recovery" settles
 * (nothing is reset) sends none, and neither does a recovery that FAILED. So the watch
 * is one source of the quiet wait, not the sole reset detector: the automatic return always waits the quiet time after
 * the client was declared gone and after the service started too (burnerd_session.c), and the search runner of a later
 * phase reads the kernel log itself. Why the uevent and not the kernel log here: reading /dev/kmsg needs the device inside the unit
 * (PrivateDevices=yes hides it), ProtectKernelLogs=no and, where kernel.dmesg_restrict = 1, the CAP_SYSLOG capability;
 * the journal needs a library and the whole system log. The uevent needs none of that: no capability, no log, no
 * library, only the address family AF_NETLINK in the unit. Only messages the kernel sent (sender port 0) count, so no
 * program can fake a reset; the card is the PCI address in the event's DEVPATH (a path is never opened from it).
 *
 * What it cannot see (said plainly in the docs and in "status"): the hangs above that send no event, a kernel whose
 * amdgpu sends no WEDGED event (older kernels: [check] the first version), and anything before the service started.
 * Events the kernel could not deliver (the socket's buffer overran: ENOBUFS) count as a reset of every card.
 *
 * Quiet wait: no change is written to a card for RW_QUIET_MS (15 s) after the last reset event that names it (or that
 * names no card); the writer checks it again right before every write of a change, so a reset reported DURING a change
 * (or while SRS sets something back) stops the writes to that card. The test build (-DSRS_BURNERD_TEST) reads a text
 * file instead of the netlink socket (SRS_BURNERD_TEST_UEVENTS, one event per line, its NUL separators written as "|");
 * it never opens a netlink socket. That code is compiled only into the test build.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_WATCH_H
#define BURNERD_WATCH_H

#include <stddef.h>

#define RW_QUIET_MS 15000           /* the quiet wait after a reset (design 4.6) */
#define RW_MAXEV 64                 /* the last events kept */

typedef struct {
    double boot_s;                  /* when it came in: seconds since the PC started (CLOCK_BOOTTIME) */
    long long mono_ms;              /* the same on the service's own clock (CLOCK_MONOTONIC) */
    char kind[16];                  /* "gpu-reset" (recovered), "gpu-wedged" (needs recovery), "card-removed", "events-lost",
                                       "gpu-lost" (3.0: NVML said an NVIDIA card was lost or needs a reset) */
    char pci[16];                   /* the card ("0000:03:00.0"); "" = every card (events-lost) */
    char detail[40];                /* the WEDGED value ("none", "rebind,bus-reset"), "" when none */
    char task[24];                  /* the program the kernel names (TASK=), "" when none */
    int pid;                        /* its PID (PID=), -1 when none */
} rw_event;

/* one uevent (the kernel's format: "ACTION@DEVPATH" then KEY=VALUE, each ending in NUL; len counts every byte) ->
   e. 1 = a reset-kind event of a DRM card (e filled), 0 = another event (ignored), -1 = not a uevent. Pure: the fuzz
   target calls it directly */
int rw_parse(const char *buf, size_t len, rw_event *e);

/* start watching (a thread). test_feed: the test build's text file (only the test build has that code: in any other
   build a test_feed is refused), else NULL = the kernel's netlink socket.
   quiet_ms: the quiet wait (the test build may shorten it). 0 = watching; -1 = not (why says so; the service runs on,
   and "status" says the reset watch is not available) */
int rw_start(const char *test_feed, int quiet_ms, char *why, size_t n);
void rw_stop(void);

typedef struct {
    int listening;                  /* the socket (or the test feed) is open */
    char source[120];               /* plain words: what is watched */
    char why[200];                  /* why not, when not listening */
    unsigned long seen;             /* every uevent received (any device): shows that events arrive at all */
    unsigned long resets;           /* reset-kind events */
    unsigned long lost;             /* times the kernel could not deliver events (ENOBUFS) */
    int quiet_ms;
} rw_info;
void rw_status(rw_info *i);
/* how long writes to this card must still wait after a reset (ms; 0 = none). pci NULL or "" = the longest wait of any card */
long long rw_quiet_left_ms(const char *pci);
/* the events kept (oldest first) for this card (NULL or "" = all; events that name no card always count) since
   since_boot_s (seconds since the PC started; 0 = all). Returns how many (at most max) */
int rw_events(rw_event *out, int max, const char *pci, double since_boot_s);
/* 3.0, NVIDIA: the service's NVML calls answered "the GPU is lost" or "a reset is required" for this card. Recorded as an
   event of kind "gpu-lost" (detail "NVML"), with the same quiet wait as a reset. The NVIDIA driver sends no DRM reset
   event that SRS knows of, and SRS does not read the kernel log (NVIDIA's Xid lines), so this is the only NVIDIA reset
   signal the service has: a hang that NVML does not report is not seen */
void rw_note_lost(const char *pci, const char *what);
/* tests only (burnerd_unit.c, the fuzz target): forget every event */
void rw_forget(void);

#endif
