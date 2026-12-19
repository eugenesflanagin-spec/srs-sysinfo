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
    t_snap_read_nul();
    t_il_decode();
    { char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch()); if (system(cmd)) {} }
    printf("bootcheck-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
