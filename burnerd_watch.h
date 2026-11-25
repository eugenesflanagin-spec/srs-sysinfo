/* burnerd_watch.h - srs-burnerd's reset watch (SRS 3.0 phase 5, design table 2.9 rows "reset watch" and "quiet wait").
 *
 * Where the service learns of a GPU reset: the kernel's own device events (uevents), received on a netlink socket
 * (NETLINK_KOBJECT_UEVENT, the kernel's group). After amdgpu recovers a card - a ring reset, a soft reset or a full
 * (MODE1 / MODE2) reset - the DRM core sends a "change" event for the card with WEDGED=none (drm_dev_wedged_event,
 * amdgpu_device.c / amdgpu_job.c, Linux 7.4); WEDGED=<method> means the card still needs recovery. A card that
 * disappears sends "remove". Why this and not the kernel log: reading /dev/kmsg needs the device inside the unit
 * (PrivateDevices=yes hides it), ProtectKernelLogs=no and, where kernel.dmesg_restrict = 1, the CAP_SYSLOG capability;
 * the journal needs a library and the whole system log. The uevent needs none of that: no capability, no log, no
 * library, only the address family AF_NETLINK in the unit. Only messages the kernel sent (sender port 0) count, so no
 * program can fake a reset; the card is the PCI address in the event's DEVPATH (a path is never opened from it).
 *
 * What it cannot see (said plainly in the docs and in "status"): a reset that did not recover (no event; the card is
 * then usually lost anyway, and amdgpu refuses settings while it resets), a kernel whose amdgpu sends no WEDGED event
 * (older kernels: [check] the first version), and anything before the service started. So the service's automatic
 * return never rests on the watch alone: it always waits the quiet time after the client was declared gone and after
 * the service started (burnerd_session.c). Events the kernel could not deliver (the socket's buffer overran: ENOBUFS)
 * count as a reset of every card.
 *
 * Quiet wait: no change is written to a card for RW_QUIET_MS (15 s) after the last reset event that names it (or that
 * names no card). The test build reads a text file instead of the netlink socket (SRS_BURNERD_TEST_UEVENTS, one event
 * per line, its NUL separators written as "|"); it never opens a netlink socket.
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
    char kind[16];                  /* "gpu-reset" (recovered), "gpu-wedged" (needs recovery), "card-removed", "events-lost" */
    char pci[16];                   /* the card ("0000:03:00.0"); "" = every card (events-lost) */
    char detail[40];                /* the WEDGED value ("none", "rebind,bus-reset"), "" when none */
    char task[24];                  /* the program the kernel names (TASK=), "" when none */
    int pid;                        /* its PID (PID=), -1 when none */
} rw_event;

/* one uevent (the kernel's format: "ACTION@DEVPATH" then KEY=VALUE, each ending in NUL; len counts every byte) ->
   e. 1 = a reset-kind event of a DRM card (e filled), 0 = another event (ignored), -1 = not a uevent. Pure: the fuzz
   target calls it directly */
int rw_parse(const char *buf, size_t len, rw_event *e);

/* start watching (a thread). test_feed: the test build's text file, else NULL = the kernel's netlink socket.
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
/* tests only (burnerd_unit.c, the fuzz target): forget every event */
void rw_forget(void);

#endif
