/* SPDX-License-Identifier: GPL-3.0-or-later */
/* explain.h - "Problems and errors" (SRS 3.1): the explanation list, the matcher and the log readers. Plain C, no GLib:
 * the command line (sysreport-search explain), the window's page (explain_gui.c), the report item [problems], the unit
 * test and the fuzz target all use the same code.
 *
 * In plain words: a log line goes in, and out comes what it means, whether it matters, what to do about it, which
 * device it names, the words used and where the explanation comes from - or "SRS does not know this line yet".
 *
 * THE LIST. data/explain/AREA.txt (one file per area), compiled into SRS by tools/gen_explain.py as explain_data.inc (the
 * files are the source; "make check-explain" fails when the .inc is older than them). One entry per block:
 *
 *     id: usb-descriptor-read-eproto            first line of every entry: a-z, 0-9 and '-'
 *     match: ^usb ([0-9]+-[0-9.]+): device ...  POSIX extended regex (regcomp), searched in the message part of a line
 *     parts: port=1                            optional: names for the regex's ( ) groups (1-19), used as {port} below;
 *                                              a line with two forms names one group per form, port=1/4: the first
 *                                              group that took part in the match is used
 *     source: kernel                           kernel | journal | any - where the line is printed
 *     level: worth-a-look                      harmless | worth-a-look | fix-soon | serious
 *     sample: usb 1-2: device descriptor ...   one or more real-shaped lines the entry must match (tests)
 *     checked: yes                             yes once its message text and explanation were checked against the
 *                                              source it names (each release's review checks them again), else no
 *     plain: ...                               then the explanation, in this order and no other:
 *     matters: ...                               plain, matters, detail, do (one per option, safest first),
 *     detail: ...                                device (optional), word (one per word), sources (one per source)
 *     do: ...
 *     device: usb-port {port}                  KIND VALUE [ITEM]: usb-port, pci, nvme or block, and SRS's item to open
 *     word: descriptor = the short ID card ...
 *     sources: https://... - what it is
 *
 * A line that starts with two spaces continues the field above it; '#' lines are comments. The loader is strict: an
 * unknown key, a field out of order, a missing field, a second id, a regex that does not compile or that uses a
 * backslash before a letter or digit (POSIX has no \d or \w: glibc reads "\d" as a plain "d") is an error, with the
 * file and the line.
 *
 * READ-ONLY. The readers open /dev/kmsg for reading, read srs-root's cached dmesg-raw.txt (with levels, 3.1) or
 * dmesg.txt (older caches, no levels) and run journalctl with a fixed
 * argument list (no shell); nothing is ever written, cleared or changed. With SRS_TESTING=1 they read made-up files
 * only (SRS_TEST_EXPLAIN_KMSG, SRS_TEST_EXPLAIN_JOURNAL, SRS_TEST_EXPLAIN_ROOT, SRS_TEST_EXPLAIN_SYS) and never this
 * PC's logs: no /dev/kmsg, no journalctl, no real root cache.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef EXPLAIN_H
#define EXPLAIN_H

#include <stddef.h>

enum { EX_HARMLESS, EX_LOOK, EX_SOON, EX_SERIOUS, EX_NLEVEL };
enum { EX_FROM_ANY, EX_FROM_KERNEL, EX_FROM_JOURNAL };   /* an entry's source; a line's origin is KERNEL or JOURNAL (or ANY: pasted) */

#define EX_MAXPARTS 8
#define EX_MAXGROUP 19           /* a part names a regex group 1-19 */
#define EX_PARTALT 4             /* a part may name up to this many groups, one per form of the line (port=1/4) */
#define EX_PARTLEN 256           /* a part's text with its end: a systemd unit name is at most 255 bytes. A part that is
                                    longer is left empty (shown as "?"), never cut: a cut name would name another unit
                                    or file in a command */
#define EX_MAXLINE 1024          /* a log line's message is matched up to this many bytes */

typedef struct {
    char *id, *match, *plain, *matters, *detail, *device;
    char **todo, **words, **sources, **samples;   /* NULL-ended lists */
    int ntodo, nwords, nsources, nsamples;
    char partname[EX_MAXPARTS][16];
    int partgroup[EX_MAXPARTS][EX_PARTALT], nparts;   /* groups of each part, 0 after the last */
    int source, level, checked;
    char file[64];
    int line;                    /* where the entry starts (file:line in messages) */
    void *re;                    /* regex_t */
} ex_entry;

typedef struct {
    ex_entry *e;
    int n, cap;
} ex_set;

/* ---- the list ---- */
/* read one entry file's text into set (file = its name in messages). 0 = ok, else -1 with err filled ("file:line: why") */
int ex_load_text(ex_set *set, const char *file, const char *text, char *err, size_t en);
/* the list compiled into SRS (explain_data.inc); NULL with err when it does not load (then SRS is broken: a test fails) */
const ex_set *ex_builtin(char *err, size_t en);
/* every *.txt of a folder (sysreport-search explain --data DIR: try entries before they are sent in) */
int ex_load_dir(ex_set *set, const char *dir, char *err, size_t en);
void ex_free(ex_set *set);
/* the checks of "make check-explain" on a loaded set: every sample matches its own entry and no other entry; ids
   unique; every source a link; no do: line puts a part into a command that changes something (sudo, chmod, modprobe,
   systemctl edit ...: parts come from log lines, which any local user can write to the journal). Writes one line per problem to out (may be NULL); returns the number of problems */
int ex_check(const ex_set *set, char *out, size_t on);

/* ---- matching ---- */
/* the message part of a log line as people paste it: drops a /dev/kmsg header "6,123,456,-;", a "<4>" level, a dmesg
   time "[   12.345678] ", a syslog or journalctl prefix "Nov 28 10:00:00 MYPC kernel: " or "2026-11-28T10:00:00+0000 MYPC
   systemd[1]: ", and a trailing line end. *origin (may be NULL) = EX_FROM_KERNEL when the prefix said "kernel:",
   EX_FROM_JOURNAL for another program's name, else EX_FROM_ANY. Writes at most n - 1 bytes (EX_MAXLINE is plenty) */
void ex_clean(const char *line, char *out, size_t n, int *origin);
/* the entry that explains msg (a cleaned message), or -1. origin EX_FROM_ANY matches entries of every source.
   parts (may be NULL, EX_MAXPARTS x EX_PARTLEN bytes): the named parts' texts, in the entry's part order ("" for a part
   whose groups did not take part in the match, or that is longer than EX_PARTLEN - 1 bytes) */
int ex_match(const ex_set *set, const char *msg, int origin, char parts[][EX_PARTLEN]);
/* text with {name} put in from parts (unknown names stay as they are), into out */
void ex_fill(const ex_entry *e, char parts[][EX_PARTLEN], const char *text, char *out, size_t n);

const char *ex_level_word(int level);    /* "Harmless", "Worth a look", "Fix soon", "Serious" */
const char *ex_level_key(int level);     /* "harmless", "worth-a-look", "fix-soon", "serious" */
const char *ex_prio_word(int prio);      /* syslog priority 0-7: "emergency" ... "debug"; -1 "no level" */

typedef struct {
    char kind[16], value[64], item[32];   /* "usb-port", "1-2", "usb-tree" */
    char what[160];                       /* "USB bus 1, port 2" */
    char now[200];                        /* "Now: Logitech USB Receiver (046d:c52b)" or "No working device there right now." */
} ex_device;

/* ---- the explanation, in the design's order ---- */
enum { EX_K_HEAD, EX_K_TEXT, EX_K_ITEM, EX_K_WORD, EX_K_SOURCE, EX_K_NOTE };
/* kind: a heading ("In plain words", "Does it matter? Worth a look", "Detail", "What you can do", "Which device is it?",
   "Words used", "Sources"), a paragraph, an option (n = 1, 2, ...), a word ("term = meaning"), a source, a note */
typedef void (*ex_emit_fn)(void *ctx, int kind, int n, const char *text);
/* entry k of set with its parts filled in; dev (may be NULL) = its device looked up, shown under "Which device is it?" */
void ex_explain(const ex_set *set, int k, char parts[][EX_PARTLEN], const ex_device *dev, ex_emit_fn emit, void *ctx);

/* ---- which device ---- */
/* the entry's device line with its parts filled in, looked up in /sys (read only); 0 = the entry names no device */
int ex_device_of(const ex_entry *e, char parts[][EX_PARTLEN], ex_device *d);

/* ---- the logs ---- */
enum { EX_P_BOOT, EX_P_PREV, EX_P_24H, EX_P_7D, EX_NPERIOD };
enum { EX_W_BOTH, EX_W_KERNEL, EX_W_SERVICES };

typedef struct {
    char *msg;                   /* the message part (cleaned) */
    int origin;                  /* EX_FROM_KERNEL or EX_FROM_JOURNAL (a service) */
    int prio;                    /* 0-7, -1 = the log gave none (srs-root's dmesg.txt) */
    int entry;                   /* index in the set, -1 = unknown */
    int count;
    long long first, last;       /* wall-clock seconds, 0 = not known */
    char unit[64];               /* the program or service ("kernel" for kernel lines) */
} ex_group;

typedef struct {
    ex_group *g;
    int n, cap;
    int hidden_harmless;         /* lines (not groups) of harmless entries left out */
    int lines;                   /* lines read in the period */
    char kernel_src[160];        /* where the kernel lines came from, in plain words */
    char journal_src[160];
    char note[600];              /* what could not be read and why, in plain words ("" = all read) */
} ex_report;

/* read the period's warnings and errors (read only), group repeats, match them. all = keep harmless lines too */
void ex_collect(const ex_set *set, int period, int which, int all, ex_report *r);
void ex_report_free(ex_report *r);
/* the report item [problems] (sec_os.c) in the window: the window sets this so the item never reads the logs on the GTK
   main loop. It returns this start-up's report (both sources, harmless hidden) read in a worker thread - owned by the
   window - or NULL after starting such a reading (the item shows "Reading ..." and is drawn again when it ends).
   Only called on the window's main thread, only when the item draws into the window. NULL (the default) = read there */
extern const ex_report *(*srs_problems_async)(void);
/* the same from given text (tests, fuzz): kmsg records ("prio,seq,usec,flags;message" lines) and journalctl -o json
   lines; boot_s = the start-up's wall-clock second. Either text may be NULL */
void ex_collect_text(const ex_set *set, const char *kmsg, const char *journal, long long boot_s, int which, int all, ex_report *r);
/* one journalctl -o json line into a log line: 1 = a line (msg, origin, prio, time, unit filled), 0 = none */
int ex_journal_line(const char *json, char *msg, size_t mn, int *origin, int *prio, long long *t_s, char *unit, size_t un);
/* one /dev/kmsg record: 1 = a line (continuation lines " KEY=value" are 0) */
int ex_kmsg_line(const char *rec, char *msg, size_t mn, int *prio, long long *t_us);

const char *ex_period_word(int period);   /* "this start-up", "the start-up before", "the last 24 hours", "the last 7 days" */

/* ---- sharing ---- */
/* extra masking for this page's copies and reports, on top of SRS's redaction: IPv4 and IPv6 addresses, the user's
   name and home folder (same length, X). In place */
void ex_redact_more(char *s);

#endif
