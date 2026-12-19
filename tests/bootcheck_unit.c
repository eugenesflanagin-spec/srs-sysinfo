/* tests/bootcheck_unit.c - SRS 4.3: unit tests of Boot Check (bootcheck.h).
 * Task 1 (the shared scaffold): bc_short, the short names "settings changed since that run: FCLK, CO" uses (complete in
 * Task 1, stream D's tests need it); stream A (Task 2 on) adds the rest. Build and run: make test-bootcheck
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../bootcheck.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <time.h>
#include <sys/stat.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void short_is(const char *key, const char *want)
{
    const char *got = bc_short(key);
    CHECK(got && !strcmp(got, want), "bc_short(%s) = \"%s\", want \"%s\"", key ? key : "NULL", got ? got : "(NULL)", want);
}

static void t_short_exact(void)
{
    short_is("mem.fclk", "FCLK");
    short_is("mem.uclk", "UCLK");
    short_is("mem.mclk", "MCLK");
    short_is("mem.mts", "memory speed");
    short_is("mem.ratio", "UCLK:MCLK");
    short_is("mem.expo", "EXPO");
    short_is("mem.interleave", "interleaving");
    short_is("mem.dimms", "DIMMs");
    short_is("cpu.eclk", "eCLK");
    short_is("cpu.boost", "boost");
    short_is("cpu.fmax", "Fmax");
    short_is("cpu.epp", "EPP");
    short_is("cpu.pstate_driver", "CPU driver");
    short_is("board", "board");
    short_is("cpu.model", "CPU");
}

static void t_short_prefix(void)
{
    short_is("mem.timing.tCL", "memory timings");
    short_is("mem.timing.tRFC1", "memory timings");
    short_is("cpu.co.0", "CO");
    short_is("cpu.co.15", "CO");
    short_is("cpu.pbo.ppt", "PBO");
    short_is("cpu.pbo.edc", "PBO");
    short_is("bios.version", "BIOS");
    short_is("bios.date", "BIOS");
    short_is("bios.agesa", "BIOS");
    short_is("gpu0.od.voltage_mv", "GPU tuning");
    short_is("gpu1.od.sclk_off", "GPU tuning");
    short_is("gpu12.od.mclk_max", "GPU tuning");
    short_is("gpu1.power_cap_w", "GPU power limit");
    short_is("gpu0.vbios", "VBIOS");
}

/* anything else is its own key; NULL is "" (never NULL) */
static void t_short_other(void)
{
    short_is("cpu.co.", "cpu.co.");
    short_is("mem.timing.", "mem.timing.");
    short_is("bios.", "bios.");
    short_is("gpu0.od.", "gpu0.od.");
    short_is("gpu0", "gpu0");
    short_is("gpu0.power_cap_wx", "gpu0.power_cap_wx");
    short_is("cpu.modelx", "cpu.modelx");
    short_is("os.kernel", "os.kernel");
    short_is("cpu.microcode", "cpu.microcode");
    short_is("no.such.key", "no.such.key");
    short_is(NULL, "");
}

/* ---- Task 2: items, file format, comparison ---- */
static const char *scratch(void)
{
    static char dir[256];
    if (!dir[0]) {
        const char *b = getenv("TMPDIR");
        snprintf(dir, sizeof dir, "%s/bootcheck-unit.XXXXXX", b && *b ? b : "/tmp");
        if (!mkdtemp(dir)) { perror("mkdtemp"); exit(2); }
    }
    return dir;
}
static void path_of(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", scratch(), name); }
static void put_file(const char *path, const char *text) { FILE *f = fopen(path, "w"); if (f) { fputs(text, f); fclose(f); } }
static bc_snap *newsnap(void) { bc_snap *s = calloc(1, sizeof *s); if (!s) exit(2); s->format = BC_FORMAT; return s; }

static void t_snap_roundtrip(void)
{
    bc_snap *a = newsnap(), *b = newsnap();
    a->seq = 12; a->t_root = 1797600000; a->t_user = 1797600030;
    snprintf(a->boot_id, sizeof a->boot_id, "0123456789abcdef0123456789abcdef");
    a->parts = BC_PART_ROOT | BC_PART_USER | BC_PART_END;
    const char *keys[] = { "board", "bios.version", "bios.date", "bios.agesa", "cpu.model", "mem.dimms", "gpu0.vbios",
        "mem.mts", "mem.fclk", "mem.uclk", "mem.mclk", "mem.ratio", "mem.expo", "mem.timing.tCL", "mem.interleave",
        "cpu.co.3", "cpu.pbo.ppt", "cpu.eclk", "os.kernel", "cpu.microcode", "gpu0.od.voltage_mv" };
    int n = (int)(sizeof keys / sizeof *keys);
    for (int i = 0; i < n; i++)
        CHECK(bc_snap_set(a, keys[i], i % 2 ? BC_PART_USER : BC_PART_ROOT, 1, "v") == 0, "set %s", keys[i]);
    bc_snap_set(a, "cpu.co.3", BC_PART_USER, 0, "not readable here (no srs-burnerd)");
    bc_snap_set(a, "bios.version", BC_PART_ROOT, 1, "18\t17\nx");
    bc_snap_set(a, "mem.fclk", BC_PART_ROOT, 1, "2000 MHz");
    CHECK(a->n == n, "replace keeps count (%d vs %d)", a->n, n);
    be_result *e = &a->end;
    e->cls = BE_UNFINISHED; e->certain = 1; e->kind = 2; e->last_us = 1797590000000000LL; e->event_us = 1797589990000000LL;
    snprintf(e->client, sizeof e->client, "Web Content");
    snprintf(e->waiting, sizeof e->waiting, "plasma-kwin.service");
    snprintf(e->detail, sizeof e->detail, "bank 5, core 2");
    snprintf(e->why, sizeof e->why, "because");
    e->fch_have = 1; e->fch = 0x2a; snprintf(e->fch_text, sizeof e->fch_text, "software reset");
    e->mce_corr = 1; e->mce_other = 2; e->pstore = 3; e->gpu_resets = 4; e->from_root = 1;
    e->ntail = 2; snprintf(e->tail[0], sizeof e->tail[0], "line one"); snprintf(e->tail[1], sizeof e->tail[1], "line\ttwo");
    char p[512]; path_of(p, sizeof p, "snap.txt");
    CHECK(bc_snap_write(p, a) == 0, "write");
    struct stat st; CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0600, "mode 0600");
    CHECK(bc_snap_read(p, b) == 0, "read back");
    CHECK(b->format == BC_FORMAT && b->seq == 12 && b->t_root == 1797600000 && b->t_user == 1797600030, "header fields");
    CHECK(!strcmp(b->boot_id, a->boot_id) && b->parts == a->parts && b->n == a->n, "id/parts/n");
    for (int i = 0; i < a->n && i < b->n; i++) {
        const bc_item *x = &a->it[i], *y = &b->it[i];
        CHECK(!strcmp(x->key, y->key) && x->kind == y->kind && x->part == y->part && x->ok == y->ok, "item %s meta", x->key);
        if (strcmp(x->key, "bios.version")) CHECK(!strcmp(x->val, y->val), "item %s val", x->key);
    }
    CHECK(!strcmp(bc_snap_get(b, "bios.version")->val, "18 17 x"), "tab and newline became spaces: \"%s\"", bc_snap_get(b, "bios.version")->val);
    CHECK(bc_snap_get(b, "cpu.co.3") && !bc_snap_get(b, "cpu.co.3")->ok && !strcmp(bc_snap_get(b, "cpu.co.3")->val, "not readable here (no srs-burnerd)"), "ok=0 kept");
    const be_result *f = &b->end;
    CHECK(f->cls == BE_UNFINISHED && f->certain == 1 && f->kind == 2 && f->last_us == e->last_us && f->event_us == e->event_us, "end numbers");
    CHECK(!strcmp(f->client, "Web Content") && !strcmp(f->waiting, e->waiting) && !strcmp(f->detail, e->detail) && !strcmp(f->why, "because"), "end texts");
    CHECK(f->fch_have && f->fch == 0x2a && !strcmp(f->fch_text, "software reset"), "end fch");
    CHECK(f->mce_corr == 1 && f->mce_other == 2 && f->pstore == 3 && f->gpu_resets == 4 && f->from_root == 1, "end counts");
    CHECK(f->ntail == 2 && !strcmp(f->tail[0], "line one") && !strcmp(f->tail[1], "line two"), "tail lines");
    /* the brief's example, with comments and an unknown key */
    put_file(p, "# a comment\nsrs-boot-check 1\nseq 12\nboot_id 0123456789abcdef0123456789abcdef\nt_root 1797600000\nt_user 1797600030\nparts 7\n"
        "# more\nitem root 1 bios.version 1817\nitem user 0 cpu.co.3 not readable here (no srs-burnerd)\nitem root 1 future.thing hello world\n"
        "end clean 1 2 1797590000000000 1797589990000000 plasma-shutdown\n");
    bc_snap *c = newsnap();
    CHECK(bc_snap_read(p, c) == 0 && c->n == 3 && c->end.cls == BE_CLEAN && !strcmp(c->end.client, "plasma-shutdown") && c->end.ntail == 0, "brief example");
    CHECK(bc_snap_get(c, "future.thing") && !strcmp(bc_snap_get(c, "future.thing")->val, "hello world"), "unknown key kept");
    free(a); free(b); free(c);
}

static void t_snap_read_rejects(void)
{
    bc_snap *s = newsnap(); s->seq = 77;
    char p[512]; path_of(p, sizeof p, "bad.txt");
    CHECK(bc_snap_read("/nonexistent/dir/none", s) == -1 && s->seq == 77, "missing file");
    put_file(p, "srs-boot-check 2\nparts 1\n");
    CHECK(bc_snap_read(p, s) == -1 && s->seq == 77, "format 2");
    put_file(p, "srs-boot-check 1\nseq 5\nboot_id 0123456789abcdef0123456789abcdef\nitem root 1 board X\n");
    CHECK(bc_snap_read(p, s) == -1 && s->seq == 77, "truncated, no parts");
    put_file(p, "seq 5\nsrs-boot-check 1\nparts 1\n");
    CHECK(bc_snap_read(p, s) == -1 && s->seq == 77, "header not first");
    put_file(p, "srs-boot-check 1\nboot_id ZZZ\nparts 1\n");
    CHECK(bc_snap_read(p, s) == -1 && s->seq == 77, "bad boot id");
    /* hostile: a very long line and garbage must not overflow or be taken whole */
    FILE *f = fopen(p, "w");
    fputs("srs-boot-check 1\nparts 1\nitem root 1 board ", f);
    for (int i = 0; i < 5000; i++) fputc('A', f);
    fputs("\nitem root 1 \nitem\nitem root x\n\xff\xfe garbage\nitem root 1 gpu0.vbios fine\nend nonsense 1 2 3 4 -\nend.tail orphan\n", f);
    fclose(f);
    CHECK(bc_snap_read(p, s) == 0, "hostile file still reads");
    CHECK(bc_snap_get(s, "board") && strlen(bc_snap_get(s, "board")->val) < BC_VAL, "long value bounded");
    CHECK(bc_snap_get(s, "gpu0.vbios") && !strcmp(bc_snap_get(s, "gpu0.vbios")->val, "fine"), "line after the long one read");
    CHECK(!(s->parts & BC_PART_END) && s->end.ntail == 0, "bad end line ignored");
    free(s);
}

static void item(bc_snap *s, const char *k, int ok, const char *v) { bc_snap_set(s, k, BC_PART_ROOT, ok, v); }
static int differs(const char *k, const char *a, const char *b)
{
    bc_snap *x = newsnap(), *y = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    item(x, k, 1, a); item(y, k, 1, b);
    int n = bc_compare(x, y, d);
    free(x); free(y); free(d);
    return n;
}

static void t_cmp_eclk_tolerance(void)
{
    CHECK(differs("cpu.eclk", "104.00", "104.49") == 0, "104.00 vs 104.49 same");
    CHECK(differs("cpu.eclk", "104.00", "104.51") == 1, "104.00 vs 104.51 changed");
    CHECK(differs("cpu.eclk", "103.98", "104.01") == 0, "103.98 vs 104.01 same");
    CHECK(differs("cpu.eclk", "104.51", "104.00") == 1, "symmetric");
    CHECK(differs("mem.fclk", "2000", "2000.9") == 0 && differs("mem.fclk", "2000", "2001.5") == 1, "fabric tolerance");
    CHECK(differs("mem.mts", "6000", "6000.5") == 1, "exact kinds have no tolerance");
    CHECK(bc_tol_of("cpu.eclk") == BC_ECLK_TOL_MHZ && bc_tol_of("mem.uclk") == BC_FABRIC_TOL_MHZ && bc_tol_of("board") == 0, "tolerances");
}

static void t_cmp_unreadable_never_changes(void)
{
    bc_snap *a = newsnap(), *b = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    item(a, "cpu.co.3", 1, "-20"); item(b, "cpu.co.3", 0, "not readable here");
    CHECK(bc_compare(a, b, d) == 0 && d->n == 0 && d->unreadable == 1, "base ok, now unreadable");
    CHECK(bc_compare(b, a, d) == 0 && d->n == 0 && d->unreadable == 1, "reverse");
    CHECK(!bc_same(bc_snap_get(a, "cpu.co.3"), bc_snap_get(b, "cpu.co.3")), "bc_same needs both ok");
    free(a); free(b); free(d);
}

static void t_cmp_added_removed(void)
{
    bc_snap *a = newsnap(), *b = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    a->parts = b->parts = BC_PART_ROOT;
    item(a, "board", 1, "X"); item(b, "board", 1, "X"); item(b, "gpu1.vbios", 1, "113-V1");
    CHECK(bc_compare(a, b, d) == 1 && d->d[0].state == BC_D_ADDED && !strcmp(d->d[0].key, "gpu1.vbios") && !strcmp(d->d[0].now, "113-V1") && !d->d[0].was[0], "added");
    CHECK(bc_compare(b, a, d) == 1 && d->d[0].state == BC_D_REMOVED && !strcmp(d->d[0].was, "113-V1") && !d->d[0].now[0], "removed");
    item(a, "board", 1, "Y");
    CHECK(bc_compare(a, b, d) == 2 && d->d[0].state == BC_D_CHANGED && !strcmp(d->d[0].was, "Y") && !strcmp(d->d[0].now, "X"), "changed + added");
    free(a); free(b); free(d);
}

static void t_cmp_software_kind(void)
{
    bc_snap *a = newsnap(), *b = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    item(a, "os.kernel", 1, "7.4-rc7"); item(b, "os.kernel", 1, "7.4.0");
    item(a, "cpu.microcode", 1, "0xa"); item(b, "cpu.microcode", 1, "0xb");
    item(a, "bios.date", 1, "01/01/2026"); item(b, "bios.date", 1, "02/02/2026");
    item(a, "mem.interleave", 1, "on"); item(b, "mem.interleave", 1, "off");
    CHECK(bc_compare(a, b, d) == 4, "four changes");
    for (int i = 0; i < d->n; i++) {
        const char *k = d->d[i].key;
        int want = !strcmp(k, "os.kernel") || !strcmp(k, "cpu.microcode") ? BC_SOFTWARE : !strcmp(k, "bios.date") ? BC_IDENTITY : BC_SETTING;
        CHECK(d->d[i].kind == want, "kind of %s", k);
    }
    CHECK(bc_kind_of("cpu.eclk") == BC_MEASURED && bc_kind_of("gpu3.od.sclk_off") == BC_SETTING && bc_kind_of("gpu3.vbios") == BC_IDENTITY
          && bc_kind_of("mem.timing.tRC") == BC_SETTING && bc_kind_of("no.such") == -1 && bc_kind_of("gpu.vbios") == -1 && bc_kind_of(NULL) == -1, "bc_kind_of");
    free(a); free(b); free(d);
}

static void label_is(const char *key, const char *want)
{
    char out[128];
    bc_label(key, out, sizeof out);
    CHECK(!strcmp(out, want), "bc_label(%s) = \"%s\", want \"%s\"", key, out, want);
}
static void t_label(void)
{
    label_is("cpu.co.3", "Curve Optimizer core 3");
    label_is("mem.interleave", "Memory interleaving");
    label_is("bios.version", "BIOS version");
    label_is("gpu1.power_cap_w", "GPU 1 power limit");
    label_is("mem.timing.tRFC1", "Memory timing tRFC1");
    label_is("unknown.key", "unknown.key");
}

static void t_cmp_parts(void)
{
    bc_snap *g = newsnap(), *n = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    bc_snap_set(g, "board", BC_PART_ROOT, 1, "X"); bc_snap_set(g, "cpu.co.3", BC_PART_USER, 1, "-20"); g->parts = BC_PART_ROOT | BC_PART_USER;
    bc_snap_set(n, "cpu.co.3", BC_PART_USER, 1, "-20"); n->parts = BC_PART_USER;
    CHECK(bc_compare(g, n, d) == 0 && d->unreadable > 0, "root part missing in now: no REMOVED (n=%d unreadable=%d)", d->n, d->unreadable);
    CHECK(bc_compare(n, g, d) == 0 && d->unreadable > 0, "root part missing in base: no ADDED");
    bc_snap_set(g, "gpu1.vbios", BC_PART_USER, 1, "113-V1");
    CHECK(bc_compare(g, n, d) == 1 && d->d[0].state == BC_D_REMOVED && !strcmp(d->d[0].key, "gpu1.vbios"), "card taken out (user part on both) still REMOVED");
    free(g); free(n); free(d);
}

/* an unread group (an ok=0 item whose key is a dot-prefix parent: "cpu.co" for "cpu.co.3") hides its members on the other
   side: neither REMOVED nor ADDED, counted unreadable. Only on a full dot boundary ("cpu.co" is no parent of "cpu.core.x") */
static void t_cmp_unread_group(void)
{
    bc_snap *g = newsnap(), *n = newsnap(); bc_diffs *d = calloc(1, sizeof *d);
    g->parts = n->parts = BC_PART_ROOT | BC_PART_USER;
    for (int i = 0; i < 4; i++) { char k[16]; snprintf(k, sizeof k, "cpu.co.%d", i); bc_snap_set(g, k, BC_PART_USER, 1, "-20"); }
    bc_snap_set(n, "cpu.co", BC_PART_USER, 0, "no srs-burnerd");
    CHECK(bc_compare(g, n, d) == 0 && d->unreadable >= 4, "good CO vs unread cpu.co: no diffs (n=%d unreadable=%d)", d->n, d->unreadable);
    CHECK(bc_compare(n, g, d) == 0 && d->unreadable >= 4, "reverse: no ADDED (n=%d unreadable=%d)", d->n, d->unreadable);
    /* a card really taken out (no parent item on the other side) is still REMOVED */
    bc_snap_set(g, "gpu1.vbios", BC_PART_USER, 1, "113-V1");
    CHECK(bc_compare(g, n, d) == 1 && d->d[0].state == BC_D_REMOVED && !strcmp(d->d[0].key, "gpu1.vbios"), "card removed: REMOVED");
    /* "gpu1" as an unread group hides it */
    bc_snap_set(n, "gpu1", BC_PART_USER, 0, "card asleep");
    CHECK(bc_compare(g, n, d) == 0, "unread gpu1 group hides gpu1.vbios (n=%d)", d->n);
    /* "cpu.co" is not a parent of "cpu.core.x" */
    bc_snap_set(g, "cpu.core.x", BC_PART_USER, 1, "1");
    CHECK(bc_compare(g, n, d) == 1 && d->d[0].state == BC_D_REMOVED && !strcmp(d->d[0].key, "cpu.core.x"), "cpu.co does not hide cpu.core.x");
    CHECK(bc_compare(n, g, d) == 1 && d->d[0].state == BC_D_ADDED && !strcmp(d->d[0].key, "cpu.core.x"), "nor the reverse");
    /* an ok parent hides nothing */
    bc_snap *m = newsnap(); m->parts = n->parts;
    bc_snap_set(m, "cpu.co", BC_PART_USER, 1, "x");
    CHECK(bc_compare(g, m, d) >= 4, "an ok cpu.co item is no unread group (n=%d)", d->n);
    free(g); free(n); free(m); free(d);
}

static void t_snap_read_nul(void)
{
    char p[512]; path_of(p, sizeof p, "nul.txt");
    FILE *f = fopen(p, "w");
    fwrite("srs-boot-check 1\nitem root 1 board A\0B\nparts 3\nitem root 1 bios.version 1817\n", 1, 77, f);
    fclose(f);
    bc_snap *s = newsnap();
    CHECK(bc_snap_read(p, s) == 0 && s->parts == 3, "line after a NUL line is kept (parts)");
    CHECK(bc_snap_get(s, "bios.version") && !strcmp(bc_snap_get(s, "bios.version")->val, "1817"), "later item kept");
    CHECK(!bc_snap_get(s, "board"), "the NUL line itself is dropped");
    free(s);
}

static char *slurp_fixture(const char *name, char *buf, size_t n)
{
    char p[300]; snprintf(p, sizeof p, "tests/bootcheck_fixtures/%s", name);
    FILE *f = fopen(p, "r"); size_t k = 0;
    if (f) { k = fread(buf, 1, n - 1, f); fclose(f); }
    buf[k] = 0;
    return k ? buf : NULL;
}

static void t_il_decode(void)
{
    char txt[4096], why[128]; int checked = 7;
    CHECK(slurp_fixture("df-not-read.txt", txt, sizeof txt) != NULL, "fixture df-not-read.txt read (run from the repository root)");
    why[0] = 0;
    CHECK(bc_il_decode(txt, 25, 97, &checked, why, sizeof why) == BC_IL_UNKNOWN && checked == 0, "not-read: unknown, not checked");
    CHECK(!strcmp(why, "no read-only path on this CPU"), "not-read: why is the text after 'not-read ' (got \"%s\")", why);
    CHECK(slurp_fixture("df-family19.txt", txt, sizeof txt) != NULL, "fixture df-family19.txt read");
    checked = 7; why[0] = 0;
    CHECK(bc_il_decode(txt, 25, 97, &checked, why, sizeof why) == BC_IL_UNKNOWN && checked == 0, "family 25 fixture: unknown, not checked");
    CHECK(!strcmp(why, "not checked on this CPU family"), "family 25 fixture: why (got \"%s\")", why);
    checked = 7; why[0] = 0;
    CHECK(bc_il_decode(NULL, 25, 97, &checked, why, sizeof why) == BC_IL_UNKNOWN && checked == 0 && !strcmp(why, "not read"), "NULL: not read (got \"%s\")", why);
    checked = 7; why[0] = 0;
    CHECK(bc_il_decode("", 25, 97, &checked, why, sizeof why) == BC_IL_UNKNOWN && checked == 0 && !strcmp(why, "not read"), "empty: not read (got \"%s\")", why);
    /* an over-long not-read line: why is cut to fit and always terminated */
    { char big[2000]; strcpy(big, "not-read "); memset(big + 9, 'x', 1500); big[1509] = 0;
      char small[16]; memset(small, 'Z', sizeof small);
      CHECK(bc_il_decode(big, 25, 97, &checked, small, sizeof small) == BC_IL_UNKNOWN, "long not-read: unknown");
      CHECK(strlen(small) == sizeof small - 1 && small[0] == 'x', "long not-read: why cut to the buffer, terminated");
      char one[1]; one[0] = 'Q';
      CHECK(bc_il_decode(big, 25, 97, &checked, one, 1) == BC_IL_UNKNOWN && one[0] == 0, "1-byte why buffer: just the terminator");
      CHECK(bc_il_decode(big, 25, 97, NULL, NULL, 0) == BC_IL_UNKNOWN, "NULL checked and why: no crash");
    }
}

/* ---- Task 5: reading this start-up's snapshot (root part, user part, settle) ----
 * Every test here runs on made-up data only: SRS_TESTING=1 (set in main), the root caches and /proc stand-ins in
 * tests/bootcheck_fixtures/, a made-up /sys built in the scratch folder (SRS_TEST_SYSFS_ROOT: CPU list, cpufreq, ryzen_smu
 * driver folder, two amdgpu cards, sched_ext), a made-up ryzen_smu folder with a PM table (SRS_RSMU_DIR), made-up SPD
 * images (SRS_SPD_DIR), a made-up boot ID (SRS_TEST_BOOTCHECK_BOOT_ID), SRS_BASE_CLOCK_MHZ (never the real TSC) and the
 * Makefile's SRS_BURNERD_SOCKET pointing at nothing. Each asserts fixture values, so it is proven the seam took effect. */
#define FIX_BOOT_ID "0123456789abcdef0123456789abcdef"
static void mkp(const char *path)   /* mkdir -p */
{
    char b[600]; snprintf(b, sizeof b, "%s", path);
    for (char *q = b + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(b, 0700); *q = '/'; }
    mkdir(b, 0700);
}
static void putf(const char *dir, const char *rel, const char *text)   /* DIR/REL, its folders made */
{
    char p[700]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    char d[700]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkp(d);
    put_file(p, text);
}
static const char *fixture(const char *name)   /* absolute path of tests/bootcheck_fixtures/NAME */
{
    static char out[4][PATH_MAX]; static int k;
    char rel[300]; snprintf(rel, sizeof rel, "tests/bootcheck_fixtures/%s", name);
    char *o = out[k++ & 3];
    if (!realpath(rel, o)) { printf("fixture %s missing (run from the repository root)\n", rel); exit(2); }
    return o;
}
static void put_le32(unsigned char *b, unsigned v) { b[0] = v & 255; b[1] = v >> 8 & 255; b[2] = v >> 16 & 255; b[3] = v >> 24 & 255; }
static void put_f(float *t, int i, float v) { t[i] = v; }

/* the made-up /sys (SRS_TEST_SYSFS_ROOT), ryzen_smu folder (SRS_RSMU_DIR) and SPD folder (SRS_SPD_DIR), built once */
static const char *sysroot(void)
{
    static char root[300];
    if (root[0]) return root;
    snprintf(root, sizeof root, "%s/sys-amd", scratch());
    /* the ryzen_smu driver folder: a Raphael (codename 20) with rsmu_cmd, so cs_precheck passes and only the service is missing */
    putf(root, "sys/kernel/ryzen_smu_drv/codename", "20\n");
    putf(root, "sys/kernel/ryzen_smu_drv/rsmu_cmd", "0\n");
    /* four CPUs, two cores; amd-pstate-epp active, boost on, balance_performance */
    for (int c = 0; c < 4; c++) {
        char rel[200], v[32];
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpu%d/topology/core_id", c); snprintf(v, sizeof v, "%d\n", c / 2); putf(root, rel, v);
        static const char *const pf[][2] = { { "scaling_driver", "amd-pstate-epp\n" }, { "scaling_governor", "powersave\n" },
            { "energy_performance_preference", "balance_performance\n" }, { "scaling_max_freq", "5050000\n" },
            { "cpuinfo_max_freq", "5050000\n" }, { "scaling_min_freq", "400000\n" }, { "cpuinfo_min_freq", "400000\n" } };
        for (size_t i = 0; i < sizeof pf / sizeof *pf; i++) { snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpufreq/policy%d/%s", c, pf[i][0]); putf(root, rel, pf[i][1]); }
    }
    putf(root, "sys/devices/system/cpu/cpufreq/boost", "1\n");
    putf(root, "sys/devices/system/cpu/amd_pstate/status", "active\n");
    putf(root, "sys/kernel/sched_ext/root/ops", "madeup_lavd\n");
    /* card0: an awake RDNA 4 card with an OverDrive table, hwmon, VBIOS and firmware versions; card1: asleep */
    static const char *const card[][2] = { { "vendor", "0x1002\n" }, { "device", "0x7550\n" }, { "subsystem_vendor", "0x1eae\n" },
        { "subsystem_device", "0x8811\n" }, { "revision", "0xc0\n" } };
    for (int n = 0; n < 2; n++) {
        char rel[200];
        for (size_t i = 0; i < sizeof card / sizeof *card; i++) { snprintf(rel, sizeof rel, "sys/class/drm/card%d/device/%s", n, card[i][0]); putf(root, rel, card[i][1]); }
        snprintf(rel, sizeof rel, "sys/class/drm/card%d/device/uevent", n);
        /* card1 (asleep) has the LOWER PCI address: Boot Check numbers cards by address, so it is gpu0 and card0 is gpu1 */
        putf(root, rel, n ? "DRIVER=amdgpu\nPCI_SLOT_NAME=0000:02:00.0\n" : "DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n");
        snprintf(rel, sizeof rel, "sys/class/drm/card%d/device/power/runtime_status", n);
        putf(root, rel, n ? "suspended\n" : "active\n");
        snprintf(rel, sizeof rel, "sys/class/drm/card%d/device/vbios_version", n);
        putf(root, rel, n ? "113-MADEUP-ASLEEP\n" : "113-MADEUP-100\n");
    }
    putf(root, "sys/class/drm/card0/device/pp_od_clk_voltage",
         "OD_SCLK_OFFSET:\n220Mhz\nOD_MCLK:\n0: 600Mhz\n1: 1350MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\n"
         "MCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-95mV\n");
    static const char *const hw[][2] = { { "name", "amdgpu\n" }, { "power1_cap", "374000000\n" }, { "power1_cap_min", "212000000\n" },
        { "power1_cap_max", "374000000\n" }, { "power1_cap_default", "304000000\n" }, { "temp1_label", "edge\n" }, { "temp1_input", "27000\n" } };
    for (size_t i = 0; i < sizeof hw / sizeof *hw; i++) { char rel[200]; snprintf(rel, sizeof rel, "sys/class/drm/card0/device/hwmon/hwmon4/%s", hw[i][0]); putf(root, rel, hw[i][1]); }
    putf(root, "sys/class/drm/card0/device/fw_version/smc_fw_version", "0x00684200\n");
    putf(root, "sys/class/drm/card0/device/fw_version/sos_fw_version", "0x00270042\n");
    putf(root, "sys/class/drm/card0/device/fw_version/mes_fw_version", "0x00000080\n");
    return root;
}
static const char *rsmudir(void)   /* a decodable 0x540104 PM table: FCLK 2033, UCLK = MCLK 3000, PPT 162 W, TDC 120 A, EDC 180 A */
{
    static char dir[300];
    if (dir[0]) return dir;
    snprintf(dir, sizeof dir, "%s/rsmu", scratch());
    mkp(dir);
    char p[400]; unsigned char v[4]; FILE *f;
    put_le32(v, 0x540104u);
    snprintf(p, sizeof p, "%s/pm_table_version", dir); f = fopen(p, "wb"); if (f) { fwrite(v, 1, 4, f); fclose(f); }
    putf(dir, "codename", "20\n");
    static float t[426];
    put_f(t, 2, 162); put_f(t, 3, 60); put_f(t, 8, 120); put_f(t, 61, 180);
    put_f(t, 70, 2033); put_f(t, 74, 3000); put_f(t, 78, 3000);
    snprintf(p, sizeof p, "%s/pm_table", dir); f = fopen(p, "wb"); if (f) { fwrite(t, sizeof t[0], 426, f); fclose(f); }
    return dir;
}
static const char *spddir(void)   /* one DDR5 module: JEDEC 4800, EXPO 1 = 6000 30-38-38-96 */
{
    static char dir[300];
    if (dir[0]) return dir;
    snprintf(dir, sizeof dir, "%s/spd", scratch());
    char d[400]; snprintf(d, sizeof d, "%s/1-0051", dir); mkp(d);
    unsigned char e[1024]; memset(e, 0, sizeof e);
    e[2] = 0x12; e[4] = 0x04; e[6] = 0x20; e[234] = 0x08; e[235] = 0x23;
    e[20] = 416 & 255; e[21] = 416 >> 8;   /* tCK 416 ps: 4800 */
    e[30] = 16640 & 255; e[31] = 16640 >> 8;   /* tAA 16.64 ns: CL40 */
    memcpy(e + 832, "EXPO", 4); e[836] = 0x10; e[837] = 0x01;
    e[842] = 0x27; e[843] = 0x27; e[844] = 0x48;   /* 1.35 V, 1.35 V, 1.8 V */
    e[846] = 333 & 255; e[847] = 333 >> 8;   /* tCK 333 ps: 6000 */
    static const int ps[4] = { 10000, 12667, 12667, 32000 };   /* tAA, tRCD, tRP, tRAS -> 30, 38, 38, 96 */
    for (int i = 0; i < 4; i++) { e[848 + 2 * i] = ps[i] & 255; e[849 + 2 * i] = ps[i] >> 8; }
    char p[500]; snprintf(p, sizeof p, "%s/eeprom", d);
    FILE *f = fopen(p, "wb"); if (f) { fwrite(e, 1, sizeof e, f); fclose(f); }
    return dir;
}
static void env_amd(const char *proc)   /* every seam at made-up data */
{
    setenv("SRS_TEST_BOOTCHECK_PROC", fixture(proc), 1);
    setenv("SRS_TEST_SYSFS_ROOT", sysroot(), 1);
    setenv("SRS_RSMU_DIR", rsmudir(), 1);
    setenv("SRS_SPD_DIR", spddir(), 1);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
}
static void val_is(const bc_snap *s, const char *key, int ok, int part, const char *want)
{
    const bc_item *it = bc_snap_get(s, key);
    CHECK(it && it->ok == ok && it->part == part && !strcmp(it->val, want), "%s: ok %d part %d \"%s\", want ok %d part %d \"%s\"",
          key, it ? it->ok : -9, it ? it->part : -9, it ? it->val : "(absent)", ok, part, want);
}

static const char *const ROOT_KEYS[] = { "board", "bios.version", "bios.date", "bios.agesa", "mem.dimms", "mem.mts", "mem.expo",
    "mem.timing.tCL", "mem.timing.tRCDRD", "mem.timing.tRCDWR", "mem.timing.tRP", "mem.timing.tRAS", "mem.timing.tRC",
    "mem.interleave" };
#define NROOT ((int)(sizeof ROOT_KEYS / sizeof *ROOT_KEYS))

static void t_collect_root_fixture(void)
{
    env_amd("proc-amd");
    bc_snap *s = newsnap();
    bc_collect_root(fixture("root-amd"), s);
    CHECK(s->n == NROOT, "exactly %d root items (got %d)", NROOT, s->n);
    for (int i = 0; i < NROOT; i++) CHECK(bc_snap_get(s, ROOT_KEYS[i]) != NULL, "root item %s present", ROOT_KEYS[i]);
    for (int i = 0; i < s->n; i++) CHECK(s->it[i].part == BC_PART_ROOT, "%s is a root item", s->it[i].key);
    CHECK((s->parts & BC_PART_ROOT) && !(s->parts & BC_PART_USER) && s->t_root == 1797670800, "root part complete, t_root from boot.txt (parts %d, t_root %lld)", s->parts, s->t_root);
    CHECK(!strcmp(s->boot_id, FIX_BOOT_ID), "boot id filled (\"%s\")", s->boot_id);
    val_is(s, "bios.version", 1, BC_PART_ROOT, "1817");
    val_is(s, "bios.date", 1, BC_PART_ROOT, "12/05/2026");
    val_is(s, "bios.agesa", 1, BC_PART_ROOT, "ComboAm5PI 1.3.0.1f");
    val_is(s, "board", 1, BC_PART_ROOT, "Made-Up Boards Inc. TEST X870-BOARD WIFI");
    val_is(s, "mem.dimms", 1, BC_PART_ROOT, "2 x 16 GB MU5-6000C30-16G");
    val_is(s, "mem.mts", 1, BC_PART_ROOT, "6000 MT/s");
    val_is(s, "mem.expo", 1, BC_PART_ROOT, "EXPO profile 1");
    val_is(s, "mem.timing.tCL", 1, BC_PART_ROOT, "30");
    val_is(s, "mem.timing.tRCDRD", 1, BC_PART_ROOT, "38");
    val_is(s, "mem.timing.tRP", 1, BC_PART_ROOT, "38");
    val_is(s, "mem.timing.tRAS", 1, BC_PART_ROOT, "96");
    val_is(s, "mem.timing.tRC", 1, BC_PART_ROOT, "134");
    val_is(s, "mem.interleave", 0, BC_PART_ROOT, "no read-only path on this CPU");
    CHECK(!bc_snap_get(s, "cpu.microcode") && !bc_snap_get(s, "os.kernel") && !bc_snap_get(s, "os.cmdline"), "kernel, command line and microcode are not root items");
    /* the SPD not readable: EXPO unknown, the rest unchanged */
    setenv("SRS_SPD_DIR", "/nonexistent/srs-test-no-spd", 1);
    bc_snap *t = newsnap();
    bc_collect_root(fixture("root-amd"), t);
    CHECK(t->n == NROOT && bc_snap_get(t, "mem.expo") && !bc_snap_get(t, "mem.expo")->ok, "no SPD: mem.expo not readable");
    val_is(t, "mem.mts", 1, BC_PART_ROOT, "6000 MT/s");
    /* a test without the SPD seam never reads the real modules */
    unsetenv("SRS_SPD_DIR");
    bc_collect_root(fixture("root-amd"), t);
    CHECK(bc_snap_get(t, "mem.expo") && !bc_snap_get(t, "mem.expo")->ok && strstr(bc_snap_get(t, "mem.expo")->val, "test"), "no SPD seam in a test: not read (\"%s\")", bc_snap_get(t, "mem.expo") ? bc_snap_get(t, "mem.expo")->val : "");
    free(s); free(t);
}

static void t_collect_root_other_boot(void)
{
    env_amd("proc-amd");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "fedcba9876543210fedcba9876543210", 1);
    bc_snap *s = newsnap();
    bc_collect_root(fixture("root-amd"), s);
    CHECK(s->n == NROOT, "other boot: still every root item (got %d)", s->n);
    for (int i = 0; i < NROOT; i++) val_is(s, ROOT_KEYS[i], 0, BC_PART_ROOT, "not read yet for this start-up");
    CHECK(!(s->parts & BC_PART_ROOT) && s->t_root == 0, "other boot: root part not complete (parts %d, t_root %lld)", s->parts, s->t_root);
    /* no root cache at all (never collected): the same */
    bc_snap *t = newsnap();
    bc_collect_root("/nonexistent/srs-test-no-root-cache", t);
    CHECK(t->n == NROOT && !(t->parts & BC_PART_ROOT), "no root cache: every root item, part not complete");
    val_is(t, "bios.version", 0, BC_PART_ROOT, "not read yet for this start-up");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
    free(s); free(t);
}

/* a root cache with only boot.txt: the missing files' items say why */
static void t_collect_root_sparse(void)
{
    env_amd("proc-amd");
    char dir[400];
    snprintf(dir, sizeof dir, "%s/root-sparse", scratch());
    putf(dir, "boot-check/boot.txt", "boot_id=" FIX_BOOT_ID "\ncollected=1797670801\n");
    bc_snap *s = newsnap();
    bc_collect_root(dir, s);
    CHECK(s->n == NROOT && (s->parts & BC_PART_ROOT) && s->t_root == 1797670801, "sparse cache: every root item, part complete");
    val_is(s, "bios.version", 0, BC_PART_ROOT, "not in the root data (dmidecode)");
    val_is(s, "mem.mts", 0, BC_PART_ROOT, "not in the root data (memory controller)");
    val_is(s, "mem.timing.tCL", 0, BC_PART_ROOT, "not in the root data (memory controller)");
    val_is(s, "mem.interleave", 0, BC_PART_ROOT, "not read");
    free(s);
    /* umc.txt of a PC without the ryzen_smu driver */
    putf(dir, "umc.txt", "# not read: the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv/smn)\n");
    bc_snap *t = newsnap();
    bc_collect_root(dir, t);
    val_is(t, "mem.mts", 0, BC_PART_ROOT, "no ryzen_smu driver");
    val_is(t, "mem.expo", 0, BC_PART_ROOT, "no ryzen_smu driver");
    val_is(t, "mem.timing.tRC", 0, BC_PART_ROOT, "no ryzen_smu driver");
    free(t);
}

/* EXPO only from timings that were read: a umc.txt whose first channel lacks the CL/RCD register (0x50204) is never
   "off" (that would be a false EXPO change) */
static void t_collect_root_expo_unread(void)
{
    env_amd("proc-amd");
    char dir[400];
    snprintf(dir, sizeof dir, "%s/root-noexpo", scratch());
    putf(dir, "boot-check/boot.txt", "boot_id=" FIX_BOOT_ID "\ncollected=1797670802\n");
    putf(dir, "umc.txt", "ch0 0x50000 00000001\nch0 0x50008 00000000\nch0 0x50200 00000bb8\nch0 0x50208 00260086\nch0 0x50DF0 00000000\n");
    bc_snap *s = newsnap();
    bc_collect_root(dir, s);
    val_is(s, "mem.mts", 1, BC_PART_ROOT, "6000 MT/s");
    val_is(s, "mem.expo", 0, BC_PART_ROOT, "not read");
    CHECK(s->n == NROOT, "every root item (got %d)", s->n);
    free(s);
}

/* kernel, command line and microcode read live at login: an over-long command line keeps its start and a checksum of
   the whole (a change past the cut is still a change); a /proc without them says why */
static void t_collect_user_live(void)
{
    env_amd("proc-amd");
    char dir[400], line[1200], src[600], tail[2][8] = { "AAAA", "BBBB" }, got[2][BC_VAL];
    char *ci = NULL;
    snprintf(src, sizeof src, "%s/cpuinfo", fixture("proc-amd"));
    { FILE *f = fopen(src, "r"); if (f) { ci = calloc(1, 8192); if (ci && !fread(ci, 1, 8191, f)) ci[0] = 0; fclose(f); } }
    CHECK(ci != NULL, "fixture cpuinfo read");
    for (int k = 0; k < 2; k++) {
        snprintf(dir, sizeof dir, "%s/proc-long-%d", scratch(), k);
        putf(dir, "cpuinfo", ci ? ci : "");
        size_t o = (size_t)snprintf(line, sizeof line, "BOOT_IMAGE=/vmlinuz-linux");
        for (int i = 0; i < 40; i++) o += (size_t)snprintf(line + o, sizeof line - o, " opt%02d=on", i);
        snprintf(line + o, sizeof line - o, " last=%s\n", tail[k]);
        putf(dir, "cmdline", line);
        putf(dir, "sys/kernel/osrelease", "7.4.0-test\n");
        setenv("SRS_TEST_BOOTCHECK_PROC", dir, 1);
        bc_snap *s = newsnap();
        bc_collect_user(s);
        const bc_item *c = bc_snap_get(s, "os.cmdline");
        CHECK(c && c->ok && c->part == BC_PART_USER && strlen(c->val) < BC_VAL && strstr(c->val, "BOOT_IMAGE=/vmlinuz-linux opt00=on") && strstr(c->val, "(cut, check "),
              "long command line cut with a checksum (\"%s\")", c ? c->val : "");
        snprintf(got[k], sizeof got[k], "%s", c ? c->val : "");
        val_is(s, "os.kernel", 1, BC_PART_USER, "7.4.0-test");
        val_is(s, "cpu.microcode", 1, BC_PART_USER, "0x0a601209");
        free(s);
    }
    CHECK(strcmp(got[0], got[1]), "a change past the cut changes the value");
    /* a test /proc without cmdline and osrelease: not read (never the real PC's) */
    snprintf(dir, sizeof dir, "%s/proc-bare", scratch());
    putf(dir, "cpuinfo", "processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: Made-Up Bare CPU\n");
    setenv("SRS_TEST_BOOTCHECK_PROC", dir, 1);
    bc_snap *t = newsnap();
    bc_collect_user(t);
    val_is(t, "os.kernel", 0, BC_PART_USER, "not read");
    val_is(t, "os.cmdline", 0, BC_PART_USER, "not read");
    val_is(t, "cpu.microcode", 0, BC_PART_USER, "not in /proc/cpuinfo");
    free(t); free(ci);
    env_amd("proc-amd");
}

static void t_collect_user_no_service(void)
{
    env_amd("proc-amd");
    bc_snap *s = newsnap();
    bc_collect_user(s);
    int nco = 0;
    for (int i = 0; i < s->n; i++) {
        if (!strncmp(s->it[i].key, "cpu.co.", 7)) nco++;
        CHECK(s->it[i].part == BC_PART_USER, "%s is a user item", s->it[i].key);
    }
    CHECK(nco == 0, "no cpu.co.N items without the service (got %d)", nco);
    val_is(s, "cpu.co", 0, BC_PART_USER, "no srs-burnerd");
    CHECK((s->parts & BC_PART_USER) && !(s->parts & BC_PART_ROOT) && s->t_user > 0 && !strcmp(s->boot_id, FIX_BOOT_ID), "user part complete (parts %d)", s->parts);
    val_is(s, "cpu.model", 1, BC_PART_USER, "Made-Up AMD Ryzen Test 8-Core Processor");
    val_is(s, "mem.fclk", 1, BC_PART_USER, "2033 MHz");
    val_is(s, "mem.uclk", 1, BC_PART_USER, "3000 MHz");
    val_is(s, "mem.mclk", 1, BC_PART_USER, "3000 MHz");
    val_is(s, "mem.ratio", 1, BC_PART_USER, "1:1");
    val_is(s, "cpu.pbo.ppt", 1, BC_PART_USER, "162 W");
    val_is(s, "cpu.pbo.tdc", 1, BC_PART_USER, "120 A");
    val_is(s, "cpu.pbo.edc", 1, BC_PART_USER, "180 A");
    val_is(s, "cpu.eclk", 1, BC_PART_USER, "104.00 MHz");
    val_is(s, "cpu.boost", 1, BC_PART_USER, "on");
    val_is(s, "cpu.epp", 1, BC_PART_USER, "balance_performance");
    val_is(s, "cpu.pstate_driver", 1, BC_PART_USER, "amd-pstate-epp (active)");
    val_is(s, "cpu.fmax", 0, BC_PART_USER, "not readable here");
    val_is(s, "os.scheduler", 1, BC_PART_USER, "madeup_lavd (sched_ext)");
    val_is(s, "os.mesa", 0, BC_PART_USER, "not readable here");
    val_is(s, "cpu.microcode", 1, BC_PART_USER, "0x0a601209");
    val_is(s, "os.kernel", 1, BC_PART_USER, "7.4.0-test");
    val_is(s, "os.cmdline", 1, BC_PART_USER, "BOOT_IMAGE=/vmlinuz-linux root=UUID=00000000-1111-2222-3333-444444444444 rw quiet");
    val_is(s, "os.amdgpu_fw", 1, BC_PART_USER, "SMC 0x00684200, SOS 0x00270042, MES 0x00000080");
    val_is(s, "gpu1.od.voltage_mv", 1, BC_PART_USER, "-95 mV");
    val_is(s, "gpu1.od.sclk_off", 1, BC_PART_USER, "220 MHz");
    val_is(s, "gpu1.od.mclk_max", 1, BC_PART_USER, "1350 MHz");
    val_is(s, "gpu1.power_cap_w", 1, BC_PART_USER, "374 W");
    val_is(s, "gpu1.vbios", 1, BC_PART_USER, "113-MADEUP-100");
    static const char *const g1[] = { "gpu0.od.voltage_mv", "gpu0.od.sclk_off", "gpu0.od.mclk_max", "gpu0.power_cap_w", "gpu0.vbios" };
    for (size_t i = 0; i < sizeof g1 / sizeof *g1; i++) val_is(s, g1[i], 0, BC_PART_USER, "card asleep");
    /* the ryzen_smu driver missing (a made-up root without it) */
    bc_snap *t = newsnap();
    char nodrv[400]; snprintf(nodrv, sizeof nodrv, "%s/sys-nodrv", scratch()); mkp(nodrv);
    setenv("SRS_TEST_SYSFS_ROOT", nodrv, 1);
    setenv("SRS_RSMU_DIR", "/nonexistent/srs-test-no-rsmu", 1);
    bc_collect_user(t);
    val_is(t, "cpu.co", 0, BC_PART_USER, "no ryzen_smu driver");
    val_is(t, "mem.fclk", 0, BC_PART_USER, "no ryzen_smu driver");
    val_is(t, "cpu.pbo.ppt", 0, BC_PART_USER, "no ryzen_smu driver");
    /* SRS_TESTING=1 without a made-up /sys: nothing real is read (no card, no cpufreq) */
    unsetenv("SRS_TEST_SYSFS_ROOT");
    bc_snap *u = newsnap();
    bc_collect_user(u);
    CHECK(!bc_snap_get(u, "gpu0.vbios") && !bc_snap_get(u, "gpu1.vbios") && bc_snap_get(u, "cpu.boost") && !bc_snap_get(u, "cpu.boost")->ok, "no made-up /sys: no card read, cpufreq not read");
    CHECK(bc_snap_get(u, "os.amdgpu_fw") && !bc_snap_get(u, "os.amdgpu_fw")->ok, "no made-up /sys: amdgpu firmware not read");
    /* a made-up root of 200 characters or more is not used (gpu_tune.c would read the real cards with it): nothing read */
    { char lng[260]; memset(lng, 'x', sizeof lng); lng[0] = '/'; lng[230] = 0;
      setenv("SRS_TEST_SYSFS_ROOT", lng, 1);
      bc_snap *w = newsnap();
      bc_collect_user(w);
      CHECK(!bc_snap_get(w, "gpu0.vbios") && bc_snap_get(w, "os.amdgpu_fw") && !strcmp(bc_snap_get(w, "os.amdgpu_fw")->val, "test mode: the real PC is not read"),
            "an over-long made-up root: no card read (\"%s\")", bc_snap_get(w, "os.amdgpu_fw") ? bc_snap_get(w, "os.amdgpu_fw")->val : "");
      free(w); }
    env_amd("proc-amd");
    free(s); free(t); free(u);
}

static void t_collect_user_intel(void)
{
    env_amd("proc-intel");   /* SRS_RSMU_DIR still names a table that WOULD decode (2033 MHz): it must not be read */
    bc_snap *s = newsnap();
    bc_collect_user(s);
    val_is(s, "cpu.model", 1, BC_PART_USER, "Made-Up Intel Core Test CPU");
    val_is(s, "cpu.microcode", 1, BC_PART_USER, "0x0000012b");
    val_is(s, "os.kernel", 0, BC_PART_USER, "not read");
    val_is(s, "os.cmdline", 0, BC_PART_USER, "not read");
    static const char *const amd[] = { "mem.fclk", "mem.uclk", "mem.mclk", "mem.ratio", "cpu.co", "cpu.pbo.ppt", "cpu.pbo.tdc", "cpu.pbo.edc" };
    for (size_t i = 0; i < sizeof amd / sizeof *amd; i++) val_is(s, amd[i], 0, BC_PART_USER, "not an AMD CPU");
    for (int i = 0; i < s->n; i++) CHECK(strncmp(s->it[i].key, "cpu.co.", 7), "no CO core item on Intel (%s)", s->it[i].key);
    val_is(s, "gpu1.power_cap_w", 1, BC_PART_USER, "374 W");
    free(s);
}

static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void t_settle_cap(void)
{
    char home[400]; snprintf(home, sizeof home, "%s/home-empty", scratch()); mkp(home);
    setenv("HOME", home, 1);
    env_amd("proc-amd");
    setenv("SRS_TEST_BOOTCHECK_SETTLE_S", "2", 1);
    char why[160] = "x";
    double t0 = mono_s();
    int w = bc_settle(BC_SETTLE_MAX_S, why, sizeof why);
    double el = mono_s() - t0;
    CHECK(w >= 1 && w <= 3 && el >= 1.5 && el <= 3.5, "settle capped at 2 s (returned %d, took %.2f s)", w, el);
    CHECK(!strcmp(why, "boot data not there yet"), "settle why (\"%s\")", why);
    /* boot.txt there with this boot's ID: no wait for it; two identical reads 1 s apart end it */
    char home2[400]; snprintf(home2, sizeof home2, "%s/home-found", scratch());
    putf(home2, ".cache/srs/root/boot-check/boot.txt", "boot_id=" FIX_BOOT_ID "\ncollected=1797670800\n");
    setenv("HOME", home2, 1);
    setenv("SRS_TEST_BOOTCHECK_SETTLE_S", "1", 1);
    snprintf(why, sizeof why, "x");
    t0 = mono_s();
    w = bc_settle(BC_SETTLE_MAX_S, why, sizeof why);
    el = mono_s() - t0;
    CHECK(w <= 2 && el <= 2.5 && !why[0], "settle with boot data: done within the cap (returned %d, took %.2f s, why \"%s\")", w, el, why);
    /* another boot's boot.txt does not count */
    putf(home2, ".cache/srs/root/boot-check/boot.txt", "boot_id=fedcba9876543210fedcba9876543210\ncollected=1797670800\n");
    snprintf(why, sizeof why, "x");
    w = bc_settle(BC_SETTLE_MAX_S, why, sizeof why);
    CHECK(!strcmp(why, "boot data not there yet"), "another boot's boot.txt: still waiting (\"%s\")", why);
    unsetenv("SRS_TEST_BOOTCHECK_SETTLE_S");
    setenv("HOME", scratch(), 1);
}

/* LACT has values for the card that it never applies (a stale settings file, LACT not running): once the values stay the
   same for three reads in a row the wait ends, well before the cap */
static void t_settle_stale_lact(void)
{
    env_amd("proc-amd");
    char home[400]; snprintf(home, sizeof home, "%s/home-lact", scratch());
    putf(home, ".cache/srs/root/boot-check/boot.txt", "boot_id=" FIX_BOOT_ID "\ncollected=1797670800\n");
    setenv("HOME", home, 1);
    putf(sysroot(), "etc/lact/config.yaml",
         "version: 5\ndaemon:\n  log_level: info\napply_settings_timer: 5\ngpus:\n  1002:7550-1EAE:8811-0000:03:00.0:\n"
         "    performance_level: manual\n    power_cap: 304.0\n    voltage_offset: -130\n");
    /* the seam is taken: the card's LACT values are there and do not match it */
    { bc_snap *s = newsnap(); bc_collect_user(s); val_is(s, "gpu1.od.voltage_mv", 1, BC_PART_USER, "-95 mV"); free(s); }
    setenv("SRS_TEST_BOOTCHECK_SETTLE_S", "6", 1);
    setenv("SRS_TEST_BOOTCHECK_SETTLE_STEP_S", "0.2", 1);
    char why[160] = "x";
    double t0 = mono_s();
    int w = bc_settle(BC_SETTLE_MAX_S, why, sizeof why);
    double el = mono_s() - t0;
    CHECK(el < 3 && w <= 3 && !why[0], "stale LACT values: settled on three equal reads (returned %d, took %.2f s, why \"%s\")", w, el, why);
    char p[500]; snprintf(p, sizeof p, "%s/etc/lact/config.yaml", sysroot()); unlink(p);
    unsetenv("SRS_TEST_BOOTCHECK_SETTLE_S"); unsetenv("SRS_TEST_BOOTCHECK_SETTLE_STEP_S");
    setenv("HOME", scratch(), 1);
}

static void t_boot_id(void)
{
    char id[33];
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "01234567-89AB-cdef-0123-456789ABCDEF", 1);
    CHECK(bc_boot_id(id) == 0 && !strcmp(id, FIX_BOOT_ID), "boot id: dashes removed, lower case (\"%s\")", id);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "0123456789abcdef0123456789abcdeZ", 1);
    CHECK(bc_boot_id(id) == -1 && !id[0], "boot id: not hex refused");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "0123456789abcdef", 1);
    CHECK(bc_boot_id(id) == -1, "boot id: too short refused");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
}

int main(void)
{
    t_short_exact();
    t_short_prefix();
    t_short_other();
    t_snap_roundtrip();
    t_snap_read_rejects();
    t_cmp_eclk_tolerance();
    t_cmp_unreadable_never_changes();
    t_cmp_added_removed();
    t_cmp_software_kind();
    t_label();
    t_cmp_parts();
    t_cmp_unread_group();
    t_snap_read_nul();
    t_il_decode();
    /* Task 5: made-up data only, every state folder in the scratch folder (never the real ~/.cache/srs and friends) */
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_BASE_CLOCK_MHZ", "104", 1);   /* cpu_clock measures once per process: never the real TSC here */
    { char d[400];
      setenv("HOME", scratch(), 1);
      snprintf(d, sizeof d, "%s/xdg-cache", scratch()); mkp(d); setenv("XDG_CACHE_HOME", d, 1);
      snprintf(d, sizeof d, "%s/xdg-data", scratch()); mkp(d); setenv("XDG_DATA_HOME", d, 1);
      snprintf(d, sizeof d, "%s/xdg-config", scratch()); mkp(d); setenv("XDG_CONFIG_HOME", d, 1);
      snprintf(d, sizeof d, "%s/xdg-runtime", scratch()); mkp(d); setenv("XDG_RUNTIME_DIR", d, 1);
      snprintf(d, sizeof d, "%s/pm-limit", scratch()); mkp(d); setenv("SRS_TEST_PM_LIMIT_DIR", d, 1); }
    if (!getenv("SRS_BURNERD_SOCKET")) setenv("SRS_BURNERD_SOCKET", "/nonexistent/srs-test-no-srs-burnerd.sock", 1);
    t_boot_id();
    t_collect_root_fixture();
    t_collect_root_other_boot();
    t_collect_root_sparse();
    t_collect_root_expo_unread();
    t_collect_user_live();
    t_collect_user_no_service();
    t_collect_user_intel();
    t_settle_cap();
    t_settle_stale_lact();
    { char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch()); if (system(cmd)) {} }
    printf("bootcheck-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
