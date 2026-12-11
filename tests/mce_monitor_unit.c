/* tests/mce_monitor_unit.c - mce_monitor.c, the machine-check monitor (SRS 4.0, chain C task 5), on made-up kernel logs only:
 * fixture text and raw /dev/kmsg-style record files fed through the test hooks. The real /dev/kmsg is never opened.
 *
 *   dist/test/mce-monitor-unit        (make test-cpu-see runs it, from the source folder)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "mce_monitor.h"
#include "sec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

/* the report goes through sec_core.c's text output; its section registry is not part of this test */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static char dir[200];
static ct_core cores[8];

static void mkcores(void)   /* 8 cores of 2 threads: core i = CPUs i and i + 8 */
{
    int i;
    memset(cores, 0, sizeof cores);
    for (i = 0; i < 8; i++) { cores[i].index = i; cores[i].core_id = i; cores[i].l3 = 0; cores[i].ncpu = 2; cores[i].cpu[0] = i; cores[i].cpu[1] = i + 8; }
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    char *b;
    long n;
    if (!f) { printf("  FAIL  cannot read %s\n", path); fails++; exit(2); }
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { n = 0; }
    b[n] = 0;
    fclose(f);
    return b;
}

/* plain fixture text -> raw /dev/kmsg records ("6,SEQ,US,-;line"), '#' and empty lines dropped */
static char *to_records(const char *text, long long seq0)
{
    size_t cap = strlen(text) * 2 + 4096, o = 0;
    char *out = malloc(cap), *c = strdup(text), *l, *sv = NULL;
    out[0] = 0;
    long long seq = seq0;
    for (l = strtok_r(c, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) {
        if (!*l || *l == '#') continue;
        o += (size_t)snprintf(out + o, cap - o, "6,%lld,%lld,-;%s\n", seq, 1000000 + seq * 1000, l);
        seq++;
    }
    free(c);
    return out;
}

static void put(const char *path, const char *text, const char *mode)
{
    FILE *f = fopen(path, mode);
    if (f) { fputs(text, f); fclose(f); }
}

static char logp[300];
static void usehook(const char *text, long long seq0)   /* a fresh made-up log with these records */
{
    char *r = to_records(text, seq0);
    snprintf(logp, sizeof logp, "%s/kmsg.txt", dir);
    put(logp, r, "w");
    free(r);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CPUSEE_KMSG", logp, 1);
    unsetenv("SRS_TEST_CPUSEE_KMSG_EPERM");
    unsetenv("SRS_TEST_CPUSEE_KMSG_OVERRUN");
    unsetenv("SRS_TEST_CPUSEE_QUIET_MS");
}

static char *render(const mcm_counts *k)
{
    char *buf = NULL;
    size_t n = 0;
    srs_out o;
    FILE *f = open_memstream(&buf, &n);
    memset(&o, 0, sizeof o);
    so_text_init(&o, f);
    mcm_render(&o, k);
    fclose(f);
    return buf;
}

static int has(const char *t, const char *s) { return t && strstr(t, s) != NULL; }

#define MAXEV 4096
static const char *FIX[] = { "tests/fixtures/mce-amd-shared.txt", "tests/fixtures/mce-amd-zen4-decode.txt", "tests/fixtures/mce-zen4-mixed.txt",
                             "tests/fixtures/mce-zen4-burst.txt", "tests/fixtures/mce-zen4-odd.txt" };

static void t_mcm_same_as_parser(void)
{
    static mce_event a[MAXEV];
    static mcm_event b[MAXEV];
    size_t i;
    for (i = 0; i < sizeof FIX / sizeof *FIX; i++) {
        char *t = slurp(FIX[i]), msg[200];
        int na = mce_parse_text(t, a, MAXEV), nb = mcm_events(t, b, MAXEV), j, same = 1;
        for (j = 0; j < na && j < nb; j++)
            if (a[j].cpu != b[j].ev.cpu || a[j].bank != b[j].ev.bank || strcmp(a[j].what, b[j].ev.what)) same = 0;
        snprintf(msg, sizeof msg, "t_mcm_same_as_parser: %s: %d events, as many as the parser, same cpu / bank / what", FIX[i], na);
        CHECK(na > 0 && na == nb && same, msg);
        free(t);
    }
}

static void t_mcm_kinds(void)
{
    static mcm_event e[MAXEV];
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt"), *tb = slurp("tests/fixtures/mce-zen4-burst.txt");
    int n = mcm_events(t, e, MAXEV), i, corr = 0, uod = 0, unc = 0, def = 0, und = 0;
    mcm_counts k;
    ct_core c[8];
    char *r;
    memcpy(c, cores, sizeof c);
    for (i = 0; i < n; i++) {
        corr += e[i].kind == MCM_CORRECTED; uod += e[i].kind == MCM_UNCORR_OR_DEFERRED;
        unc += e[i].kind == MCM_UNCORRECTED; def += e[i].kind == MCM_DEFERRED; und += e[i].kind == MCM_UNDECODED;
    }
    CHECK(n == 8, "t_mcm_kinds: the mixed fixture has 8 events");
    CHECK(corr == 5, "t_mcm_kinds: the corrected blocks are MCM_CORRECTED (5)");
    CHECK(e[3].ev.cpu == 1 && e[3].kind == MCM_UNCORR_OR_DEFERRED, "t_mcm_kinds: the deferred block is MCM_UNCORR_OR_DEFERRED");
    CHECK(e[4].ev.cpu == 4 && e[4].kind == MCM_UNCORR_OR_DEFERRED, "t_mcm_kinds: the uncorrected block is MCM_UNCORR_OR_DEFERRED");
    CHECK(uod == 2 && unc == 0 && def == 0, "t_mcm_kinds: MCM_UNCORRECTED and MCM_DEFERRED are 0 until B's member exists");
    CHECK(und == 1 && e[7].kind == MCM_UNDECODED, "t_mcm_kinds: the untied header is MCM_UNDECODED");
    memset(&k, 0, sizeof k); k.checked = 1;
    mcm_count(&k, c, 8, e, n);
    r = render(&k);
    CHECK(has(r, "counted with uncorrected ones"), "t_mcm_kinds: the render carries the \"counted with uncorrected ones\" note");
    free(r);
    n = mcm_events(tb, e, MAXEV);
    CHECK(n == 5 && e[4].kind == MCM_UNDECODED && e[3].kind == MCM_UNCORR_OR_DEFERRED, "t_mcm_kinds: the burst's unmatched header is MCM_UNDECODED, its blocks keep their kinds");
    free(t); free(tb);
}

static void t_mcm_odd_blocks(void)
{
    static mce_event a[MAXEV];
    static mcm_event b[MAXEV];
    char *t = slurp("tests/fixtures/mce-zen4-odd.txt");
    int na = mce_parse_text(t, a, MAXEV), nb = mcm_events(t, b, MAXEV), i, ok = 1, cpu = 1;
    for (i = 0; i < na && i < nb; i++) {
        int want = a[i].corrected ? MCM_CORRECTED : MCM_UNCORR_OR_DEFERRED;
        if (b[i].kind != want) ok = 0;
        if (b[i].ev.cpu != a[i].cpu) cpu = 0;
    }
    CHECK(na == 4 && nb == 4, "t_mcm_odd_blocks: 4 events (two undecoded-form blocks, one class line over two CPU lines)");
    CHECK(ok, "t_mcm_odd_blocks: every kind is what its own ev.corrected gives");
    CHECK(cpu, "t_mcm_odd_blocks: no core shifts: each cpu is what mce_parse_text gives");
    CHECK(b[0].kind == MCM_CORRECTED && b[1].kind == MCM_UNCORR_OR_DEFERRED && b[2].kind == MCM_CORRECTED && b[3].kind == MCM_CORRECTED,
          "t_mcm_odd_blocks: corrected, not corrected, then the one class line's two blocks both corrected");
    free(t);
}

static void t_mcm_counts(void)
{
    static mcm_event e[MAXEV];
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt");
    int n = mcm_events(t, e, MAXEV);
    mcm_counts k;
    memset(&k, 0, sizeof k);
    mcm_count(&k, cores, 8, e, n);
    CHECK(k.total.corrected == 5 && k.total.uncorr_or_deferred == 2 && k.total.undecoded == 1 && k.total.uncorrected == 0 && k.total.deferred == 0,
          "t_mcm_counts: total 5 corrected, 2 uncorrected or deferred, 1 not decoded");
    CHECK(k.shared.corrected == 2 && k.shared.undecoded == 1 && k.shared.uncorr_or_deferred == 0,
          "t_mcm_counts: L3 and UMC (2 corrected) go to shared, the untied header counts once in shared");
    CHECK(k.ncore == 4 && k.core[0] == 1 && k.core[1] == 2 && k.core[2] == 3 && k.core[3] == 4, "t_mcm_counts: cores 1, 2, 3, 4 in order");
    CHECK(k.per_core[0].uncorr_or_deferred == 1 && k.per_core[0].corrected == 0, "t_mcm_counts: core 1: the deferred block");
    CHECK(k.per_core[1].corrected == 1 && k.per_core[2].corrected == 2 && k.per_core[2].uncorr_or_deferred == 0, "t_mcm_counts: core 2 one corrected, core 3 two corrected");
    CHECK(k.per_core[3].uncorr_or_deferred == 1 && k.per_core[3].corrected == 0, "t_mcm_counts: core 4: the uncorrected block");
    CHECK(k.nbank == 5 && k.bank[0] == 0 && k.bank[1] == 3 && k.bank[2] == 4 && k.bank[3] == 5 && k.bank[4] == 16, "t_mcm_counts: banks 0, 3, 4, 5, 16 in order");
    CHECK(!strcmp(k.what[1], "Decode Unit") && k.per_bank[1].corrected == 2 && k.per_bank[1].uncorr_or_deferred == 1, "t_mcm_counts: bank 3 (Decode Unit): 2 corrected, 1 uncorrected or deferred");
    CHECK(!strcmp(k.what[4], "Unified Memory Controller") && k.per_bank[4].corrected == 1, "t_mcm_counts: bank 16 (Unified Memory Controller): 1 corrected");
    CHECK(k.nlast == 8 && k.last[0].kind == MCM_UNDECODED && k.last[7].ev.cpu == 3, "t_mcm_counts: last[] newest first");
    CHECK(k.last[6].ev.cpu == 3 && k.last[6].core == 3 && k.last[5].core == 2 && k.last[1].core == -1, "t_mcm_counts: last[] carries the Core N of each event (-1 for a shared unit)");
    mcm_count(&k, cores, 8, e, n);
    CHECK(k.total.corrected == 5 && k.nbank == 5, "t_mcm_counts: counting again starts from scratch (no growth)");
    free(t);
}

static void t_mcm_no_double(void)
{
    static mcm_event e[MAXEV];
    char *t = slurp("tests/fixtures/mce-zen4-burst.txt"), *rec, *c, *l;
    mcm_counts want, got;
    mcm *m;
    int n = mcm_events(t, e, MAXEV), polls = 0;
    memset(&want, 0, sizeof want);
    mcm_count(&want, cores, 8, e, n);
    usehook("", 0);
    setenv("SRS_TEST_CPUSEE_QUIET_MS", "0", 1);
    m = mcm_open(cores, 8, &got);
    CHECK(m && got.checked && got.total.corrected == 0 && got.total.undecoded == 0, "t_mcm_no_double: an empty log opens with nothing counted");
    rec = to_records(t, 0);
    for (c = rec; (l = strchr(c, '\n')); c = l + 1) {   /* one record at a time, a poll after each */
        char one[600];
        snprintf(one, sizeof one, "%.*s\n", (int)(l - c), c);
        put(logp, one, "a");
        mcm_poll(m, &got); polls++;
    }
    CHECK(polls > 8, "t_mcm_no_double: polled after every line of the burst");
    CHECK(got.total.corrected == want.total.corrected && got.total.uncorr_or_deferred == want.total.uncorr_or_deferred &&
          got.total.undecoded == want.total.undecoded && got.shared.corrected == want.shared.corrected,
          "t_mcm_no_double: the totals equal one parse of the whole file");
    CHECK(got.total.corrected + got.total.uncorr_or_deferred + got.total.undecoded == 5, "t_mcm_no_double: 4 blocks + 1 untied header = 5, none counted twice");
    CHECK(got.ncore == want.ncore && got.nbank == want.nbank, "t_mcm_no_double: the same cores and banks");
    mcm_close(m);
    free(rec); free(t);
    unsetenv("SRS_TEST_CPUSEE_QUIET_MS");
}

static void t_mcm_quiet_time(void)   /* with the real 1 s quiet time the counts are rebuilt only after the log has been quiet */
{
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt"), *rec, *half;
    mcm_counts k;
    mcm *m;
    int more;
    struct timespec ts = { 1, 150000000 };
    usehook(t, 0);
    rec = to_records(t, 0);
    half = strdup(rec);
    { char *p = half; int lines = 0; while (*p && lines < 14) { if (*p == '\n') lines++; p++; } *p = 0; }   /* the first 14 records */
    put(logp, half, "w");
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.checked, "t_mcm_quiet_time: opens");
    { int before = k.total.corrected + k.total.uncorr_or_deferred + k.total.undecoded;
      put(logp, rec + strlen(half), "a");
      more = mcm_poll(m, &k);
      CHECK(more == 0 && k.total.corrected + k.total.uncorr_or_deferred + k.total.undecoded == before, "t_mcm_quiet_time: new lines just read, the log not quiet yet: counts unchanged");
      nanosleep(&ts, NULL);
      more = mcm_poll(m, &k);
      CHECK(more > 0 && k.total.corrected + k.total.uncorr_or_deferred + k.total.undecoded == 8, "t_mcm_quiet_time: after 1 s of quiet the counts are rebuilt (8) and poll says how many more"); }
    mcm_close(m);
    free(half); free(rec); free(t);
}

static void t_mcm_since_boot(void)
{
    char *t = slurp("tests/fixtures/mce-zen4-burst.txt"), *three, *p;
    mcm_counts k;
    mcm *m;
    char *r;
    int blocks = 0;
    three = strdup(t);
    for (p = three; *p; p++) if (!strncmp(p, "[Hardware Error]: Corrected error", 33) || !strncmp(p, "[Hardware Error]: Uncorrected", 29)) { if (++blocks == 4) { *p = 0; break; } }
    usehook(three, 0);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.checked && !k.wrapped, "t_mcm_since_boot: opens, not wrapped");
    CHECK(k.total.corrected + k.total.uncorr_or_deferred + k.total.undecoded >= 3, "t_mcm_since_boot: the events already in the log are counted at open");
    r = render(&k);
    CHECK(has(r, "since boot"), "t_mcm_since_boot: the render says since boot");
    free(r);
    mcm_close(m);
    free(three); free(t);
}

static void t_mcm_wrapped(void)
{
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt"), *r;
    mcm_counts k;
    mcm *m;
    usehook(t, 1234);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.checked && k.wrapped == 1, "t_mcm_wrapped: a first record with sequence 1234 gives wrapped 1");
    r = render(&k);
    CHECK(has(r, "since the oldest kernel line still kept") && !has(r, "since boot"), "t_mcm_wrapped: the render says \"since the oldest kernel line still kept\", never \"since boot\"");
    free(r); mcm_close(m);
    put(logp, "", "w");
    usehook("[Hardware Error]: Corrected error, no action required.\n", 1234);
    m = mcm_open(cores, 8, &k);
    r = render(&k);
    CHECK(k.wrapped == 1 && !has(r, "since boot"), "t_mcm_wrapped: a wrapped log with nothing in it never reads as since boot or clean");
    free(r); mcm_close(m);
    usehook(t, 0);
    m = mcm_open(cores, 8, &k);
    CHECK(k.wrapped == 0, "t_mcm_wrapped: sequence 0 first: not wrapped");
    mcm_close(m);
    free(t);
}

/* 4.0.1 (owner note n4): a wrapped kernel log is completed from the systemd journal - only with MCM_OPEN_JOURNAL, only through the
   test's stand-in program (never the real journalctl), only the journal's lines older than the kernel log's oldest kept line (no line
   counted twice), and "since boot" only when the journal reaches back to the boot's first line; otherwise wrapped stays and why says why */
static int tot(const mcm_counts *k) { return k->total.corrected + k->total.uncorr_or_deferred + k->total.uncorrected + k->total.deferred + k->total.undecoded; }
static char jpath[300], jctl[300], jargs[300];
/* the made-up journal: a first line at time 0 (if boot0), the fixture's lines at 0.1 s + i ms (older than the kernel log's oldest
   record, 2.234 s), and (if overlap) the same lines again at the kernel log's own times (what the kernel log still holds) */
static void mkjournal(const char *text, int boot0, int overlap)
{
    FILE *f = fopen(jpath, "w");
    char *c = strdup(text), *l, *sv = NULL;
    long long i = 0;
    if (!f) { free(c); return; }
    if (boot0) fputs("{\"MESSAGE\":\"Linux version 0.0 (made up)\",\"PRIORITY\":\"5\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"0\"}\n", f);
    for (l = strtok_r(c, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) {
        if (!*l || *l == '#') continue;
        fprintf(f, "{\"MESSAGE\":\"%s\",\"PRIORITY\":\"4\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"%lld\"}\n", l, 100000 + i * 1000);
        if (overlap) fprintf(f, "{\"MESSAGE\":\"%s\",\"PRIORITY\":\"4\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"%lld\"}\n", l, 1000000 + (1234 + i) * 1000);
        i++;
    }
    free(c);
    fclose(f);
}
static void standin(const char *body)   /* the stand-in journalctl: writes its arguments down, then body */
{
    char t[1200];
    FILE *f;
    snprintf(t, sizeof t, "#!/bin/sh\nprintf '%%s\\n' \"$*\" >> '%s'\n%s\n", jargs, body);
    if ((f = fopen(jctl, "w"))) { fputs(t, f); fclose(f); }
    chmod(jctl, 0755);
    unlink(jargs);
    setenv("SRS_TEST_CPUSEE_JOURNALCTL", jctl, 1);
}
static void t_mcm_journal(void)
{
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt"), *r, cat[400], *a;
    mcm_counts k;
    mcm *m;
    int base;
    snprintf(jpath, sizeof jpath, "%s/journal.json", dir);
    snprintf(jctl, sizeof jctl, "%s/journalctl-standin.sh", dir);
    snprintf(jargs, sizeof jargs, "%s/journalctl.args", dir);
    snprintf(cat, sizeof cat, "exec cat '%s'", jpath);
    usehook(t, 0);   /* the whole log: the counts to compare with */
    m = mcm_open(cores, 8, &k); base = tot(&k); mcm_close(m);
    CHECK(base >= 4, "t_mcm_journal: the fixture has machine checks");

    /* not wrapped: the journal is never asked */
    standin(cat);
    mkjournal(t, 1, 1);
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 0 && k.journal == 0 && access(jargs, F_OK) != 0, "t_mcm_journal: a log that has not wrapped: the journal is not read");
    mcm_close(m);

    /* wrapped, the journal reaches back to the boot and up to the kernel log: since boot, each line once */
    usehook(t, 1234);
    m = mcm_open(cores, 8, &k);
    CHECK(k.wrapped == 1 && k.journal == 0 && access(jargs, F_OK) != 0, "t_mcm_journal: mcm_open (no MCM_OPEN_JOURNAL, the CPU checks): wrapped, the journal is not read");
    mcm_close(m);
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(m && k.checked && k.wrapped == 0 && k.journal == 1 && !k.journal_why[0], "t_mcm_journal: wrapped + a journal from the boot's first line: journal 1, wrapped 0");
    CHECK(tot(&k) == 2 * base, "t_mcm_journal: the journal's older copy and the kernel log's lines are both counted, the overlap once (2 x, not 3 x)");
    a = access(jargs, F_OK) == 0 ? slurp(jargs) : strdup("");
    CHECK(has(a, "-k -b 0 -o json --no-pager -q --output-fields=MESSAGE,PRIORITY,_SOURCE_MONOTONIC_TIMESTAMP"), "t_mcm_journal: journalctl -k -b 0 -o json (this boot's kernel lines, read only)");
    free(a);
    r = render(&k);
    CHECK(has(r, "since boot (the kernel log has wrapped, so its earlier lines were read from the systemd journal)") && !has(r, "oldest kernel line still kept"),
          "t_mcm_journal: the page says since boot and which source (the kernel log, and the journal for its earlier lines)");
    free(r);
    mcm_close(m);

    /* a journal without the older lines' machine checks but from the boot: since boot, the kernel log's own counts */
    put(jpath, "{\"MESSAGE\":\"Linux version 0.0\",\"PRIORITY\":\"5\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"0\"}\n"
               "{\"MESSAGE\":\"a later line\",\"PRIORITY\":\"6\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"9000000\"}\n", "w");
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.journal == 1 && k.wrapped == 0 && tot(&k) == base, "t_mcm_journal: nothing older in the journal: since boot, the kernel log's counts");
    mcm_close(m);
    usehook("nothing to see here\n", 1234);
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    r = render(&k);
    CHECK(k.journal == 1 && tot(&k) == 0 && has(r, "no machine-check errors since boot (in the kernel log and the systemd journal)"),
          "t_mcm_journal: no machine checks anywhere: the clean line names both sources");
    free(r); mcm_close(m);
    usehook(t, 1234);

    /* the journal cannot fill the gap: wrapped stays, the reason is said, never "since boot" */
    standin("exit 0");   /* a user outside the systemd-journal group: no kernel lines at all */
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    r = render(&k);
    CHECK(k.wrapped == 1 && k.journal == 0 && has(k.journal_why, "systemd-journal") && has(r, "since the oldest kernel line still kept") &&
          has(r, "systemd-journal") && !has(r, "since boot"), "t_mcm_journal: no readable journal: still since the oldest kept line, and why (the systemd-journal group)");
    CHECK(tot(&k) == base, "t_mcm_journal: ... the kernel log's own counts");
    free(r); mcm_close(m);
    standin(cat);
    mkjournal(t, 0, 1);   /* the journal starts later than the boot too */
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 1 && k.journal == 0 && has(k.journal_why, "does not reach back to the start of this boot") && tot(&k) == base,
          "t_mcm_journal: a journal that starts after the boot: not used, wrapped, why");
    mcm_close(m);
    put(jpath, "{\"MESSAGE\":\"Linux version 0.0\",\"PRIORITY\":\"5\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"0\"}\n"
               "{\"MESSAGE\":\"an early line\",\"PRIORITY\":\"6\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"5000\"}\n", "w");
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 1 && has(k.journal_why, "does not reach the kernel log's oldest line"), "t_mcm_journal: a journal that ends before the kernel log's oldest line: not used");
    mcm_close(m);
    /* fix round 1 (M-7): lines that are not JSON, a JSON line with no MESSAGE and a line over 1 MB are skipped; the rest still fills */
    {   /* the junk first, then a good journal */
        char *good;
        mkjournal(t, 1, 1);
        good = slurp(jpath);
        {
            FILE *f = fopen(jpath, "w");
            int q;
            if (f) {
                fputs("not json at all\n{\"PRIORITY\":\"6\"}\n{broken\n{\"MESSAGE\":\"", f);
                for (q = 0; q < (3 << 19); q++) fputc('x', f);
                fputs("\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"1\"}\n", f);
                fputs(good, f);
                fclose(f);
            }
        }
        free(good);
        m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
        CHECK(k.journal == 1 && k.wrapped == 0 && tot(&k) == 2 * base, "t_mcm_journal: (M-7) not-JSON lines, a line with no MESSAGE and a 1.5 MB line are skipped; the rest still fills");
        mcm_close(m);
    }
    /* an untimed machine-check line cannot be placed: not filled */
    put(jpath, "{\"MESSAGE\":\"Linux version 0.0\",\"PRIORITY\":\"5\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"0\"}\n"
               "{\"MESSAGE\":\"[Hardware Error]: Corrected error, no action required.\",\"PRIORITY\":\"4\"}\n"
               "{\"MESSAGE\":\"a later line\",\"PRIORITY\":\"6\",\"_SOURCE_MONOTONIC_TIMESTAMP\":\"9000000\"}\n", "w");
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 1 && has(k.journal_why, "no kernel time stamp"), "t_mcm_journal: (M-7) a machine-check line without a time stamp: not filled, said");
    mcm_close(m);
    /* (M-1) the child gets a small fixed environment: no colours, no pager, the C locale, none of ours */
    {
        char body[700], envf[320], *e;
        snprintf(envf, sizeof envf, "%s/journalctl.env", dir);
        snprintf(body, sizeof body, "env > '%s'\nexec cat '%s'", envf, jpath);
        mkjournal(t, 1, 1);
        standin(body);
        setenv("SYSTEMD_COLORS", "1", 1);
        m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
        unsetenv("SYSTEMD_COLORS");
        e = access(envf, F_OK) == 0 ? slurp(envf) : strdup("");
        CHECK(k.journal == 1 && has(e, "SYSTEMD_COLORS=0") && has(e, "LC_ALL=C") && has(e, "SYSTEMD_PAGER=") && !has(e, "SRS_TESTING") && !has(e, "SYSTEMD_COLORS=1"),
              "t_mcm_journal: (M-1) journalctl runs with SYSTEMD_COLORS=0, LC_ALL=C, no pager and none of the caller's environment");
        free(e);
        mcm_close(m);
    }
    /* (I-1 of the review, I-3) output closed, then the child lingers: the whole run is still bounded by the time limit */
    {
        char body[500];
        time_t t0;
        mkjournal(t, 1, 1);
        snprintf(body, sizeof body, "cat '%s'\nexec 1>&-\nexec sleep 6", jpath);
        standin(body);
        setenv("SRS_TEST_CPUSEE_JOURNAL_SECS", "1", 1);
        t0 = time(NULL);
        m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
        CHECK(time(NULL) - t0 < 4 && k.wrapped == 1 && has(k.journal_why, "longer than 1 s"), "t_mcm_journal: (I-3) a journalctl that closes its output and lingers is stopped at the time limit (not waited for)");
        mcm_close(m);
        unsetenv("SRS_TEST_CPUSEE_JOURNAL_SECS");
    }
    /* more than 64 MB: stopped, not filled */
    {
        char body[500];
        snprintf(body, sizeof body, "exec head -c 70000000 /dev/zero");
        standin(body);
        m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
        CHECK(k.wrapped == 1 && has(k.journal_why, "more than 64 MB"), "t_mcm_journal: (M-7) more than 64 MB of journal: stopped, not filled, said");
        mcm_close(m);
    }
    /* (I-2) the two-part use a window makes: open without the journal, read it on another thread, apply it */
    {
        mcm_jr *jr;
        standin(cat);
        mkjournal(t, 1, 1);
        m = mcm_open(cores, 8, &k);
        CHECK(mcm_wants_journal(m) && mcm_first_us(m) == 1000000 + 1234 * 1000, "t_mcm_journal: (I-2) mcm_wants_journal on a wrapped log; mcm_first_us is its oldest record's time");
        jr = mcm_journal_read(mcm_first_us(m));
        CHECK(mcm_journal_apply(m, jr, &k) == 1 && k.journal == 1 && k.wrapped == 0 && tot(&k) == 2 * base && !mcm_wants_journal(m),
              "t_mcm_journal: (I-2) read, then applied: the same counts as mcm_open_opts, and it is not asked again");
        mcm_poll(m, &k);
        CHECK(k.journal == 1 && tot(&k) == 2 * base, "t_mcm_journal: (I-2) ... and a later poll keeps them");
        mcm_close(m);
        standin("exit 0");
        m = mcm_open(cores, 8, &k);
        CHECK(mcm_journal_apply(m, mcm_journal_read(mcm_first_us(m)), &k) == 0 && k.wrapped == 1 && has(k.journal_why, "systemd-journal") && tot(&k) == base,
              "t_mcm_journal: (I-2) a journal that cannot fill: applied as the reason, the kernel log's counts");
        mcm_close(m);
        k.journal_pending = 1;
        {
            char *r = render(&k);
            CHECK(has(r, "being read from the systemd journal") && !has(r, "since boot"), "t_mcm_journal: (I-2) while the journal is read: \"for now\", never since boot");
            free(r);
        }
    }
    /* (re-review N-1) a reading that did not happen (no thread): the kernel log's counts, and that reason */
    standin(cat);
    mkjournal(t, 1, 1);
    m = mcm_open(cores, 8, &k);
    CHECK(mcm_journal_apply(m, mcm_journal_not_read("no worker thread could be started to read the systemd journal"), &k) == 0 && k.wrapped == 1 &&
          tot(&k) == base && has(k.journal_why, "no worker thread") && !has(k.journal_why, "out of memory"),
          "t_mcm_journal: (N-1) no thread to read the journal: the kernel log's counts and \"no worker thread\", not \"out of memory\"");
    mcm_close(m);
    /* (re-review N-3) the caller's standard input closed while journalctl is started: it still gets 0 (/dev/null), 1 (the pipe) and 2 */
    {
        char body[500];
        int saved;
        mcm_jr *jr;
        snprintf(body, sizeof body, "[ -r /dev/stdin ] && [ -w /dev/stderr ] || exit 3\nread x < /dev/stdin\nexec cat '%s'", jpath);
        standin(body);
        mkjournal(t, 1, 1);
        m = mcm_open(cores, 8, &k);
        fflush(stdout);
        saved = dup(0);
        close(0);
        jr = mcm_journal_read(mcm_first_us(m));   /* (the pipe's read end takes fd 0 here) */
        dup2(saved, 0); close(saved);
        CHECK(mcm_journal_apply(m, jr, &k) == 1 && k.journal == 1, "t_mcm_journal: (N-3) with the caller's fd 0 closed, journalctl still has stdin (/dev/null) and stderr: filled");
        mcm_close(m);
    }
    standin("exit 127");
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 1 && has(k.journal_why, "no journalctl"), "t_mcm_journal: no journalctl: wrapped, said");
    mcm_close(m);
    standin("exec sleep 5");
    setenv("SRS_TEST_CPUSEE_JOURNAL_SECS", "1", 1);
    {
        time_t t0 = time(NULL);
        m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
        CHECK(k.wrapped == 1 && has(k.journal_why, "longer than 1 s") && time(NULL) - t0 < 4, "t_mcm_journal: a journal that does not answer: stopped after the time limit, wrapped, said");
        mcm_close(m);
    }
    unsetenv("SRS_TEST_CPUSEE_JOURNAL_SECS");
    unsetenv("SRS_TEST_CPUSEE_JOURNALCTL");
    m = mcm_open_opts(cores, 8, &k, MCM_OPEN_JOURNAL);
    CHECK(k.wrapped == 1 && has(k.journal_why, "test mode"), "t_mcm_journal: test mode without the stand-in: the real journal is never read");
    mcm_close(m);
    free(t);
}

static void t_mcm_restricted(void)
{
    mcm_counts k;
    char *r;
    mcm *m;
    usehook("", 0);
    setenv("SRS_TEST_CPUSEE_KMSG_EPERM", "1", 1);
    m = mcm_open(cores, 8, &k);
    CHECK(m == NULL && k.checked == 0 && has(k.why, "kernel log cannot be read by this user"), "t_mcm_restricted: EPERM gives checked 0 and the why");
    r = render(&k);
    CHECK(has(r, "not checked") || has(r, "Not checked"), "t_mcm_restricted: the render says not checked");
    CHECK(!has(r, "0 errors") && !has(r, "No machine") && !has(r, "none") && !has(r, "since boot"), "t_mcm_restricted: it never prints 0 errors, none or since boot");
    free(r);
    unsetenv("SRS_TEST_CPUSEE_KMSG_EPERM");
    unsetenv("SRS_TESTING"); unsetenv("SRS_TEST_CPUSEE_KMSG");
    setenv("SRS_TESTING", "1", 1);
    m = mcm_open(cores, 8, &k);
    CHECK(m == NULL && k.checked == 0 && has(k.why, "test mode"), "t_mcm_restricted: test mode without the hook never reads the real kernel log");
}

static void t_mcm_lost(void)
{
    char *t = slurp("tests/fixtures/mce-zen4-mixed.txt"), *r;
    mcm_counts k;
    mcm *m;
    usehook(t, 0);
    setenv("SRS_TEST_CPUSEE_KMSG_OVERRUN", "1", 1);
    m = mcm_open(cores, 8, &k);
    mcm_poll(m, &k);
    CHECK(m && k.checked && k.lost == 1, "t_mcm_lost: the overrun hook gives lost 1");
    r = render(&k);
    CHECK(has(r, "some kernel lines were lost: errors may have been missed"), "t_mcm_lost: the render says some kernel lines were lost: errors may have been missed");
    free(r); mcm_close(m);
    usehook("", 0);
    setenv("SRS_TEST_CPUSEE_KMSG_OVERRUN", "1", 1);
    m = mcm_open(cores, 8, &k);
    r = render(&k);
    CHECK(has(r, "may have been missed") && !has(r, "none logged") && !has(r, "0 errors"), "t_mcm_lost: even with no machine check seen, a lost log is not called clean");
    free(r); mcm_close(m);
    free(t);
}

static void t_mcm_last_order(void)
{
    char big[20000], *p = big;
    int i;
    mcm_counts k;
    mcm *m;
    *p = 0;
    for (i = 0; i < 20; i++)
        p += sprintf(p, "[Hardware Error]: Corrected error, no action required.\n[Hardware Error]: CPU:%d (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n[Hardware Error]: Decode Unit Ext. Error Code: 1\n", i % 16);
    usehook(big, 0);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.nlast == MCM_LAST, "t_mcm_last_order: 20 events keep 16");
    CHECK(k.last[0].ev.cpu == 19 % 16 && k.last[15].ev.cpu == 4 % 16, "t_mcm_last_order: the newest first (the 20th, CPU 3, then back to the 5th, CPU 4)");
    CHECK(k.total.corrected == 20, "t_mcm_last_order: all 20 still counted");
    mcm_close(m);
}

static void t_mcm_trimmed(void)
{
    size_t cap = 20300 * 160;
    char *big = malloc(cap), *p = big, *r;
    int i;
    mcm_counts k;
    mcm *m;
    for (i = 0; i < 10050; i++)   /* 20100 machine-check lines */
        p += sprintf(p, "[Hardware Error]: Corrected error, no action required.\n[Hardware Error]: CPU:%d (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n", i % 16);
    usehook(big, 0);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.checked && k.trimmed == 1, "t_mcm_trimmed: more than 20000 kept lines gives trimmed 1");
    CHECK(k.total.corrected == MCM_KEEP_LINES / 2, "t_mcm_trimmed: only the newest 20000 lines are counted (10000 blocks)");
    r = render(&k);
    CHECK(has(r, "counts from the newest lines only") && !has(r, "since boot"), "t_mcm_trimmed: the render says counts from the newest lines only, not since boot");
    free(r); mcm_close(m);
    p = big;   /* 30000 other kernel lines and one block: nothing kept but the block, not trimmed */
    for (i = 0; i < 30000 && (size_t)(p - big) < cap - 400; i++) p += sprintf(p, "usb 1-1: new full-speed USB device number %d using xhci_hcd\n", i);
    p += sprintf(p, "[Hardware Error]: Corrected error, no action required.\n[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n");
    usehook(big, 0);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.trimmed == 0 && k.total.corrected == 1, "t_mcm_trimmed: lines that are not machine checks are not kept and do not trim");
    mcm_close(m);
    free(big);
}

static void t_mcm_render_clean(void)
{
    mcm_counts k;
    mcm *m;
    char *r, line[300];
    usehook("usb 1-1: nothing\n", 0);
    m = mcm_open(cores, 8, &k);
    r = render(&k);
    CHECK(k.checked && has(r, "since boot") && (has(r, "No machine-check errors") || has(r, "no machine-check errors")), "t_mcm_render_clean: a fully read log with none says so, since boot");
    free(r); mcm_close(m);
    usehook("[Hardware Error]: Corrected error, no action required.\n[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n[Hardware Error]: Decode Unit Ext. Error Code: 1\n", 0);
    m = mcm_open(cores, 8, &k);
    mcm_line(&k.last[0], line, sizeof line);
    CHECK(!strncmp(line, "Core 3: corrected error in the Decode Unit (bank 3) - ", 54), "t_mcm_render_clean: mcm_line starts \"Core 3: corrected error in the Decode Unit (bank 3) - \"");
    r = render(&k);
    CHECK(has(r, "Core 3") && has(r, "Bank 3") && has(r, "Decode Unit") && has(r, line), "t_mcm_render_clean: the page has the core, the bank, the unit and the plain-English line");
    free(r); mcm_close(m);
}

static void t_mcm_read_error(void)   /* M1: a read() error that is not EAGAIN / EPIPE / EINTR is not "end of log" */
{
    mcm_counts k;
    mcm *m;
    char *r;
    usehook("usb 1-1: nothing\n", 0);
    setenv("SRS_TEST_CPUSEE_KMSG_EIO", "1", 1);
    m = mcm_open(cores, 8, &k);
    CHECK(m && k.checked && k.lost >= 1, "t_mcm_read_error: an EIO from read() counts as lost lines");
    r = render(&k);
    CHECK(has(r, "could not be read to the end") && has(r, "errors may have been missed"), "t_mcm_read_error: the render says the log was not read to the end");
    CHECK(!has(r, "no machine-check errors") && !has(r, "none logged"), "t_mcm_read_error: and never reads as clean");
    free(r); mcm_close(m);
    unsetenv("SRS_TEST_CPUSEE_KMSG_EIO");
}

static void t_mcm_stale_cap(void)   /* M2: lines arriving under the quiet time apart still rebuild at the staleness cap */
{
    char *t = slurp("tests/fixtures/mce-zen4-burst.txt"), *rec;
    mcm_counts k;
    mcm *m;
    struct timespec ts = { 0, 200000000 };
    int i;
    usehook("", 0);
    setenv("SRS_TEST_CPUSEE_QUIET_MS", "100000", 1);   /* the log never goes quiet */
    setenv("SRS_TEST_CPUSEE_STALE_MS", "500", 1);
    m = mcm_open(cores, 8, &k);
    rec = to_records(t, 0);
    put(logp, rec, "a");
    mcm_poll(m, &k);
    CHECK(k.total.corrected == 0, "t_mcm_stale_cap: new lines, not quiet, not stale yet: counts unchanged");
    for (i = 0; i < 5; i++) {   /* a steady trickle of lines for 1 s */
        nanosleep(&ts, NULL);
        put(logp, "6,9000,1,-;mce: [Hardware Error]: Machine check events logged\n", "a");
        mcm_poll(m, &k);
    }
    CHECK(k.total.corrected >= 3, "t_mcm_stale_cap: after the staleness cap the counts are rebuilt although the log never went quiet");
    mcm_close(m);
    free(rec); free(t);
    unsetenv("SRS_TEST_CPUSEE_QUIET_MS"); unsetenv("SRS_TEST_CPUSEE_STALE_MS");
}

static void t_mcm_zero_row(void)   /* M5: a zero count on a partial log is not shown as an all-clear */
{
    mcm_counts k;
    mcm *m;
    char *r, line[200] = "";
    char *p;
    usehook("[Hardware Error]: Uncorrected, software containable error.\n[Hardware Error]: CPU:4 (19:61:2) MC3_STATUS[-|UE|MiscV|-|PCC|-|SyndV|-|-|-]: 0xb820000000010150\n[Hardware Error]: Decode Unit Ext. Error Code: 1\n", 1234);
    m = mcm_open(cores, 8, &k);
    r = render(&k);
    p = strstr(r, "Corrected errors");
    if (p) snprintf(line, sizeof line, "%.*s", (int)strcspn(p, "\n"), p);
    CHECK(p && has(line, "lines that were read") && !has(line, "the hardware fixed it"), "t_mcm_zero_row: a wrapped log's 0 corrected row carries the caveat, not \"the hardware fixed it\"");
    free(r); mcm_close(m);
    usehook("[Hardware Error]: Uncorrected, software containable error.\n[Hardware Error]: CPU:4 (19:61:2) MC3_STATUS[-|UE|MiscV|-|PCC|-|SyndV|-|-|-]: 0xb820000000010150\n[Hardware Error]: Decode Unit Ext. Error Code: 1\n", 0);
    m = mcm_open(cores, 8, &k);
    r = render(&k);
    p = strstr(r, "Corrected errors");
    CHECK(p && !strncmp(p, "Corrected errors  0  (the hardware fixed it)", 44), "t_mcm_zero_row: a fully read log keeps the plain 0 row");
    free(r); mcm_close(m);
}

int main(void)
{
    char tmpl[] = "/tmp/mce-monitor-unit-XXXXXX";
    char *d = mkdtemp(tmpl);
    if (!d) return 2;
    snprintf(dir, sizeof dir, "%s", d);
    mkcores();
    t_mcm_same_as_parser();
    t_mcm_kinds();
    t_mcm_odd_blocks();
    t_mcm_counts();
    t_mcm_no_double();
    t_mcm_quiet_time();
    t_mcm_since_boot();
    t_mcm_wrapped();
    t_mcm_journal();
    t_mcm_restricted();
    t_mcm_lost();
    t_mcm_last_order();
    t_mcm_trimmed();
    t_mcm_render_clean();
    t_mcm_read_error();
    t_mcm_stale_cap();
    t_mcm_zero_row();
    { char c[400]; snprintf(c, sizeof c, "rm -rf %s", d); if (system(c)) {} }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
