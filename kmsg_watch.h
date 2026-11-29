/* kmsg_watch.h - watch the kernel log for GPU resets while a GPU test runs (gpu-burn --watch-kernel, new in SRS 2.6).
 *
 * Why: a GPU that is undervolted or overclocked too far often does not fail inside the test program. The driver
 * notices that the GPU stopped answering one of its work queues ("ring timeout"), resets the GPU, and the program that
 * was hit may be the desktop (the window manager), not the test. The kernel log is where that is written.
 *
 * Read-only: /dev/kmsg is opened for reading, at its end (only lines that appear after the start count). Nothing is
 * ever written to it. Tests set SRS_TEST_KMSG=<file> with SRS_TESTING=1: that text file is read instead, from its start, and
 * followed.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef KMSG_WATCH_H
#define KMSG_WATCH_H

#include <stddef.h>
#include <stdio.h>

#define KW_MAXEV 32               /* the events kept for showing (the newest; older ones are dropped) */
#define KW_MAXOTHER 8
#define KW_MAXCARDS 16            /* the cards counted one by one; events of more cards count for every card */

typedef struct {
    double t_s;            /* seconds after the watch began, when the line was seen */
    const char *kind;      /* "ring-timeout", "gpu-reset", "gpu-reset-done", "device-lost", "parser-error", "nvidia-xid", "gpu-hang" */
    char pci[16];          /* the card the line names ("0000:03:00.0"; NVIDIA: "0000:01:00"), "" when it names none */
    char process[48];      /* the program the driver blames, "" when the log does not say */
    char detail[48];       /* ring name, reset mode ("MODE1"), Xid number */
    int vram_lost;         /* a reset that wiped the video memory */
    char text[200];        /* the kernel's line (message part) */
} kw_event;

typedef struct kw kw;

/* start watching. NULL = the kernel log cannot be read here (why says so, in plain words) */
kw *kw_open(char *why, size_t wn);
/* read what is new (never blocks); call a few times a second. Returns the number of events so far */
int kw_poll(kw *k);
/* the events kept (the newest KW_MAXEV, oldest first); other: driver error lines that are not a known reset line
   (shown, not counted) */
int kw_events(const kw *k, const kw_event **ev);
int kw_others(const kw *k, const char *const **lines);
/* pci, in every function below that takes one: one card's address, or several separated by commas (All GPUs: an event
   of any of them counts, one with no address once; 3.0 Codex review run 3 F16) */
/* 1 when the event is about this card, or cannot be told apart from it (a line with no address, or pci is "") */
int kw_event_for(const kw_event *e, const char *pci);
/* how many reset lines since the watch began were about this card (or named no card, or a card past the KW_MAXCARDS
   counted ones; a line that belongs to a reset already listed counts too): never capped, so a flood of another card's
   lines cannot hide this card's (3.0 phase 6 review).
   pci "" or NULL = every event. kw_count_all: every event of every card */
long kw_count_card(const kw *k, const char *pci);
long kw_count_all(const kw *k);
/* the same count without the lines that are no reset themselves: "Failed to initialize parser" is a program that keeps
   using the GPU context an EARLIER reset took away (amdgpu logs it at every try, older kernels with no card address).
   It is shown, but it is not this run's reset: the verdicts (gpu-burn --watch-kernel, a search's steps, pauses and
   quiet waits) count only this (RTM review M27) */
long kw_count_card_resets(const kw *k, const char *pci);
/* the seconds gpu-burn --watch-kernel watches after the load (5; a test's SRS_TEST_KWATCH_TAIL_S only with
   SRS_TESTING=1, RTM review L84) */
double kw_tail_s(void);
/* the first event of this card since the watch began (kept apart, so newer lines of other cards cannot push it out;
   one that named no card counts for every card), NULL = none. kw_kept_card: how many of the kept events are this
   card's (fewer than kw_count_card when older ones were pushed out) */
const kw_event *kw_first_card(const kw *k, const char *pci);
int kw_kept_card(const kw *k, const char *pci);
/* a short plain-English summary of the events of one card, for the result's reason ("" = none: never when this card
   had an event - when its kept events were pushed out, its first one and the count are named) */
void kw_summary(const kw *k, const char *pci, char *out, size_t n);
/* the kept lines of this card, one per line ("  12.3 s  TEXT"); when all of them were pushed out by newer lines, its
   first one and how many lines it had in all ("older lines no longer kept"). Returns the lines printed */
int kw_print_card(FILE *f, const kw *k, const char *pci);
/* kernel lines the watch could not take since it began: the log overran it (the kernel wrote faster than it was read), a
   read error, a record or line too long. A reset may be among them, so a watch with lost lines is not a clean one
   (3.0 Codex review run 3 F8) */
long kw_lost(const kw *k);
void kw_close(kw *k);

/* one kernel line -> its kind (NULL = not a GPU reset line). Pure; the pattern table lives here. */
const char *kw_classify(const char *line, char *pci, size_t pn, char *detail, size_t dn);

#endif
