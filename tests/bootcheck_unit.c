/* tests/bootcheck_unit.c - SRS 4.3: unit tests of Boot Check (bootcheck.h).
 * Task 1 (the shared scaffold): bc_short, the short names "settings changed since that run: FCLK, CO" uses (complete in
 * Task 1, stream D's tests need it); stream A (Task 2 on) adds the rest (Task 6: the per-boot store, good settings and
 * the once-per-change state, each test in its own scratch state folders). Build and run: make test-bootcheck
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../bootcheck.h"
#include "../bootcheck_share.h"   /* 4.3 Task 9: the helpers shared by the CLI, the report item and the page */
#include "../sec.h"               /* 4.3 Task 28: the [x3d] and [irqmap] report items */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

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
    short_is("os.x3d_mode", "X3D switch");   /* 4.3 Task 28 */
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

/* 4.3 final review: what the ending gained goes to the boot's file and comes back (the late watch, Refresh and the next
   process read it from there): the kind of a GPU-reset ending (B5), quiet_boots (B14), whole 255-character unit names */
static void t_snap_end_roundtrip(void)
{
    bc_snap *a = newsnap(), *b = newsnap();
    char p[512], s1[600], s2[600];
    snprintf(a->boot_id, sizeof a->boot_id, "0123456789abcdef0123456789abcdef");
    a->parts = BC_PART_END;
    be_result *e = &a->end;
    e->cls = BE_NO_SHUTDOWN; e->last_us = 1797590000000000LL; e->quiet_boots = 5;
    path_of(p, sizeof p, "snap-end.txt");
    CHECK(bc_snap_write(p, a) == 0 && bc_snap_read(p, b) == 0, "B14: write and read back");
    CHECK(b->end.cls == BE_NO_SHUTDOWN && b->end.quiet_boots == 5 && !b->end.from_root && !b->end.pstore, "B14: quiet_boots read back (%d)", b->end.quiet_boots);
    CHECK(be_notifies(&b->end, 0) == 0, "B14: ... and still does not notify");
    be_sentence(&a->end, s1, sizeof s1); be_sentence(&b->end, s2, sizeof s2);
    CHECK(!strcmp(s1, s2) && strstr(s2, "for the last 5 start-ups either"), "B14: the same sentence after the round trip");
    memset(e, 0, sizeof *e);
    e->cls = BE_GPU_RESET; e->kind = RH_RESTART; e->event_us = 1797589990000000LL; e->last_us = 1797590000000000LL; e->from_root = 1;
    memset(e->waiting, 'w', sizeof e->waiting - 1); memset(e->detail, 'd', sizeof e->detail - 1);
    CHECK(bc_snap_write(p, a) == 0 && bc_snap_read(p, b) == 0, "B5: write and read back");
    CHECK(b->end.cls == BE_GPU_RESET && b->end.kind == RH_RESTART && b->end.quiet_boots == 0, "B5: the kind of a GPU-reset ending read back (%d)", b->end.kind);
    be_sentence(&a->end, s1, sizeof s1); be_sentence(&b->end, s2, sizeof s2);
    CHECK(!strcmp(s1, s2) && !strstr(s2, "No shutdown was recorded"), "B5: the same sentence after the round trip (no \"No shutdown was recorded\")");
    CHECK(strlen(b->end.waiting) == 255 && strlen(b->end.detail) == 255 && !strcmp(a->end.waiting, b->end.waiting) && !strcmp(a->end.detail, b->end.detail),
          "a 255-character unit name comes back whole (%zu, %zu)", strlen(b->end.waiting), strlen(b->end.detail));
    free(a); free(b);
}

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

/* 4.3 final review (X7): the cut of an over-long text falls on a space, so an identifier at the cut (a resume=UUID=...
   value) is never stored as a fragment the redaction cannot know; the checksum of the whole still follows. A text with no
   space before the cut keeps none of its start */
static void t_collect_cmdline_cut(void)
{
    env_amd("proc-amd");
    static const char *const uuid = "1a2b3c4d-5e6f-4a1b-8c9d-0123456789ab";   /* made up */
    char dir[400], line[1200], want[BC_VAL];
    size_t o;
    snprintf(dir, sizeof dir, "%s/proc-cut", scratch());
    putf(dir, "cpuinfo", "processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: Made-Up CPU\n");
    /* the UUID starts near byte 110: about half of its 36 characters lie before the cut at byte 128 */
    o = (size_t)snprintf(line, sizeof line, "BOOT_IMAGE=/vmlinuz-linux root=/dev/mapper/root rw");
    while (o + 1 + strlen("resume=UUID=") < 110 - 4) o += (size_t)snprintf(line + o, sizeof line - o, " o=1");
    while (o + 1 + strlen("resume=UUID=") < 110) o += (size_t)snprintf(line + o, sizeof line - o, " q");
    snprintf(want, sizeof want, "%s", line);
    CHECK(o + 1 + strlen("resume=UUID=") < BC_VAL - 32 && o + 1 + strlen("resume=UUID=") + 36 > BC_VAL - 32, "fixture: the UUID lies across the cut (it starts at byte %zu)", o + 1 + strlen("resume=UUID="));
    o += (size_t)snprintf(line + o, sizeof line - o, " resume=UUID=%s quiet splash loglevel=3 nowatchdog made_up_option=1\n", uuid);
    CHECK(o > BC_VAL, "fixture: longer than an item holds");
    putf(dir, "cmdline", line);
    setenv("SRS_TEST_BOOTCHECK_PROC", dir, 1);
    bc_snap *s = newsnap();
    bc_collect_user(s);
    const bc_item *c = bc_snap_get(s, "os.cmdline");
    const char *cut = c ? strstr(c->val, "... (cut, check ") : NULL;
    CHECK(c && c->ok && cut, "cut with its checksum (\"%s\")", c ? c->val : "");
    CHECK(c && !strstr(c->val, "1a2b3c4d") && !strstr(c->val, "resume="), "no part of the UUID (or of its option) is kept (\"%s\")", c ? c->val : "");
    CHECK(cut && (size_t)(cut - c->val) == strlen(want) && !strncmp(c->val, want, strlen(want)), "the start is kept up to the last whole option (\"%s\")", c ? c->val : "");
    CHECK(cut && strlen(cut) == strlen("... (cut, check 00000000)") && strspn(cut + 16, "0123456789abcdef") == 8 && !strcmp(cut + 24, ")"),
          "the checksum suffix is whole (\"%s\")", cut ? cut : "");
    free(s);
    /* one option of 200 characters: no space to cut at, so none of it is kept */
    memset(line, 'a', 200); snprintf(line + 200, sizeof line - 200, "\n");
    putf(dir, "cmdline", line);
    s = newsnap();
    bc_collect_user(s);
    c = bc_snap_get(s, "os.cmdline");
    CHECK(c && c->ok && !strncmp(c->val, "... (cut, check ", 16) && strlen(c->val) == 25, "no space before the cut: only the note and the checksum (\"%s\")", c ? c->val : "");
    free(s);
    /* a cut that falls exactly between two options keeps every whole option before it */
    o = 0;
    for (int i = 0; i < 40; i++) o += (size_t)snprintf(line + o, sizeof line - o, "%sabc=%03d", i ? " " : "", i);   /* 7 characters and a space: byte 127 is a space */
    snprintf(line + o, sizeof line - o, "\n");
    putf(dir, "cmdline", line);
    s = newsnap();
    bc_collect_user(s);
    c = bc_snap_get(s, "os.cmdline");
    CHECK(c && c->ok && strstr(c->val, " abc=015... (cut, check ") && !strstr(c->val, "abc=016"), "a cut between two options keeps the 16 whole ones (\"%s\")", c ? c->val : "");
    free(s);
    env_amd("proc-amd");
}

/* 4.3.1: the Mesa version from the driver library's name (libgallium-<version>.so) and, for a build from git, the commit
   Mesa keeps as text in it; every case that is not one clear version stays "not readable here" */
static void mesa_is(int ok, const char *want, const char *what)
{
    bc_snap *s = newsnap();
    bc_collect_user(s);
    const bc_item *it = bc_snap_get(s, "os.mesa");
    CHECK(it && it->ok == ok && it->part == BC_PART_USER && !strcmp(it->val, want), "%s: ok %d \"%s\", want ok %d \"%s\"",
          what, it ? it->ok : -9, it ? it->val : "(absent)", ok, want);
    free(s);
}
static void t_collect_mesa(void)
{
    env_amd("proc-amd");
    char a[700], b[700], c[700], d[700], e[700];
    snprintf(a, sizeof a, "%s/usr/lib/libgallium-9.9.9-devel.so", sysroot());
    snprintf(b, sizeof b, "%s/usr/lib32/libgallium-9.9.9-devel.so", sysroot());
    snprintf(c, sizeof c, "%s/usr/lib64/libgallium-8.1.2.so", sysroot());
    snprintf(d, sizeof d, "%s/usr/lib/libgallium-.so", sysroot());
    snprintf(e, sizeof e, "%s/usr/lib/libgallium-drv.so", sysroot());
    mesa_is(0, "not readable here", "no Mesa library");
    putf(sysroot(), "usr/lib/libgallium-.so", "x");
    putf(sysroot(), "usr/lib/libgallium-drv.so", "9.9.9-devel (git-0123abcd45)");
    mesa_is(0, "not readable here", "names that hold no version are not Mesa's library");
    putf(sysroot(), "usr/lib/libgallium-9.9.9-devel.so", "ELF..llvmpipe (git-0123abcd45)..9.9.9-devel (git-0123abcd45)..Mesa 9.9.9-devel implementation error");
    mesa_is(1, "9.9.9-devel (git-0123abcd45)", "a build from git: the version and the commit");
    putf(sysroot(), "usr/lib32/libgallium-9.9.9-devel.so", "another build of the same version");
    mesa_is(1, "9.9.9-devel (git-0123abcd45)", "a 32-bit copy of the same version changes nothing");
    putf(sysroot(), "usr/lib/libgallium-9.9.9-devel.so", "Mesa 9.9.9-devel (git-12) and 9.9.9-devel (git-0123abcd45");
    mesa_is(1, "9.9.9-devel", "no whole commit id in the library: the version alone");
    putf(sysroot(), "usr/lib64/libgallium-8.1.2.so", "Mesa 8.1.2");
    mesa_is(0, "not readable here (more than one Mesa version is installed)", "two versions side by side");
    unlink(a); unlink(b);
    mesa_is(1, "8.1.2", "a release: the version");
    {   /* 4.3.1 review: the library is read in 1 MiB blocks; a commit text across a block border is found, one cut off
           at the end of the file is no commit, and a library that cannot be read is "not readable", not the version alone */
        static const char txt[] = "8.1.2 (git-0123abcd45)";
        const size_t at[] = { (1u << 20) - 9, (1u << 20) - 1, (1u << 20), (2u << 20) - 21, 5 };
        for (size_t i = 0; i < sizeof at / sizeof at[0]; i++) {
            FILE *f = fopen(c, "w");
            for (size_t k = 0; f && k < at[i]; k++) fputc(k % 97 ? 'a' : 0, f);
            if (f) { fputs(txt, f); for (int k = 0; k < 3000; k++) fputc('z', f); fclose(f); }
            char why[96];
            snprintf(why, sizeof why, "the commit text at offset %zu is found", at[i]);
            mesa_is(1, "8.1.2 (git-0123abcd45)", why);
        }
        FILE *f = fopen(c, "w");
        for (size_t k = 0; f && k < (1u << 20) + 77; k++) fputc('a', f);
        if (f) { fputs("8.1.2 (git-0123abcd45", f); fclose(f); }
        mesa_is(1, "8.1.2", "a commit text cut off at the end of the file: the version alone");
        f = fopen(c, "w");
        for (size_t k = 0; f && k < (1u << 20) + 77; k++) fputc('a', f);
        if (f) { fputs("8.1.2 (git-0123abcd45)", f); fclose(f); }
        mesa_is(1, "8.1.2 (git-0123abcd45)", "a whole commit text as the file's last bytes is found");
        f = fopen(c, "w");
        if (f) fclose(f);
        mesa_is(0, "not readable here (the Mesa library could not be read)", "an empty library file: not readable, never the version alone");
        putf(sysroot(), "usr/lib64/libgallium-8.1.2.so", "Mesa 8.1.2");
    }
    unlink(c); unlink(d); unlink(e);
    mesa_is(0, "not readable here", "the made-up root is as it was");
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
    CHECK(!bc_snap_get(s, "os.x3d_mode"), "a made-up /sys without amd_x3d_mode: no X3D switch item at all (no added/removed noise)");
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
    CHECK(!bc_snap_get(u, "os.x3d_mode"), "no made-up /sys: the X3D switch is not read (never this PC's amd_x3d_mode)");
    /* a made-up root of 200 characters or more is not used (gpu_tune.c would read the real cards with it): nothing read */
    { char lng[260]; memset(lng, 'x', sizeof lng); lng[0] = '/'; lng[230] = 0;
      setenv("SRS_TEST_SYSFS_ROOT", lng, 1);
      bc_snap *w = newsnap();
      bc_collect_user(w);
      CHECK(!bc_snap_get(w, "gpu0.vbios") && bc_snap_get(w, "os.amdgpu_fw") && !strcmp(bc_snap_get(w, "os.amdgpu_fw")->val, "test mode: the real PC is not read"),
            "an over-long made-up root: no card read (\"%s\")", bc_snap_get(w, "os.amdgpu_fw") ? bc_snap_get(w, "os.amdgpu_fw")->val : "");
      CHECK(!bc_snap_get(w, "os.x3d_mode"), "an over-long made-up root: the X3D switch is not read");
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
static void t_settle_service(void);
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

/* ---- 4.3 final review A1: the settle wait and SRS's GPU service ----
 * A stand-in service on a Unix socket in the scratch folder (one request line in, one answer line out, as srs-burnerd; it
 * touches nothing). fs_mode: 0 = it takes the connection and hangs up without an answer (a service that is still
 * starting: SRS sees "no whole answer in time" at once); 1 = it answers: status with a start-up profile of this user that is
 * on (applied in this start-up or not: fs_done), no card of its own, cpu_co_read with two cores. fs_done_after_ms /
 * fs_answer_after_ms (0 = never): the moment, counted from fs_t0, when fs_done / fs_mode turn 1 by themselves */
static int fs_fd = -1, fs_mode, fs_done, fs_stop;
static double fs_t0, fs_done_after_ms, fs_answer_after_ms;
static double mono_s(void);
static void *fs_run(void *arg)
{
    (void)arg;
    while (!__atomic_load_n(&fs_stop, __ATOMIC_RELAXED)) {
        struct pollfd pf = { fs_fd, POLLIN, 0 };
        char req[4096], ans[1024];
        ssize_t n;
        int c;
        if (poll(&pf, 1, 50) <= 0) continue;
        if ((c = accept(fs_fd, NULL, NULL)) < 0) continue;
        double ms = (mono_s() - fs_t0) * 1000;
        if (fs_done_after_ms > 0 && ms >= fs_done_after_ms) __atomic_store_n(&fs_done, 1, __ATOMIC_RELAXED);
        if (fs_answer_after_ms > 0 && ms >= fs_answer_after_ms) __atomic_store_n(&fs_mode, 1, __ATOMIC_RELAXED);
        if (!__atomic_load_n(&fs_mode, __ATOMIC_RELAXED)) { close(c); continue; }
        n = recv(c, req, sizeof req - 1, 0);
        req[n > 0 ? n : 0] = 0;
        if (strstr(req, "cpu_co_read"))
            snprintf(ans, sizeof ans, "{\"ok\":true,\"result\":{\"state\":\"ok\",\"codename\":20,\"family\":\"Raphael\",\"layout_verified\":true,"
                     "\"tries\":1,\"busy\":\"\",\"why\":\"\",\"cores\":[{\"core\":0,\"co\":-25},{\"core\":1,\"co\":-20}]}}\n");
        else if (strstr(req, "\"status\""))
            snprintf(ans, sizeof ans, "{\"ok\":true,\"result\":{\"service\":\"srs-burnerd\",\"version\":\"4.3.0\",\"mode\":\"tuning\","
                     "\"protocol_major\":1,\"protocol_minor\":10,\"capabilities\":[\"gpu-capabilities-v1\"],"
                     "\"boot_profile\":{\"name\":\"madeup\",\"pci\":\"0000:03:00.0\",\"state\":\"on\",\"yours\":true,"
                     "\"done_this_boot\":%s,\"skipped_this_boot\":false}}}\n", __atomic_load_n(&fs_done, __ATOMIC_RELAXED) ? "true" : "false");
        else snprintf(ans, sizeof ans, "{\"ok\":true,\"result\":{\"gpus\":[]}}\n");
        if (send(c, ans, strlen(ans), MSG_NOSIGNAL) < 0) {}
        close(c);
    }
    return NULL;
}
static double settle_s(int cap_s, char *why, size_t wn, int *w)   /* one bc_settle with the stand-in's clock started */
{
    char cap[16]; snprintf(cap, sizeof cap, "%d", cap_s);
    setenv("SRS_TEST_BOOTCHECK_SETTLE_S", cap, 1);
    setenv("SRS_TEST_BOOTCHECK_SETTLE_STEP_S", "0.2", 1);
    snprintf(why, wn, "x");
    double t0 = fs_t0 = mono_s();
    *w = bc_settle(BC_SETTLE_MAX_S, why, wn);
    return mono_s() - t0;
}
static void t_settle_service(void)
{
    char home[400], sock[300], as[600], why[160], *old = getenv("SRS_BURNERD_SOCKET") ? strdup(getenv("SRS_BURNERD_SOCKET")) : NULL;
    struct sockaddr_un a;
    pthread_t th;
    double el;
    int w;
    env_amd("proc-amd");
    snprintf(home, sizeof home, "%s/home-svc", scratch());
    putf(home, ".cache/srs/root/boot-check/boot.txt", "boot_id=" FIX_BOOT_ID "\ncollected=1797670800\n");
    setenv("HOME", home, 1);
    snprintf(sock, sizeof sock, "%s/fake-burnerd.sock", scratch());
    memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; snprintf(a.sun_path, sizeof a.sun_path, "%s", sock);
    unlink(sock);
    fs_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fs_fd < 0 || bind(fs_fd, (struct sockaddr *)&a, sizeof a) || listen(fs_fd, 16) || pthread_create(&th, NULL, fs_run, NULL)) {
        CHECK(0, "the stand-in service could not be started (%s)", strerror(errno));
        free(old);
        return;
    }
    setenv("SRS_BURNERD_SOCKET", sock, 1);
    /* the start-up profile's autostart entry, in the scratch XDG_CONFIG_HOME (main set it: never the real ~/.config) */
    snprintf(as, sizeof as, "%s/autostart/srs-burner-startup.desktop", getenv("XDG_CONFIG_HOME"));
    CHECK(!strncmp(as, scratch(), strlen(scratch())), "the autostart entry of this test is in the scratch folder");
    putf(getenv("XDG_CONFIG_HOME"), "autostart/srs-burner-startup.desktop", "[Desktop Entry]\nType=Application\n");

    /* 1. the profile is on, this user's, not applied yet, and the entry that asks for it is there: the wait does not end on
       equal reads (they are equal from the first one: 0.2 s apart, the cap 2 s) */
    fs_mode = 1; fs_done = 0; fs_done_after_ms = fs_answer_after_ms = 0;
    el = settle_s(2, why, sizeof why, &w);
    CHECK(el >= 1.5 && el <= 3.5 && !strcmp(why, "SRS's start-up GPU profile was not applied yet"),
          "profile not applied yet: waits for the cap (took %.2f s, returned %d, why \"%s\")", el, w, why);
    /* 2. applied 1 s into the wait: it ends soon after, well before the cap of 8 s */
    fs_done = 0; fs_done_after_ms = 1000;
    el = settle_s(8, why, sizeof why, &w);
    CHECK(el >= 0.9 && el < 4 && !why[0], "profile applied after 1 s: the wait ends then (took %.2f s, why \"%s\")", el, why);
    /* 3. applied from the start: two equal reads end it */
    fs_done = 1; fs_done_after_ms = 0;
    el = settle_s(8, why, sizeof why, &w);
    CHECK(el < 2 && !why[0], "profile already applied: two equal reads end it (took %.2f s, why \"%s\")", el, why);
    /* 4. not applied, but no autostart entry: nobody will ask for it in this session, so no wait for it */
    fs_done = 0;
    unlink(as);
    el = settle_s(8, why, sizeof why, &w);
    CHECK(el < 2 && !why[0], "profile not applied, no autostart entry: ends as without a profile (took %.2f s, why \"%s\")", el, why);
    /* 5. no socket at all (the service not set up), driver there, the profile's entry there: ends as today */
    putf(getenv("XDG_CONFIG_HOME"), "autostart/srs-burner-startup.desktop", "[Desktop Entry]\nType=Application\n");
    setenv("SRS_BURNERD_SOCKET", "/nonexistent/srs-test-no-srs-burnerd.sock", 1);
    el = settle_s(8, why, sizeof why, &w);
    CHECK(el < 3 && !why[0], "no socket (service not set up), driver and entry there: ends as today (took %.2f s, why \"%s\")", el, why);
    setenv("SRS_BURNERD_SOCKET", sock, 1);
    unlink(as);
    /* 6. the socket is there but the service does not answer yet, and the ryzen_smu driver is there (sysroot): the Curve
       Optimizer read must not be settled as "not readable". It answers 1 s in: the wait ends then, with CO read.
       (Last of the service cases: after an answer that did not come, gpu_tune.c leaves the status question alone for half a
       minute in this process; the CO read is asked every time) */
    fs_mode = 0; fs_answer_after_ms = 1000;
    el = settle_s(8, why, sizeof why, &w);
    CHECK(el >= 0.9 && el < 5 && !why[0], "service silent for 1 s, driver there: not settled until it answers (took %.2f s, why \"%s\")", el, why);
    { bc_snap *s = newsnap(); bc_collect_user(s);
      const bc_item *c0 = bc_snap_get(s, "cpu.co.0");
      CHECK(c0 && c0->ok && !strcmp(c0->val, "-25") && !bc_snap_get(s, "cpu.co"), "then Curve Optimizer is read (core 0 \"%s\")", c0 ? c0->val : "(absent)");
      free(s); }
    /* 7. it never answers: the cap ends the wait and says why */
    fs_mode = 0; fs_answer_after_ms = 0;
    el = settle_s(2, why, sizeof why, &w);
    CHECK(el >= 1.5 && el <= 4.5 && !strcmp(why, "SRS's GPU service had not answered yet"),
          "service never answers, driver there: the cap ends it (took %.2f s, why \"%s\")", el, why);
    /* 8. the same silent service without the ryzen_smu driver (and no autostart entry): nothing to wait for */
    { char nodrv[400]; snprintf(nodrv, sizeof nodrv, "%s/sys-nodrv", scratch()); mkp(nodrv);
      setenv("SRS_TEST_SYSFS_ROOT", nodrv, 1);
      el = settle_s(8, why, sizeof why, &w);
      CHECK(el < 3 && !why[0], "service silent, no driver: ends as today (took %.2f s, why \"%s\")", el, why); }
    env_amd("proc-amd");
    __atomic_store_n(&fs_stop, 1, __ATOMIC_RELAXED);
    pthread_join(th, NULL);
    close(fs_fd); unlink(sock);
    unlink(as);
    if (old) setenv("SRS_BURNERD_SOCKET", old, 1); else unsetenv("SRS_BURNERD_SOCKET");
    free(old);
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

/* ---- Task 6: the per-boot store, good settings, once per change ----
 * Each test has its own state folders in the scratch folder (XDG_CACHE_HOME / XDG_DATA_HOME / XDG_CONFIG_HOME), so nothing
 * lands in the real ~/.cache/srs, ~/.local/share/srs or ~/.config/srs and one test's boots never leak into the next. */
static char g_cache[700], g_data[700];
static void fresh_state(const char *name)
{
    char d[600];
    snprintf(d, sizeof d, "%s/st-%s/cache", scratch(), name); mkp(d); setenv("XDG_CACHE_HOME", d, 1);
    snprintf(d, sizeof d, "%s/st-%s/data", scratch(), name); mkp(d); setenv("XDG_DATA_HOME", d, 1);
    snprintf(d, sizeof d, "%s/st-%s/config", scratch(), name); mkp(d); setenv("XDG_CONFIG_HOME", d, 1);
    g_cache[0] = g_data[0] = 0;
    CHECK(bc_dirs(g_cache, sizeof g_cache, g_data, sizeof g_data) == 0, "%s: bc_dirs", name);
    size_t l = strlen(scratch());
    CHECK(!strncmp(g_cache, scratch(), l) && !strncmp(g_data, scratch(), l), "%s: state folders are in the scratch folder", name);
}
static const char *vof(const bc_snap *s, const char *k) { const bc_item *it = bc_snap_get(s, k); return it ? it->val : "(absent)"; }
static int okof(const bc_snap *s, const char *k) { const bc_item *it = bc_snap_get(s, k); return it ? it->ok : -1; }
static int partof(const bc_snap *s, const char *k) { const bc_item *it = bc_snap_get(s, k); return it ? it->part : -1; }
static void id_of(int n, char out[33]) { snprintf(out, 33, "%032x", (unsigned)n); }
/* one boot's snapshot: the root part (BIOS, FCLK, interleaving) and/or the user part (CO, PBO, eCLK, kernel) */
static bc_snap *boot_snap(const char *id, int parts)
{
    bc_snap *s = newsnap();
    snprintf(s->boot_id, sizeof s->boot_id, "%s", id);
    if (parts & BC_PART_ROOT) {
        bc_snap_set(s, "bios.version", BC_PART_ROOT, 1, "1817");
        bc_snap_set(s, "mem.fclk", BC_PART_ROOT, 1, "2033");
        bc_snap_set(s, "mem.interleave", BC_PART_ROOT, 1, "on");
        s->t_root = 1797670800;
    }
    if (parts & BC_PART_USER) {
        bc_snap_set(s, "cpu.co.3", BC_PART_USER, 1, "-15");
        bc_snap_set(s, "cpu.co.5", BC_PART_USER, 1, "-10");
        bc_snap_set(s, "cpu.eclk", BC_PART_USER, 1, "104.0");
        bc_snap_set(s, "os.kernel", BC_PART_USER, 1, "7.4.0");
        s->t_user = 1797670900;
    }
    s->parts = parts & (BC_PART_ROOT | BC_PART_USER);
    return s;
}
static void setv(bc_snap *s, const char *key, int ok, const char *val)   /* keeps the item's part (user for a new key) */
{
    const bc_item *it = bc_snap_get(s, key);
    bc_snap_set(s, key, it ? it->part : BC_PART_USER, ok, val);
}
static void drop_item(bc_snap *s, const char *key)
{
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->it[i].key, key)) { memmove(&s->it[i], &s->it[i + 1], (size_t)(s->n - i - 1) * sizeof s->it[0]); s->n--; return; }
}
static char *slurp(const char *path)   /* the whole file, or "" when missing (free it) */
{
    FILE *f = fopen(path, "r");
    char *b = calloc(1, 1 << 20);
    if (!b) exit(2);
    if (f) { size_t n = fread(b, 1, (1 << 20) - 1, f); b[n] = 0; fclose(f); }
    return b;
}
static int notified_has(const char *line)   /* notified.txt has this exact line */
{
    char p[800]; snprintf(p, sizeof p, "%s/notified.txt", g_data);
    char *b = slurp(p), want[300];
    snprintf(want, sizeof want, "\n%s\n", line);
    char *w = malloc(strlen(b) + 3); if (!w) exit(2);
    snprintf(w, strlen(b) + 3, "\n%s", b);
    int r = strstr(w, want) != NULL;
    free(w); free(b);
    return r;
}
static int notified_mentions(const char *key)   /* any "v <key> ..." line */
{
    char p[800]; snprintf(p, sizeof p, "%s/notified.txt", g_data);
    char *b = slurp(p), want[200];
    snprintf(want, sizeof want, "v %s ", key);
    int r = 0;
    for (char *q = b; q && *q; q = strchr(q, '\n') ? strchr(q, '\n') + 1 : NULL)
        if (!strncmp(q, want, strlen(want))) r = 1;
    free(b);
    return r;
}
static int count_snaps(void)   /* *.snap files in <cache>/boots */
{
    char cmd[900]; snprintf(cmd, sizeof cmd, "ls -1 '%s/boots' 2>/dev/null | grep -c '\\.snap$'", g_cache);
    FILE *p = popen(cmd, "r"); int n = -1;
    if (p) { if (fscanf(p, "%d", &n) != 1) n = -1; pclose(p); }
    return n;
}
static void boot_path(char *out, size_t n, int seq, const char *id) { snprintf(out, n, "%s/boots/%06d-%s.snap", g_cache, seq, id); }
/* bc_due against the stored good settings (no good settings: an empty comparison) */
static int due_now(const bc_snap *now, const bc_opts *o, bc_diffs *due)
{
    bc_snap *g = newsnap();
    bc_diffs *d = calloc(1, sizeof *d);
    if (!d) exit(2);
    if (bc_good(g) == 0) bc_compare(g, now, d);
    int r = bc_due(now, d, o, due);
    free(g); free(d);
    return r;
}
static int due_has(const bc_diffs *d, const char *key, const char *now)
{
    for (int i = 0; i < d->n; i++)
        if (!strcmp(d->d[i].key, key) && (!now || !strcmp(d->d[i].now, now))) return 1;
    return 0;
}
static const bc_opts OPTS0 = { 0, 0 };

/* the second bc_update of a boot with other values for parts already stored changes nothing: the first complete one wins */
static void t_update_first_wins(void)
{
    fresh_state("first");
    char a[33], why[200] = "x", p[900]; id_of(0xa1, a);
    bc_snap *s = boot_snap(a, BC_PART_ROOT | BC_PART_USER);
    CHECK(bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why) == (BC_PART_ROOT | BC_PART_USER), "first update stores both parts");
    CHECK(s->seq == 1 && s->parts == (BC_PART_ROOT | BC_PART_USER), "now: seq %d parts %d", s->seq, s->parts);
    boot_path(p, sizeof p, 1, a);
    struct stat st;
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0600, "boots/000001-<id>.snap, mode 0600");
    char *before = slurp(p);
    bc_snap *t = boot_snap(a, BC_PART_ROOT | BC_PART_USER);
    setv(t, "cpu.co.3", 1, "+5"); setv(t, "bios.version", 1, "1818"); t->t_user = 1797679999;
    CHECK(bc_update(t, BC_PART_ROOT | BC_PART_USER, why, sizeof why) == (BC_PART_ROOT | BC_PART_USER), "second update: same parts");
    char *after = slurp(p);
    CHECK(before[0] && !strcmp(before, after), "second update leaves the file unchanged");
    CHECK(bc_snap_get(t, "cpu.co.3") && !strcmp(vof(t, "cpu.co.3"), "-15") && !strcmp(vof(t, "bios.version"), "1817"),
          "now gets the stored (first) values back");
    CHECK(t->seq == 1 && t->t_user == 1797670900, "now: stored seq and t_user (%d, %lld)", t->seq, t->t_user);
    CHECK(count_snaps() == 1, "one file for the boot (%d)", count_snaps());
    bc_snap *u = newsnap();
    CHECK(bc_snap_for_boot(a, u) == 0 && !strcmp(vof(u, "cpu.co.3"), "-15") && u->seq == 1, "bc_snap_for_boot reads it");
    free(before); free(after); free(s); free(t); free(u);
}

/* a root cache from another start-up: its items are "not read yet for this start-up" on the page but never stored */
static void t_update_stale_root_cache(void)
{
    fresh_state("stale");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
    char rc[600]; snprintf(rc, sizeof rc, "%s/stale-root", scratch());
    putf(rc, "boot-check/boot.txt", "boot_id=fedcba9876543210fedcba9876543210\ncollected=1797600000\n");
    bc_snap *s = newsnap();
    bc_collect_root(rc, s);
    CHECK(!(s->parts & BC_PART_ROOT) && !strcmp(s->boot_id, FIX_BOOT_ID), "collector: no root part for another boot's cache");
    bc_snap_set(s, "cpu.co.3", BC_PART_USER, 1, "-15");
    s->parts |= BC_PART_USER;
    char why[200];
    CHECK(bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why) == BC_PART_USER, "only the user part is stored");
    CHECK(s->parts == BC_PART_USER, "now->parts = the parts stored (%d)", s->parts);
    CHECK(bc_snap_get(s, "bios.version") && !okof(s, "bios.version") && !strcmp(vof(s, "bios.version"), "not read yet for this start-up"),
          "now still shows the root items as not read yet");
    bc_snap *f = newsnap();
    CHECK(bc_snap_for_boot(FIX_BOOT_ID, f) == 0 && f->parts == BC_PART_USER, "stored parts: user only");
    CHECK(!bc_snap_get(f, "bios.version") && !bc_snap_get(f, "mem.interleave") && bc_snap_get(f, "cpu.co.3"), "no stale root item stored");
    char p[900]; boot_path(p, sizeof p, 1, FIX_BOOT_ID);
    char *b = slurp(p);
    CHECK(!strstr(b, "item root"), "the file has no root item");
    free(b); free(s); free(f);
}

/* the user part first (login before the root data), the root part added later, never replaced after that */
static void t_update_root_late(void)
{
    fresh_state("late");
    char b[33], why[200]; id_of(0xb2, b);
    bc_snap *s = boot_snap(b, BC_PART_USER);
    CHECK(bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why) == BC_PART_USER, "login: user part");
    bc_snap *t = boot_snap(b, BC_PART_ROOT | BC_PART_USER);
    setv(t, "cpu.co.3", 1, "+5");
    CHECK(bc_update(t, BC_PART_ROOT | BC_PART_USER, why, sizeof why) == (BC_PART_ROOT | BC_PART_USER), "late root part added");
    bc_snap *f = newsnap();
    CHECK(bc_snap_for_boot(b, f) == 0 && f->parts == (BC_PART_ROOT | BC_PART_USER) && f->t_root == 1797670800, "stored: both parts, t_root");
    CHECK(!strcmp(vof(f, "bios.version"), "1817") && !strcmp(vof(f, "cpu.co.3"), "-15"), "root added, user kept");
    CHECK(partof(f, "bios.version") == BC_PART_ROOT && partof(f, "cpu.co.3") == BC_PART_USER, "parts of the items kept");
    bc_snap *u = boot_snap(b, BC_PART_ROOT);
    setv(u, "bios.version", 1, "1818");
    bc_update(u, BC_PART_ROOT, why, sizeof why);
    CHECK(bc_snap_for_boot(b, f) == 0 && !strcmp(vof(f, "bios.version"), "1817") && f->seq == 1, "root part never replaced");
    CHECK(count_snaps() == 1, "still one file (%d)", count_snaps());
    free(s); free(t); free(u); free(f);
}

/* incomplete parts are not stored: a stale root cache, a BE_NOT_KNOWN end read as the user, a user part not wanted yet */
static void t_update_incomplete_not_stored(void)
{
    fresh_state("incomplete");
    char c[33], d[33], e[33], why[200]; id_of(0xc3, c); id_of(0xd4, d); id_of(0xe5, e);
    bc_snap *s = boot_snap(c, BC_PART_USER);
    bc_snap_set(s, "bios.version", BC_PART_ROOT, 0, "not read yet for this start-up");
    s->end.cls = BE_NOT_KNOWN; s->end.from_root = 0; snprintf(s->end.why, sizeof s->end.why, "journal not readable");
    s->parts |= BC_PART_END;
    CHECK(bc_update(s, BC_PART_ROOT | BC_PART_USER | BC_PART_END, why, sizeof why) == BC_PART_USER, "stale root + user-read not-known end: user only");
    bc_snap *f = newsnap();
    CHECK(bc_snap_for_boot(c, f) == 0 && f->parts == BC_PART_USER && !bc_snap_get(f, "bios.version"), "nothing incomplete stored");
    bc_snap *t = boot_snap(c, BC_PART_ROOT | BC_PART_USER);
    t->end.cls = BE_UNFINISHED; t->end.from_root = 0; t->parts |= BC_PART_END;
    CHECK(bc_update(t, BC_PART_ROOT | BC_PART_USER | BC_PART_END, why, sizeof why) == (BC_PART_ROOT | BC_PART_USER | BC_PART_END), "the real ones later are stored");
    CHECK(bc_snap_for_boot(c, f) == 0 && (f->parts & BC_PART_END) && f->end.cls == BE_UNFINISHED && bc_snap_get(f, "bios.version"), "stored end and root");
    /* 4.3 final review (B1): the root's "not known" is not final (its journal queries may have timed out at boot: a later
       reading can still answer), so it is not stored ... */
    bc_snap *u = boot_snap(d, BC_PART_ROOT);
    u->end.cls = BE_NOT_KNOWN; u->end.from_root = 1; snprintf(u->end.why, sizeof u->end.why, "journal not readable");
    u->parts |= BC_PART_END;
    CHECK(bc_update(u, BC_PART_ROOT | BC_PART_END, why, sizeof why) == BC_PART_ROOT, "B1: root's not-known end (journal not readable) is not stored");
    CHECK(bc_snap_for_boot(d, f) == 0 && !(f->parts & BC_PART_END), "B1: ... no ending on disk, so a later reading can answer");
    /* ... but "the journal keeps only this start-up" is: no later reading will find a start-up before this one */
    snprintf(u->end.why, sizeof u->end.why, "the journal keeps only this start-up");
    u->parts |= BC_PART_END;
    CHECK(bc_update(u, BC_PART_ROOT | BC_PART_END, why, sizeof why) == (BC_PART_ROOT | BC_PART_END), "root's \"the journal keeps only this start-up\" is stored");
    CHECK(bc_snap_for_boot(d, f) == 0 && f->end.cls == BE_NOT_KNOWN && f->end.from_root == 1 && !strcmp(f->end.why, "the journal keeps only this start-up"),
          "root's end read back");
    /* a part the caller does not want yet (settle not over) */
    bc_snap *v = boot_snap(e, BC_PART_USER);
    CHECK(bc_update(v, BC_PART_ROOT, why, sizeof why) == 0, "user part not wanted: nothing stored");
    CHECK(bc_snap_for_boot(e, f) == 0 && f->parts == 0 && f->n == 0, "the boot has its file (a seq) and no parts");
    bc_snap *w = boot_snap(e, BC_PART_USER);
    CHECK(bc_update(w, BC_PART_USER, why, sizeof why) == BC_PART_USER, "then wanted: stored");
    CHECK(bc_snap_for_boot(e, f) == 0 && f->seq == 3, "same file, seq 3 (%d)", f->seq);
    free(s); free(t); free(u); free(v); free(w); free(f);
}

/* no good settings yet: nothing is due, whatever the caller compared */
static void t_due_no_baseline(void)
{
    fresh_state("nobase");
    char a[33], b[33], why[200]; id_of(1, a); id_of(2, b);
    bc_snap *x = boot_snap(a, BC_PART_ROOT | BC_PART_USER), *y = boot_snap(b, BC_PART_ROOT | BC_PART_USER);
    setv(y, "mem.interleave", 1, "off");
    bc_update(y, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    bc_snap *g = newsnap();
    CHECK(bc_good(g) == -1, "no good.snap");
    bc_diffs *d = calloc(1, sizeof *d), *due = calloc(1, sizeof *due);
    if (!d || !due) exit(2);
    CHECK(bc_compare(x, y, d) == 1, "the caller's own comparison has a change");
    due->n = 99;
    CHECK(bc_due(y, d, &OPTS0, due) == 0 && due->n == 0, "no baseline: 0 due");
    free(x); free(y); free(g); free(d); free(due);
}

/* told once per value: due, marked, then quiet for the same value (same boot and the next boot) */
static void t_due_once_per_value(void)
{
    fresh_state("once");
    char a[33], b[33], c[33], why[200]; id_of(1, a); id_of(2, b); id_of(3, c);
    bc_snap *g = boot_snap(a, BC_PART_ROOT | BC_PART_USER);
    bc_update(g, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    CHECK(bc_accept_all(g) == 0, "accept all");
    bc_snap *x = newsnap();
    CHECK(bc_good(x) == 0 && !strcmp(vof(x, "mem.interleave"), "on"), "good.snap read back");
    char gp[800]; snprintf(gp, sizeof gp, "%s/good.snap", g_data);
    struct stat st; CHECK(stat(gp, &st) == 0 && (st.st_mode & 0777) == 0600, "good.snap in the data folder, 0600");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(b, BC_PART_ROOT | BC_PART_USER);
    setv(n, "mem.interleave", 1, "off");
    bc_update(n, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    CHECK(due_now(n, &OPTS0, due) == 1 && due_has(due, "mem.interleave", "off"), "changed: due (%d)", due->n);
    { bc_diffs *keys = calloc(1, sizeof *keys); if (!keys) exit(2);   /* keys only (Task 7's pending file): the value is now's */
      keys->n = 1; snprintf(keys->d[0].key, sizeof keys->d[0].key, "mem.interleave");
      CHECK(bc_mark_notified(n, keys, 0) == 0 && notified_has("v mem.interleave off"), "marked: notified.txt has now's value");
      free(keys); }
    CHECK(due_now(n, &OPTS0, due) == 0, "same boot, second login: not due");
    bc_snap *m = boot_snap(c, BC_PART_ROOT | BC_PART_USER);
    setv(m, "mem.interleave", 1, "off");
    bc_update(m, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    CHECK(due_now(m, &OPTS0, due) == 0, "next boot, same value: not due");
    free(g); free(x); free(n); free(m); free(due);
}

/* bad, told, back to good (the line goes), the same bad value again: told again; yet another value: told again */
static void t_due_returns_then_changes(void)
{
    fresh_state("returns");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    CHECK(bc_accept_all(g) == 0, "accept all");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(n, "mem.interleave", 1, "off");
    CHECK(due_now(n, &OPTS0, due) == 1, "bad: due");
    bc_mark_notified(n, due, 0);
    setv(n, "mem.interleave", 1, "on");
    CHECK(due_now(n, &OPTS0, due) == 0, "back to good: not due");
    CHECK(!notified_mentions("mem.interleave"), "back to good drops the notified line");
    setv(n, "mem.interleave", 1, "off");
    CHECK(due_now(n, &OPTS0, due) == 1 && due_has(due, "mem.interleave", "off"), "bad again: due again");
    bc_mark_notified(n, due, 0);
    setv(n, "mem.interleave", 1, "auto");
    CHECK(due_now(n, &OPTS0, due) == 1 && due_has(due, "mem.interleave", "auto"), "yet another value: due");
    free(g); free(n); free(due);
}

/* eCLK (measured, tolerance 0.5): notified again only past the tolerance from the notified value; good again only within 0.25 */
static void t_due_measured_hysteresis(void)
{
    fresh_state("hyst");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(g, "cpu.eclk", 1, "104.0");
    CHECK(bc_accept_all(g) == 0, "good eCLK 104.0");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(n, "cpu.eclk", 1, "104.4");
    CHECK(due_now(n, &OPTS0, due) == 0, "104.4: within the tolerance of good");
    setv(n, "cpu.eclk", 1, "104.6");
    CHECK(due_now(n, &OPTS0, due) == 1 && due_has(due, "cpu.eclk", "104.6"), "104.6: due");
    bc_mark_notified(n, due, 0);
    CHECK(notified_has("v cpu.eclk 104.6"), "notified 104.6");
    setv(n, "cpu.eclk", 1, "104.9");
    CHECK(due_now(n, &OPTS0, due) == 0, "104.9: within the tolerance of the notified 104.6");
    setv(n, "cpu.eclk", 1, "105.2");
    CHECK(due_now(n, &OPTS0, due) == 1 && due_has(due, "cpu.eclk", "105.2"), "105.2: due");
    bc_mark_notified(n, due, 0);
    setv(n, "cpu.eclk", 1, "104.25");
    CHECK(due_now(n, &OPTS0, due) == 0, "104.25: not due");
    CHECK(notified_has("v cpu.eclk 105.2"), "104.25 is not back to good (half the tolerance): line kept");
    setv(n, "cpu.eclk", 1, "104.2");
    CHECK(due_now(n, &OPTS0, due) == 0, "104.2: not due");
    CHECK(!notified_mentions("cpu.eclk"), "104.2 is back to good: line dropped");
    setv(n, "cpu.eclk", 1, "105.2");
    CHECK(due_now(n, &OPTS0, due) == 1, "105.2 again after good: due again");
    free(g); free(n); free(due);
}

/* an unreadable item is never due and never touches its notified line */
static void t_due_unreadable_keeps_notified(void)
{
    fresh_state("unread");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    CHECK(bc_accept_all(g) == 0, "accept all");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(n, "cpu.co.3", 1, "+5");
    CHECK(due_now(n, &OPTS0, due) == 1, "CO changed: due");
    bc_mark_notified(n, due, 0);
    setv(n, "cpu.co.3", 0, "not readable here (no srs-burnerd)");
    CHECK(due_now(n, &OPTS0, due) == 0, "CO unreadable: not due");
    CHECK(notified_has("v cpu.co.3 +5"), "unreadable keeps the notified line");
    drop_item(n, "cpu.co.3"); drop_item(n, "cpu.co.5");
    bc_snap_set(n, "cpu.co", BC_PART_USER, 0, "not readable here (no srs-burnerd)");
    CHECK(due_now(n, &OPTS0, due) == 0 && notified_has("v cpu.co.3 +5"), "unread CO group: not due, line kept");
    bc_snap *r = boot_snap(FIX_BOOT_ID, BC_PART_ROOT);   /* the user part not read at all */
    CHECK(due_now(r, &OPTS0, due) == 0 && notified_has("v cpu.co.3 +5"), "user part missing: not due, line kept");
    setv(n, "mem.fclk", 0, "PM table not readable");
    due_now(n, &OPTS0, due);
    bc_mark_notified(n, due, 0);
    CHECK(!notified_mentions("mem.fclk"), "an unreadable item never gets a notified line");
    bc_snap *m = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(m, "cpu.co.3", 1, "+5");
    CHECK(due_now(m, &OPTS0, due) == 0, "readable again, same +5: not due");
    free(g); free(n); free(r); free(m); free(due);
}

/* software items (and unknown keys) only with notify_software; unknown keys never */
static void t_due_software_off(void)
{
    fresh_state("software");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    CHECK(bc_accept_all(g) == 0, "accept all");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(n, "os.kernel", 1, "7.4.1");
    bc_snap_set(n, "future.thing", BC_PART_USER, 1, "hello");
    CHECK(due_now(n, &OPTS0, due) == 0, "kernel update, software off: not due");
    bc_opts on = { 0, 1 };
    CHECK(due_now(n, &on, due) == 1 && due_has(due, "os.kernel", "7.4.1"), "software on: the kernel is due, the unknown key is not (%d)", due->n);
    free(g); free(n); free(due);
}

/* "Keep this change": just those items into good, their notified lines gone; an unreadable key is not kept */
static void t_keep_one(void)
{
    fresh_state("keep");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    bc_snap_set(g, "gpu1.vbios", BC_PART_USER, 1, "113-OLD");
    CHECK(bc_accept_all(g) == 0, "accept all");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);   /* no gpu1: the card was taken out */
    setv(n, "cpu.co.3", 1, "+5"); setv(n, "mem.interleave", 1, "off"); setv(n, "cpu.co.5", 0, "not readable here");
    CHECK(due_now(n, &OPTS0, due) == 3, "three due (%d)", due->n);
    bc_mark_notified(n, due, 0);
    const char *const k1[] = { "cpu.co.3", "gpu1.vbios", "cpu.co.5" };
    CHECK(bc_keep(n, k1, 3) == 0, "keep");
    bc_snap *x = newsnap();
    CHECK(bc_good(x) == 0 && !strcmp(vof(x, "cpu.co.3"), "+5") && !strcmp(vof(x, "mem.interleave"), "on"),
          "good: CO kept, interleaving still the old good");
    CHECK(!bc_snap_get(x, "gpu1.vbios"), "a kept removal leaves good");
    CHECK(bc_snap_get(x, "cpu.co.5") && okof(x, "cpu.co.5") && !strcmp(vof(x, "cpu.co.5"), "-10"), "unreadable key not kept");
    CHECK(!notified_mentions("cpu.co.3") && !notified_mentions("gpu1.vbios") && notified_has("v mem.interleave off"), "kept lines dropped, others stay");
    bc_diffs *d = calloc(1, sizeof *d); if (!d) exit(2);
    CHECK(bc_compare(x, n, d) == 1 && !strcmp(d->d[0].key, "mem.interleave"), "one change left (%d)", d->n);
    free(g); free(n); free(x); free(d); free(due);
}

/* "These are my good settings": good = now, but an item unreadable now keeps its old good value (and its part) */
static void t_accept_all_keeps_unreadable(void)
{
    fresh_state("accept");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    CHECK(bc_accept_all(g) == 0, "first accept");
    bc_diffs *due = calloc(1, sizeof *due); if (!due) exit(2);
    bc_snap *n = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(n, "cpu.co.5", 1, "-20"); setv(n, "bios.version", 1, "1818");
    CHECK(due_now(n, &OPTS0, due) == 2, "two due");
    bc_mark_notified(n, due, 0);
    setv(n, "cpu.co.3", 1, "+5");
    due_now(n, &OPTS0, due);
    bc_mark_notified(n, due, 0);
    setv(n, "cpu.co.3", 0, "not readable here (no srs-burnerd)");
    CHECK(bc_accept_all(n) == 0, "second accept");
    bc_snap *x = newsnap();
    CHECK(bc_good(x) == 0, "good read");
    CHECK(okof(x, "cpu.co.3") && !strcmp(vof(x, "cpu.co.3"), "-15"), "unreadable now: old good kept");
    CHECK(!strcmp(vof(x, "cpu.co.5"), "-20") && !strcmp(vof(x, "bios.version"), "1818"), "the rest taken from now");
    CHECK(notified_has("v cpu.co.3 +5") && !notified_mentions("cpu.co.5") && !notified_mentions("bios.version"), "lines: unreadable kept, accepted dropped");
    /* a start-up without the root part: the root items of good stay, and good keeps the root part */
    bc_snap *u = boot_snap(FIX_BOOT_ID, BC_PART_USER);
    CHECK(bc_accept_all(u) == 0, "accept without root data");
    CHECK(bc_good(x) == 0 && (x->parts & BC_PART_ROOT) && bc_snap_get(x, "bios.version") && !strcmp(vof(x, "bios.version"), "1818"),
          "good keeps the root items and the root part");
    bc_snap *later = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    setv(later, "bios.version", 1, "1818");
    bc_diffs *d = calloc(1, sizeof *d); if (!d) exit(2);
    CHECK(bc_compare(x, later, d) == 0, "the next full start-up compares clean (%d)", d->n);
    free(g); free(n); free(x); free(u); free(later); free(d); free(due);
}

/* ordered by seq, never by time (an RTC reset); stray files in the folder are ignored */
static void t_history_order_by_seq(void)
{
    fresh_state("order");
    char x[33], y[33], z[33], p[900], why[200]; id_of(0x81, x); id_of(0x92, y); id_of(0xa3, z);
    char bd[800]; snprintf(bd, sizeof bd, "%s/boots", g_cache); mkp(bd);
    bc_snap *s = boot_snap(x, BC_PART_USER); s->seq = 8; s->t_user = 1797700000;
    boot_path(p, sizeof p, 8, x); CHECK(bc_snap_write(p, s) == 0, "seq 8 written");
    bc_snap *t = boot_snap(y, BC_PART_USER); t->seq = 9; t->t_user = 1797600000;   /* clock went back */
    boot_path(p, sizeof p, 9, y); CHECK(bc_snap_write(p, t) == 0, "seq 9 written");
    t->seq = 10; snprintf(p, sizeof p, "%s/000010-%s.snap.Ab12Cd", bd, y); bc_snap_write(p, t);   /* a writer's leftover */
    snprintf(p, sizeof p, "%s/notes.txt", bd); put_file(p, "hello\n");
    snprintf(p, sizeof p, "%s/12-%s.snap", bd, y); bc_snap_write(p, t);
    snprintf(p, sizeof p, "%s/000011-0123456789ABCDEF0123456789ABCDEF.snap", bd); bc_snap_write(p, t);
    bc_snap *h = calloc(10, sizeof *h); if (!h) exit(2);
    int n = bc_history(h, 10);
    CHECK(n == 2 && h[0].seq == 9 && !strcmp(h[0].boot_id, y) && h[1].seq == 8 && !strcmp(h[1].boot_id, x), "newest (seq 9) first (n %d)", n);
    bc_snap *pr = newsnap();
    CHECK(bc_prev(&h[0], pr) == 0 && pr->seq == 8, "prev of 9 is 8");
    CHECK(bc_prev(&h[1], pr) == -1, "nothing before 8");
    CHECK(bc_history(h, 1) == 1 && h[0].seq == 9, "max 1: the newest");
    bc_snap *u = boot_snap(z, BC_PART_USER);
    bc_update(u, BC_PART_USER, why, sizeof why);
    CHECK(u->seq == 10, "next boot: seq 10 (%d)", u->seq);
    boot_path(p, sizeof p, 10, z);
    CHECK(access(p, F_OK) == 0, "000010-<id>.snap");
    CHECK(bc_prev(u, pr) == 0 && pr->seq == 9, "prev of the new boot: 9");
    CHECK(bc_snap_for_boot(y, pr) == 0 && pr->seq == 9, "snap for boot y");
    CHECK(bc_snap_for_boot("../../../../etc/passwd", pr) == -1 && bc_snap_for_boot(NULL, pr) == -1, "bad boot IDs refused");
    CHECK(bc_snap_for_boot("fedcba9876543210fedcba9876543210", pr) == -1, "unknown boot: -1");
    free(s); free(t); free(h); free(pr); free(u);
}

/* at most BC_HISTORY_MAX boots kept; the oldest seq goes */
static void t_history_cap(void)
{
    fresh_state("cap");
    char id[33], why[200];
    for (int i = 1; i <= 31; i++) {
        id_of(0x1000 + i, id);
        bc_snap *s = boot_snap(id, BC_PART_ROOT | BC_PART_USER);
        bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
        free(s);
    }
    CHECK(count_snaps() == BC_HISTORY_MAX, "31 boots: %d files", count_snaps());
    bc_snap *s = newsnap();
    id_of(0x1001, id); CHECK(bc_snap_for_boot(id, s) == -1, "the oldest is gone");
    id_of(0x1002, id); CHECK(bc_snap_for_boot(id, s) == 0 && s->seq == 2, "the second oldest is there");
    bc_snap *h = calloc(40, sizeof *h); if (!h) exit(2);
    int n = bc_history(h, 40);
    CHECK(n == BC_HISTORY_MAX && h[0].seq == 31 && h[n - 1].seq == 2, "history: %d, %d .. %d", n, n ? h[0].seq : -1, n ? h[n - 1].seq : -1);
    free(s); free(h);
}

/* an ending that notifies is told once per boot */
static void t_end_due_once(void)
{
    fresh_state("end");
    char a[33], b[33], why[200]; id_of(0xe1, a); id_of(0xe2, b);
    bc_snap *s = boot_snap(a, BC_PART_ROOT | BC_PART_USER);
    s->end.cls = BE_UNFINISHED; s->end.from_root = 1; s->parts |= BC_PART_END;
    bc_update(s, BC_PART_ROOT | BC_PART_USER | BC_PART_END, why, sizeof why);
    /* be_notifies is stream B's (bootend.c); while it is still the scaffold stub (it says 0 for every ending) only the
       once-per-boot half can be checked here, and the line says so */
    be_result probe; be_input none; memset(&none, 0, sizeof none);
    be_classify(&none, &probe);
    int stub = !strcmp(probe.why, "not built yet");
    int want = be_notifies(&s->end, 0);
    if (stub) printf("note: bootend.c is still the stub (be_notifies 0): t_end_due_once checks the once-per-boot state only\n");
    else CHECK(want == 1, "be_notifies(unfinished) = 1");
    CHECK(bc_end_due(s, &OPTS0) == want, "unfinished end, not told yet: due %d", want);
    CHECK(bc_mark_notified(s, NULL, 1) == 0, "mark the end");
    char line[80]; snprintf(line, sizeof line, "end %s", a);
    CHECK(notified_has(line), "notified.txt: end <bootid>");
    CHECK(bc_end_due(s, &OPTS0) == 0, "same boot: not due again");
    bc_snap *t = boot_snap(b, BC_PART_ROOT | BC_PART_USER);
    t->end.cls = BE_UNFINISHED; t->end.from_root = 1; t->parts |= BC_PART_END;
    CHECK(bc_end_due(t, &OPTS0) == want, "another boot's ending: due %d", want);
    t->parts &= ~BC_PART_END;
    CHECK(bc_end_due(t, &OPTS0) == 0, "no ending stored: not due");
    t->parts |= BC_PART_END; t->end.cls = BE_NOT_KNOWN;
    CHECK(bc_end_due(t, &OPTS0) == 0, "not known: never due");
    free(s); free(t);
}

/* 4.3 final review (X6): an ending read as the user is stored (the login step cannot wait for ever), but srs-root's ending of
   the same start-up, which has more evidence (the pstore records, the whole journal), replaces it when it comes; srs-root's
   own is final. Told again only when the class changed to one that notifies; the same class is never told twice */
static void t_end_root_replaces_live(void)
{
    fresh_state("endx6");
    char a[33], b[33], c[33], d[33], why[200], line[120];
    id_of(0xf1, a); id_of(0xf2, b); id_of(0xf3, c); id_of(0xf4, d);
    const bc_opts clean_too = { 1, 0 };
    bc_snap *f = newsnap();
    /* a: read as the user "no shutdown" and told; srs-root's data then shows a kernel error (a pstore record) */
    bc_snap *s = boot_snap(a, BC_PART_USER);
    s->end.cls = BE_NO_SHUTDOWN; s->end.from_root = 0; s->end.last_us = 5; s->parts |= BC_PART_END;
    CHECK(bc_update(s, BC_PART_USER | BC_PART_END, why, sizeof why) == (BC_PART_USER | BC_PART_END), "X6: the ending read as the user is stored");
    CHECK(bc_end_due(s, &OPTS0) == 1, "X6: ... and due");
    CHECK(bc_mark_notified(s, NULL, 1) == 0 && bc_end_due(s, &OPTS0) == 0, "X6: told once");
    bc_snap *t = boot_snap(a, BC_PART_ROOT);
    t->end.cls = BE_PANIC; t->end.from_root = 1; t->end.pstore = 1; t->end.last_us = 5; t->parts |= BC_PART_END;
    bc_update(t, BC_PART_ROOT | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(a, f) == 0 && (f->parts & BC_PART_END) && f->end.cls == BE_PANIC && f->end.from_root == 1 && f->end.pstore == 1,
          "X6: srs-root's ending replaced the one read as the user (on disk: %s, from_root %d)", be_class_key(f->end.cls), f->end.from_root);
    CHECK(t->end.cls == BE_PANIC && t->end.from_root == 1, "X6: ... and the caller's view shows it");
    CHECK(bc_end_due(f, &OPTS0) == 1, "X6: the class changed to one that notifies and was not told: due again");
    CHECK(bc_mark_notified(f, NULL, 1) == 0 && bc_end_due(f, &OPTS0) == 0, "X6: told, then not again");
    snprintf(line, sizeof line, "end %s", a);
    CHECK(notified_has(line), "X6: notified.txt keeps its \"end <bootid>\" line");
    snprintf(line, sizeof line, "end.class %s panic", a);
    CHECK(notified_has(line), "X6: ... and the class told (\"end.class <bootid> panic\")");
    /* srs-root's ending is final: neither a later reading as the user nor another root reading replaces it */
    bc_snap *u = boot_snap(a, BC_PART_USER);
    u->end.cls = BE_UNFINISHED; u->end.from_root = 0; u->parts |= BC_PART_END;
    bc_update(u, BC_PART_USER | BC_PART_END, why, sizeof why);
    u->end.cls = BE_GPU_RESET; u->end.from_root = 1; u->parts |= BC_PART_END;
    bc_update(u, BC_PART_USER | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(a, f) == 0 && f->end.cls == BE_PANIC && f->end.from_root == 1, "X6: srs-root's ending is final (on disk: %s)", be_class_key(f->end.cls));
    free(s); free(t); free(u);
    /* b: the same class from srs-root: replaced (its evidence is kept), never told twice */
    s = boot_snap(b, BC_PART_USER);
    s->end.cls = BE_NO_SHUTDOWN; s->end.from_root = 0; s->parts |= BC_PART_END;
    bc_update(s, BC_PART_USER | BC_PART_END, why, sizeof why);
    bc_mark_notified(s, NULL, 1);
    t = boot_snap(b, BC_PART_ROOT);
    t->end.cls = BE_NO_SHUTDOWN; t->end.from_root = 1; t->end.gpu_resets = 2; t->parts |= BC_PART_END;
    bc_update(t, BC_PART_ROOT | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(b, f) == 0 && f->end.from_root == 1 && f->end.gpu_resets == 2, "X6: the same class from srs-root: stored in its place");
    CHECK(bc_end_due(f, &OPTS0) == 0, "X6: ... the same class is never told twice");
    free(s); free(t);
    /* c: told "no shutdown"; srs-root's files then show a finished shutdown: told only when clean endings are asked for */
    s = boot_snap(c, BC_PART_USER);
    s->end.cls = BE_NO_SHUTDOWN; s->end.from_root = 0; s->parts |= BC_PART_END;
    bc_update(s, BC_PART_USER | BC_PART_END, why, sizeof why);
    bc_mark_notified(s, NULL, 1);
    t = boot_snap(c, BC_PART_ROOT);
    t->end.cls = BE_CLEAN; t->end.certain = 1; t->end.from_root = 1; t->parts |= BC_PART_END;
    bc_update(t, BC_PART_ROOT | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(c, f) == 0 && f->end.cls == BE_CLEAN, "X6: srs-root says clean: stored");
    CHECK(bc_end_due(f, &OPTS0) == 0, "X6: ... a clean ending does not notify: not due");
    CHECK(bc_end_due(f, &clean_too) == 1, "X6: ... due when the user asked to be told about clean endings too");
    free(s); free(t);
    /* d: srs-root's "not known" never replaces a class read as the user */
    s = boot_snap(d, BC_PART_USER);
    s->end.cls = BE_UNFINISHED; s->end.from_root = 0; s->parts |= BC_PART_END;
    bc_update(s, BC_PART_USER | BC_PART_END, why, sizeof why);
    t = boot_snap(d, BC_PART_ROOT);
    t->end.cls = BE_NOT_KNOWN; t->end.from_root = 1; snprintf(t->end.why, sizeof t->end.why, "the journal keeps only this start-up"); t->parts |= BC_PART_END;
    bc_update(t, BC_PART_ROOT | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(d, f) == 0 && f->end.cls == BE_UNFINISHED && f->end.from_root == 0, "X6: srs-root's \"not known\" never replaces a class read as the user (on disk: %s)", be_class_key(f->end.cls));
    /* a notified.txt line without its class (written before this rule): told, whatever the class is now */
    {
        char p[800]; snprintf(p, sizeof p, "%s/notified.txt", g_data);
        snprintf(line, sizeof line, "end %s\n", d);
        put_file(p, line);
        t->end.cls = BE_PANIC; t->parts |= BC_PART_END;
        CHECK(bc_end_due(t, &OPTS0) == 0, "X6: an \"end <bootid>\" line with no class: not told again");
    }
    free(s); free(t); free(f);
}

/* X6 and B1 through bc_read_now (the window's Refresh, the command line): with an ending stored as the user read it, only
   srs-root's files are asked (never the journal again), and their answer takes its place; once srs-root's is stored it is
   not read again. A class srs-root could not finish (a query failed at boot) is no answer when the journal is not read */
static void t_read_now_root_replaces(void)
{
    static const char ID[] = "9a8b7c6d5e4f30211203f4e5d6c7b8a9";   /* (the made-up boot ID of the bootend fixtures) */
    char rc[500], cmd[1400], why[200];
    fresh_state("readx6");
    env_amd("proc-amd");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", ID, 1);
    snprintf(rc, sizeof rc, "%s/readx6-root", scratch()); mkp(rc);
    snprintf(cmd, sizeof cmd, "cp -r tests/bootend_fixtures/unfinished_frozen_pid1/boot-check tests/bootend_fixtures/unfinished_frozen_pid1/dmesg.txt '%s/'", rc);
    CHECK(system(cmd) == 0, "X6: the made-up srs-root data copied");
    bc_snap *s = boot_snap(ID, BC_PART_USER), *now = newsnap(), *f = newsnap();
    s->end.cls = BE_NO_SHUTDOWN; s->end.from_root = 0; s->parts |= BC_PART_END;
    bc_update(s, BC_PART_USER | BC_PART_END, why, sizeof why);
    CHECK(bc_read_now(now, ID, rc, 0, 1) == 0 && (now->parts & BC_PART_END) && now->end.from_root == 1 && now->end.cls == BE_UNFINISHED,
          "X6: bc_read_now, an ending stored as the user read it: srs-root's files are read (parts %d, %s, from_root %d)",
          now->parts, be_class_key(now->end.cls), now->end.from_root);
    bc_update(now, BC_PART_ROOT | BC_PART_USER | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(ID, f) == 0 && f->end.cls == BE_UNFINISHED && f->end.from_root == 1, "X6: ... and stored in its place (%s)", be_class_key(f->end.cls));
    CHECK(now->end.cls == BE_UNFINISHED && now->end.from_root == 1, "X6: ... and shown");
    CHECK(bc_read_now(now, ID, rc, 0, 1) == 0 && !(now->parts & BC_PART_END), "X6: srs-root's ending is stored: not read again");
    /* B1: prev-kernel.json failed at boot: the class is not final; with no journal reading here it is "not known", not stored */
    fresh_state("readb1");
    snprintf(cmd, sizeof cmd, "sed -i 's/^prev-kernel.json ok$/prev-kernel.json failed 124/' '%s/boot-check/status.txt' && grep -qx 'prev-kernel.json failed 124' '%s/boot-check/status.txt'", rc, rc);
    CHECK(system(cmd) == 0, "B1: status.txt says prev-kernel.json failed");
    CHECK(bc_read_now(now, ID, rc, 0, 1) == 0 && (now->parts & BC_PART_END) && now->end.cls == BE_NOT_KNOWN && now->end.why[0],
          "B1: bc_read_now without the journal: srs-root's unfinished class is \"not known\" (%s: %s)", be_class_key(now->end.cls), now->end.why);
    bc_update(now, BC_PART_ROOT | BC_PART_USER | BC_PART_END, why, sizeof why);
    CHECK(bc_snap_for_boot(ID, f) == 0 && !(f->parts & BC_PART_END), "B1: ... and not stored");
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
    free(s); free(now); free(f);
}

static double mono2(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
/* a child holds <data>/NAME (flock) for hold_s seconds; returns its pid once it holds it */
static pid_t hold_lock(const char *name, double hold_s)
{
    char p[800]; snprintf(p, sizeof p, "%s/%s", g_data, name);
    int pp[2];
    if (pipe(pp)) return -1;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(pp[0]);
        int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0 || flock(fd, LOCK_EX)) _exit(1);
        if (write(pp[1], "k", 1) != 1) _exit(1);
        struct timespec ts = { (time_t)hold_s, (long)((hold_s - (time_t)hold_s) * 1e9) };
        nanosleep(&ts, NULL);
        _exit(0);
    }
    close(pp[1]);
    char c = 0;
    if (pid < 0 || read(pp[0], &c, 1) != 1) { close(pp[0]); return -1; }
    close(pp[0]);
    return pid;
}

/* the login step's lock is another file: the page and --accept never wait for the settle */
static void t_locks_separate(void)
{
    fresh_state("locks");
    char why[200];
    pid_t pid = hold_lock("login.lock", 10);
    CHECK(pid > 0, "child holds login.lock");
    bc_snap *s = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    double t0 = mono2();
    int r = bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    int a = bc_accept_all(s);
    double el = mono2() - t0;
    CHECK(r == (BC_PART_ROOT | BC_PART_USER) && a == 0 && el < 1.0, "with login.lock held: bc_update + bc_accept_all in %.2f s", el);
    if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
    /* and state.lock is a real lock: held by another process, bc_update waits for it */
    pid = hold_lock("state.lock", 0.6);
    CHECK(pid > 0, "child holds state.lock");
    t0 = mono2();
    bc_update(s, BC_PART_ROOT | BC_PART_USER, why, sizeof why);
    el = mono2() - t0;
    CHECK(el >= 0.4, "with state.lock held: bc_update waited %.2f s", el);
    if (pid > 0) waitpid(pid, NULL, 0);
    free(s);
}

/* the short names of the settings, identity and measured items that differ, once each, in item-table order */
static void t_setting_changes(void)
{
    bc_snap *a = newsnap(), *b = newsnap();
    a->parts = b->parts = BC_PART_ROOT | BC_PART_USER;
    bc_snap_set(b, "cpu.co.3", BC_PART_USER, 1, "+5");   /* CO before FCLK in the snapshot */
    bc_snap_set(b, "cpu.co.5", BC_PART_USER, 1, "-5");
    bc_snap_set(b, "mem.fclk", BC_PART_ROOT, 1, "2100");
    bc_snap_set(b, "os.kernel", BC_PART_USER, 1, "7.4.1");
    bc_snap_set(b, "cpu.eclk", BC_PART_USER, 1, "104.3");
    bc_snap_set(b, "bios.version", BC_PART_ROOT, 1, "1817");
    bc_snap_set(b, "mem.interleave", BC_PART_ROOT, 0, "not read");
    bc_snap_set(a, "cpu.co.3", BC_PART_USER, 1, "-15");
    bc_snap_set(a, "cpu.co.5", BC_PART_USER, 1, "-10");
    bc_snap_set(a, "mem.fclk", BC_PART_ROOT, 1, "2033");
    bc_snap_set(a, "os.kernel", BC_PART_USER, 1, "7.4.0");
    bc_snap_set(a, "cpu.eclk", BC_PART_USER, 1, "104.0");
    bc_snap_set(a, "bios.version", BC_PART_ROOT, 1, "1817");
    bc_snap_set(a, "mem.interleave", BC_PART_ROOT, 1, "on");
    char out[200] = "x";
    int n = bc_setting_changes(a, b, out, sizeof out);
    CHECK(n == 2 && !strcmp(out, "FCLK, CO"), "setting changes \"%s\" (%d)", out, n);
    bc_snap_set(b, "bios.version", BC_PART_ROOT, 1, "1818");
    n = bc_setting_changes(a, b, out, sizeof out);
    CHECK(n == 3 && !strcmp(out, "BIOS, FCLK, CO"), "with BIOS \"%s\" (%d)", out, n);
    n = bc_setting_changes(a, a, out, sizeof out);
    CHECK(n == 0 && !out[0], "no changes: \"\"");
    CHECK(bc_setting_changes(NULL, b, out, sizeof out) == 0 && !out[0], "NULL: 0");
    free(a); free(b);
}

/* both options off by default; saved in $XDG_CONFIG_HOME/srs/boot-check.conf */
static void t_opts(void)
{
    fresh_state("opts");
    bc_opts o = { 7, 7 };
    CHECK(bc_opts_load(&o) == -1 && o.notify_clean == 0 && o.notify_software == 0, "no file: both off");
    bc_opts w = { 1, 0 };
    CHECK(bc_opts_save(&w) == 0, "save");
    char p[800]; snprintf(p, sizeof p, "%s/srs/boot-check.conf", getenv("XDG_CONFIG_HOME"));
    CHECK(access(p, F_OK) == 0, "boot-check.conf written");
    CHECK(bc_opts_load(&o) == 0 && o.notify_clean == 1 && o.notify_software == 0, "read back");
    w.notify_clean = 0; w.notify_software = 1; bc_opts_save(&w);
    CHECK(bc_opts_load(&o) == 0 && o.notify_clean == 0 && o.notify_software == 1, "read back 2");
}

/* ---- Task 8: the words (notification text, the report item, the JSON) ---- */
#include "../sec.h"
static void diff_add(bc_diffs *d, const char *key, int state, const char *was, const char *now)
{
    bc_diff *x = &d->d[d->n++];
    memset(x, 0, sizeof *x);
    snprintf(x->key, sizeof x->key, "%s", key);
    x->kind = bc_kind_of(key) < 0 ? BC_SOFTWARE : bc_kind_of(key);
    x->state = state;
    snprintf(x->was, sizeof x->was, "%s", was);
    snprintf(x->now, sizeof x->now, "%s", now);
}

static void t_notify_text(void)
{
    bc_snap *s = newsnap();
    bc_diffs *d = calloc(1, sizeof *d);
    char title[256], body[2048];
    bc_snap_set(s, "bios.version", BC_PART_ROOT, 1, "1817");
    bc_snap_set(s, "bios.date", BC_PART_ROOT, 1, "12/05/2026");
    bc_snap_set(s, "mem.interleave", BC_PART_ROOT, 1, "off");
    bc_snap_set(s, "cpu.co.3", BC_PART_USER, 1, "5");
    s->parts = BC_PART_ROOT | BC_PART_USER;
    /* three changes, the identity one listed first: settings come first all the same */
    diff_add(d, "bios.date", BC_D_CHANGED, "09/18/2026", "12/05/2026");
    diff_add(d, "mem.interleave", BC_D_CHANGED, "on", "off");
    diff_add(d, "cpu.co.3", BC_D_CHANGED, "-15", "5");
    bc_notify_text(s, d, 0, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(title, "Settings changed since your good settings"), "title (got \"%s\")", title);
    CHECK(!strcmp(body, "Changed since your good settings: memory interleaving OFF (was ON), Curve Optimizer core 3 +5 (was -15). "
                        "BIOS 1817 re-flashed (same version, new date)."), "body, the spec's wording (got \"%s\")", body);
    /* the same three and an unfinished shutdown: the ending's title, its sentence first, then the changes */
    s->end.cls = BE_UNFINISHED; s->end.from_root = 1; s->end.last_us = 0; s->end.event_us = 0; s->parts |= BC_PART_END;
    bc_notify_text(s, d, 1, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(title, "The last start-up did not end normally"), "ending's title (got \"%s\")", title);
    char sent[600]; be_sentence(&s->end, sent, sizeof sent);
    CHECK(!strncmp(body, sent, strlen(sent)) && body[strlen(sent)] == '\n', "body starts with the ending's sentence and a new line (got \"%s\")", body);
    CHECK(strstr(body, "\nChanged since your good settings: memory interleaving OFF (was ON), Curve Optimizer core 3 +5 (was -15). BIOS 1817 re-flashed") != NULL,
          "body has the changes too");
    /* the ending alone */
    bc_diffs *none = calloc(1, sizeof *none);
    bc_notify_text(s, none, 1, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(title, "The last start-up did not end normally") && !strcmp(body, sent), "ending alone: its sentence only (got \"%s\")", body);
    /* a clean ending told (the user asked for every ending): its own title */
    s->end.cls = BE_CLEAN; s->end.certain = 1;
    bc_notify_text(s, none, 1, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(title, "How the last start-up ended") && strstr(body, "ended normally"), "clean ending: \"%s\" / \"%s\"", title, body);
    /* nothing at all: empty */
    bc_notify_text(s, none, 0, title, sizeof title, body, sizeof body);
    CHECK(!title[0] && !body[0], "nothing due: no text");
    free(none); free(d); free(s);
}

static void t_notify_text_more(void)
{
    bc_snap *s = newsnap();
    bc_diffs *d = calloc(1, sizeof *d);
    char title[256], body[2048];
    bc_snap_set(s, "bios.version", BC_PART_ROOT, 1, "1818");
    s->parts = BC_PART_ROOT | BC_PART_USER;
    diff_add(d, "bios.version", BC_D_CHANGED, "1817", "1818");
    diff_add(d, "bios.date", BC_D_CHANGED, "12/05/2026", "12/20/2026");   /* the same flash: not named twice */
    diff_add(d, "gpu1.vbios", BC_D_REMOVED, "113-MADEUP-100", "");
    diff_add(d, "mem.fclk", BC_D_CHANGED, "2033", "2000");
    diff_add(d, "mem.expo", BC_D_CHANGED, "EXPO profile 1", "off");
    diff_add(d, "cpu.eclk", BC_D_CHANGED, "104.00 MHz", "100.00 MHz");
    diff_add(d, "gpu1.power_cap_w", BC_D_CHANGED, "374 W", "304 W");
    diff_add(d, "gpu1.od.voltage_mv", BC_D_CHANGED, "-95 mV", "0 mV");
    diff_add(d, "cpu.co.0", BC_D_CHANGED, "-25", "0");
    diff_add(d, "gpu2.vbios", BC_D_ADDED, "", "113-NEW");
    bc_notify_text(s, d, 0, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(body, "Changed since your good settings: FCLK (fabric clock) 2000 (was 2033), EXPO/XMP profile off (was EXPO profile 1), "
                        "base clock (eCLK) about 100 MHz (was about 104 MHz), GPU 1 power limit 304 W (was 374 W), GPU 1 voltage offset 0 mV (was -95 mV), "
                        "Curve Optimizer core 0 0 (was -25) and 3 more."),
          "six named, settings first, \"and 3 more\" (got \"%s\")", body);
    /* identity only: under the heading, BIOS version, a card gone and a card added */
    bc_diffs *e = calloc(1, sizeof *e);
    diff_add(e, "bios.version", BC_D_CHANGED, "1817", "1818");
    diff_add(e, "gpu1.vbios", BC_D_REMOVED, "113-MADEUP-100", "");
    diff_add(e, "gpu2.vbios", BC_D_ADDED, "", "113-NEW");
    bc_notify_text(s, e, 0, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(body, "Changed since your good settings: BIOS version 1818 (was 1817), GPU 1 VBIOS version gone (was 113-MADEUP-100), "
                        "GPU 2 VBIOS version 113-NEW (new)."), "identity only (got \"%s\")", body);
    /* software, when the user asked for it: its own sentence, after the settings */
    bc_diffs *f = calloc(1, sizeof *f);
    diff_add(f, "os.kernel", BC_D_CHANGED, "7.4-rc7", "7.4.0");
    diff_add(f, "mem.interleave", BC_D_CHANGED, "on", "off");
    bc_notify_text(s, f, 0, title, sizeof title, body, sizeof body);
    CHECK(!strcmp(body, "Changed since your good settings: memory interleaving OFF (was ON). Software: kernel 7.4.0 (was 7.4-rc7)."),
          "software last (got \"%s\")", body);
    /* 4.3 final review A3: the measured base clock is shown as "about N MHz" (the stored value keeps its two decimals);
       two values more than the tolerance apart that round to the same number get one decimal; a reason is not touched */
    {
        bc_diffs *g = calloc(1, sizeof *g);
        bc_item it;
        char w[96];
        diff_add(g, "cpu.eclk", BC_D_CHANGED, "103.60 MHz", "104.40 MHz");
        bc_notify_text(s, g, 0, title, sizeof title, body, sizeof body);
        CHECK(!strcmp(body, "Changed since your good settings: base clock (eCLK) about 104.4 MHz (was about 103.6 MHz)."),
              "eCLK, both round to 104: one decimal (got \"%s\")", body);
        memset(&it, 0, sizeof it);
        snprintf(it.key, sizeof it.key, "cpu.eclk"); it.ok = 1; snprintf(it.val, sizeof it.val, "104.00 MHz");
        bc_item_words(&it, w, sizeof w);
        CHECK(!strcmp(w, "about 104 MHz"), "eCLK as shown: about 104 MHz (got \"%s\")", w);
        it.ok = 0; snprintf(it.val, sizeof it.val, "not measurable on this PC");
        bc_item_words(&it, w, sizeof w);
        CHECK(strstr(w, "not measurable on this PC") && !strstr(w, "about"), "eCLK not measured: the reason, no \"about\" (got \"%s\")", w);
        free(g);
    }
    /* a small buffer: cut, still terminated */
    char small[40];
    bc_notify_text(s, d, 0, title, sizeof title, small, sizeof small);
    CHECK(strlen(small) < sizeof small, "small body buffer: terminated (%zu)", strlen(small));
    free(e); free(f); free(d); free(s);
}

static char *render_text(const bc_snap *now, const bc_snap *good, const bc_snap *prev)
{
    char *buf = NULL; size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    if (!f) exit(2);
    srs_out o; so_text_init(&o, f);
    bc_opts op = { 0, 0 };
    bc_render(&o, now, good, prev, &op);
    fclose(f);
    return buf;
}
static char *json_text(const bc_snap *now, const bc_snap *good, const bc_snap *prev)
{
    char *buf = NULL; size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    if (!f) exit(2);
    bc_json(f, now, good, prev);
    fclose(f);
    return buf;
}

static void t_render(void)
{
    bc_snap *now = newsnap(), *good = newsnap(), *prev = newsnap();
    snprintf(now->boot_id, sizeof now->boot_id, "%s", "0123456789abcdef0123456789abcdef");
    now->parts = BC_PART_ROOT | BC_PART_USER | BC_PART_END;
    bc_snap_set(now, "bios.version", BC_PART_ROOT, 1, "1817");
    bc_snap_set(now, "mem.interleave", BC_PART_ROOT, 0, "no read-only path on this CPU");
    bc_snap_set(now, "cpu.co", BC_PART_USER, 0, "SRS's GPU service is not set up or not running");
    bc_snap_set(now, "mem.fclk", BC_PART_USER, 0, "not an AMD CPU");
    bc_snap_set(now, "os.kernel", BC_PART_USER, 1, "7.4.0");
    bc_snap_set(now, "gpu0.power_cap_w", BC_PART_USER, 0, "card asleep");
    bc_snap_set(now, "gpu1.power_cap_w", BC_PART_USER, 1, "304 W");
    now->end.cls = BE_NOT_KNOWN; now->end.from_root = 1; snprintf(now->end.why, sizeof now->end.why, "the journal keeps only this start-up");
    /* first run: no good settings */
    char *t = render_text(now, NULL, NULL);
    CHECK(strstr(t, "Mark as my good settings?") != NULL, "first run offers \"Mark as my good settings?\"");
    CHECK(strstr(t, "nothing is reported as changed") != NULL, "first run: nothing reported as changed");
    CHECK(strstr(t, "How the last start-up ended is not known: the journal keeps only this start-up.") != NULL, "the ending's sentence");
    CHECK(strstr(t, "not readable here (no read-only path on this CPU)") && strstr(t, "not readable here (not an AMD CPU)"), "unreadable items say why");
    CHECK(strstr(t, "Curve Optimizer") && strstr(t, "not readable here (SRS's GPU service is not set up or not running)"), "the unread CO group is \"Curve Optimizer\"");
    CHECK(strstr(t, "card asleep") != NULL, "a sleeping card says so");
    CHECK(strstr(t, "No earlier start-up is stored yet.") != NULL, "no previous start-up");
    CHECK(!strstr(t, now->boot_id), "the boot ID is never printed");
    free(t);
    /* good settings and a previous start-up: the changes listed in both parts, the software one marked */
    good->parts = prev->parts = BC_PART_ROOT | BC_PART_USER;
    bc_snap_set(good, "bios.version", BC_PART_ROOT, 1, "1805");
    bc_snap_set(good, "os.kernel", BC_PART_USER, 1, "7.4-rc7");
    bc_snap_set(good, "gpu1.power_cap_w", BC_PART_USER, 1, "374 W");
    bc_snap_set(good, "mem.interleave", BC_PART_ROOT, 1, "on");
    bc_snap_set(prev, "bios.version", BC_PART_ROOT, 1, "1817");
    bc_snap_set(prev, "os.kernel", BC_PART_USER, 1, "7.4.0");
    bc_snap_set(prev, "gpu1.power_cap_w", BC_PART_USER, 1, "374 W");
    t = render_text(now, good, prev);
    const char *g = strstr(t, "Changed since your good settings"), *p = strstr(t, "Changed since the previous start-up");
    CHECK(g && p && g < p, "both parts, good settings first");
    CHECK(g && strstr(g, "GPU 1 power limit") && strstr(g, "was 374 W") && strstr(g, "BIOS version") && strstr(g, "was 1805"), "vs good: names the items");
    CHECK(g && p && strstr(g, "Kernel") && strstr(g, "Kernel") < p && strstr(t, "never notify on their own"), "vs good: the software update is listed, with the note");
    const char *e = strstr(t, "This start-up's settings");
    CHECK(p && e && strstr(p, "GPU 1 power limit") && strstr(p, "GPU 1 power limit") < e, "vs previous: the power limit");
    CHECK(p && e && (!strstr(p, "BIOS version") || strstr(p, "BIOS version") > e), "vs previous: not the BIOS (same as before)");
    CHECK(strstr(t, "Mark as my good settings?") == NULL, "with good settings: no offer");
    CHECK(strstr(t, "4 items were not compared") != NULL, "the unreadable items are counted as not compared (interleaving, CO, FCLK, the sleeping card)");
    free(t);
    /* the JSON: the same facts, no boot ID */
    t = json_text(now, good, prev);
    CHECK(t[0] == '{' && strstr(t, "\"vs_good\":{\"changes\":[") && strstr(t, "\"vs_previous\":{\"changes\":["), "json: vs_good and vs_previous");
    CHECK(strstr(t, "\"key\":\"gpu1.power_cap_w\",\"label\":\"GPU 1 power limit\",\"kind\":\"setting\",\"state\":\"changed\",\"was\":\"374 W\",\"now\":\"304 W\"") != NULL,
          "json: a change with its label, kind, state, was and now");
    CHECK(strstr(t, "\"class\":\"not-known\"") && strstr(t, "\"why\":\"the journal keeps only this start-up\""), "json: the ending");
    CHECK(strstr(t, "\"key\":\"mem.interleave\",\"label\":\"Memory interleaving\",\"kind\":\"setting\",\"part\":\"root\",\"readable\":false,\"why\":\"no read-only path on this CPU\"") != NULL,
          "json: an unreadable item with why");
    CHECK(!strstr(t, now->boot_id), "json: no boot ID");
    free(t);
    t = json_text(now, NULL, NULL);
    CHECK(strstr(t, "\"good\":null,\"vs_good\":null,\"vs_previous\":null") != NULL, "json, first run: nulls");
    free(t);
    free(now); free(good); free(prev);
}

/* 4.3 final review (X3): the previous start-up's journal text (the sentence with its waiting unit, client and detail, the
   why, the last warnings) is masked like the Problems page masks it - IP addresses and the user's name too - in the text,
   the JSON and the notification; a changed item's value is not (a dotted version such as 1.3.0.1 is no address) */
static void t_journal_text_masked(void)
{
    bc_snap *now = newsnap(), *good = newsnap();
    bc_diffs *d = calloc(1, sizeof *d);
    char title[256], body[2048];
    int keep = srs_redact;
    setenv("SRS_TEST_EXPLAIN_USER", "MYUSER", 1);
    now->parts = good->parts = BC_PART_ROOT | BC_PART_USER;
    now->parts |= BC_PART_END;
    bc_snap_set(now, "bios.version", BC_PART_ROOT, 1, "1.3.0.1");
    bc_snap_set(good, "bios.version", BC_PART_ROOT, 1, "1.2.0.3");
    diff_add(d, "bios.version", BC_D_CHANGED, "1.2.0.3", "1.3.0.1");
    now->end.cls = BE_UNFINISHED; now->end.from_root = 1; now->end.kind = RH_POWEROFF;
    snprintf(now->end.waiting, sizeof now->end.waiting, "home-MYUSER.mount");
    snprintf(now->end.client, sizeof now->end.client, "MYUSER");
    snprintf(now->end.detail, sizeof now->end.detail, "nfs: server 192.0.2.7 not responding");
    now->end.ntail = 2;
    snprintf(now->end.tail[0], sizeof now->end.tail[0], "sshd: Failed password for MYUSER from 192.0.2.44 port 22 ssh2");
    snprintf(now->end.tail[1], sizeof now->end.tail[1], "mount: /home/MYUSER/nas: connection to 2001:db8::17 timed out");
    for (int pass = 0; pass < 2; pass++) {
        srs_redact = pass == 0;
        char *t = render_text(now, good, NULL), *j = json_text(now, good, NULL);
        bc_notify_text(now, d, 1, title, sizeof title, body, sizeof body);
        bc_redact(body, sizeof body);   /* as the login step does before it hands the text over */
        if (pass == 0) {
            CHECK(!strstr(t, "MYUSER") && !strstr(t, "192.0.2.") && !strstr(t, "2001:db8"), "text, identifiers hidden: no user name, no IP address:\n%s", t);
            CHECK(strstr(t, "waiting for was home-XXXXXX.mount") && strstr(t, "Failed password for XXXXXX from XXX.X.X.XX port 22") && strstr(t, "/home/XXXXXX/nas"),
                  "text: the lines are there, masked:\n%s", t);
            CHECK(!strstr(j, "MYUSER") && !strstr(j, "192.0.2.") && !strstr(j, "2001:db8"), "json, identifiers hidden: no user name, no IP address: %s", j);
            CHECK(strstr(j, "\"waiting\":\"home-XXXXXX.mount\"") && strstr(j, "\"client\":\"XXXXXX\"") && strstr(j, "\"detail\":\"nfs: server XXX.X.X.X not responding\"")
                  && strstr(j, "Failed password for XXXXXX from XXX.X.X.XX port 22"), "json: the end object's strings, masked: %s", j);
            CHECK(!strstr(body, "MYUSER") && strstr(body, "waiting for was home-XXXXXX.mount"), "notification body: the sentence, masked (\"%s\")", body);
        } else {
            CHECK(strstr(t, "waiting for was home-MYUSER.mount") && strstr(t, "Failed password for MYUSER from 192.0.2.44 port 22") && strstr(t, "2001:db8::17"),
                  "text, identifiers shown: readable:\n%s", t);
            CHECK(strstr(j, "\"waiting\":\"home-MYUSER.mount\"") && strstr(j, "\"detail\":\"nfs: server 192.0.2.7 not responding\"") && strstr(j, "from 192.0.2.44 port"),
                  "json, identifiers shown: readable: %s", j);
            CHECK(strstr(body, "waiting for was home-MYUSER.mount"), "notification body, identifiers shown (\"%s\")", body);
        }
        /* a changed item's value is a setting, not journal text: a dotted version stays in both */
        CHECK(strstr(t, "1.3.0.1") && strstr(t, "1.2.0.3") && strstr(j, "\"was\":\"1.2.0.3\",\"now\":\"1.3.0.1\"") && strstr(body, "1.3.0.1 (was 1.2.0.3)"),
              "pass %d: the changed BIOS version 1.3.0.1 (was 1.2.0.3) is readable in the text, the JSON and the notification (\"%s\")", pass, body);
        free(t); free(j);
    }
    srs_redact = keep;
    unsetenv("SRS_TEST_EXPLAIN_USER");
    free(d); free(now); free(good);
}

/* the readers make no folder (the [bootcheck] item, a report run as root with the user's HOME): nothing stored, nothing made */
static void t_readers_make_no_folders(void)
{
    char home[600], c[700], d[700], w[800];
    snprintf(home, sizeof home, "%s/home-readers", scratch()); mkp(home);
    setenv("HOME", home, 1);
    snprintf(c, sizeof c, "%s/xc", home); setenv("XDG_CACHE_HOME", c, 1);
    snprintf(d, sizeof d, "%s/xd", home); setenv("XDG_DATA_HOME", d, 1);
    bc_snap *a = newsnap(), *b = newsnap();
    snprintf(a->boot_id, sizeof a->boot_id, "%s", "0123456789abcdef0123456789abcdef");
    a->parts = BC_PART_END; a->end.cls = BE_UNFINISHED;
    bc_opts o = { .notify_clean = 1, .notify_software = 1 };
    CHECK(bc_snap_for_boot(a->boot_id, b) == -1, "bc_snap_for_boot: nothing stored");
    CHECK(bc_good(b) == -1, "bc_good: none");
    CHECK(bc_prev(a, b) == -1, "bc_prev: none");
    CHECK(bc_history(b, 1) == 0, "bc_history: none");
    bc_end_due(a, &o);
    struct stat st;
    CHECK(stat(c, &st) == -1 && errno == ENOENT, "the readers made no cache folder");
    CHECK(stat(d, &st) == -1 && errno == ENOENT, "the readers made no data folder");
    snprintf(w, sizeof w, "%s/.cache/srs", home);
    CHECK(stat(w, &st) == -1, "nor anything under HOME");
    free(a); free(b);
}

/* Task 9: the helpers the command line, the report item and srs-gui's page share. bc_view stores nothing and makes no
   folder; bc_login_running makes none either; bc_accept_say refuses an ending alone with the CLI's sentence; bc_keep_say's
   sentences; bc_parts_notes words the "again" its caller gives */
static void t_shared_helpers(void)
{
    char home[600], c[700], d[700], msg[2000];
    snprintf(home, sizeof home, "%s/home-shared", scratch()); mkp(home);
    setenv("HOME", home, 1);
    snprintf(c, sizeof c, "%s/xc", home); setenv("XDG_CACHE_HOME", c, 1);
    snprintf(d, sizeof d, "%s/xd", home); setenv("XDG_DATA_HOME", d, 1);
    bc_snap *a = newsnap(), *g = newsnap();
    snprintf(a->boot_id, sizeof a->boot_id, "%s", "0123456789abcdef0123456789abcdef");
    bc_snap_set(a, "mem.interleave", BC_PART_ROOT, 1, "off");
    a->parts = BC_PART_ROOT | BC_PART_END;
    a->end.cls = BE_CLEAN;
    CHECK(bc_view(a) == 0, "bc_view: nothing stored, so no part is stored");
    CHECK(bc_snap_get(a, "mem.interleave") && !strcmp(bc_snap_get(a, "mem.interleave")->val, "off"), "bc_view keeps the item read now (shown)");
    CHECK(a->end.cls == BE_CLEAN, "bc_view keeps the ending read now");
    CHECK(!bc_login_running(), "no login step");
    struct stat st;
    CHECK(stat(c, &st) == -1 && stat(d, &st) == -1, "bc_view and bc_login_running made no folder");
    a->parts = BC_PART_END;
    CHECK(bc_accept_say(a, msg, sizeof msg) == 2 && !strcmp(msg, BCW_ACCEPT_NONE), "an ending alone: refused with the CLI's sentence");
    CHECK(stat(d, &st) == -1, "the refusal wrote nothing");
    bc_parts_notes(a, 0, 1, "Press it again", msg, sizeof msg);
    CHECK(strstr(msg, "only the start-up settings were marked as good. Press it again in a few minutes.") != NULL, "notes: the caller's \"again\" (%s)", msg);
    /* keep: good has interleaving on (root part), now off and stored */
    bc_snap_set(g, "mem.interleave", BC_PART_ROOT, 1, "on");
    bc_snap_set(g, "cpu.co.3", BC_PART_USER, 1, "-15");
    g->parts = BC_PART_ROOT;
    a->parts = BC_PART_ROOT;
    bc_snap_set(a, "cpu.co.3", BC_PART_USER, 1, "+5");
    const char *k2[2] = { "cpu.co.3", "bios.version" };
    CHECK(bc_keep_say(a, g, k2, 2, msg, sizeof msg) == 0, "bc_keep_say: done");
    CHECK(strstr(msg, "Curve Optimizer core 3: your good settings do not have that part yet") != NULL, "keep: a part the good settings lack (%s)", msg);
    CHECK(strstr(msg, "not in this start-up's settings; nothing kept.") != NULL, "keep: an item in neither");
    CHECK(stat(d, &st) == -1, "nothing kept: nothing written");
    free(a); free(g);
}

/* ---- Task 28: stream F in Boot Check and the report ----
 * os.x3d_mode: a SOFTWARE item of the user part, only when amd_x3d_vcache's amd_x3d_mode was read (x3d_mode_value 1); never
 * on a PC without the file, so other PCs never see "added" / "removed". Made-up roots only: a word this PC's switch can never
 * say ("t28madeup") proves the made-up file was read, not the real one. */
static void t_x3d_mode_item(void)
{
    char root[400], none[400];
    env_amd("proc-amd");
    snprintf(root, sizeof root, "%s/sys-x3d", scratch());
    putf(root, "sys/bus/platform/drivers/amd_x3d_vcache/AMDI0101:00/amd_x3d_mode", "t28madeup\n");
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    bc_snap *s = newsnap();
    bc_collect_user(s);
    val_is(s, "os.x3d_mode", 1, BC_PART_USER, "t28madeup");
    CHECK(bc_snap_get(s, "os.x3d_mode") && bc_snap_get(s, "os.x3d_mode")->kind == BC_SOFTWARE, "os.x3d_mode is a software item");
    putf(root, "sys/bus/platform/drivers/amd_x3d_vcache/AMDI0101:00/amd_x3d_mode", "cache\n");
    bc_snap *c = newsnap();
    bc_collect_user(c);
    val_is(c, "os.x3d_mode", 1, BC_PART_USER, "cache");
    CHECK(bc_kind_of("os.x3d_mode") == BC_SOFTWARE, "bc_kind_of(os.x3d_mode) = software (%d)", bc_kind_of("os.x3d_mode"));
    label_is("os.x3d_mode", "X3D cache preference switch");
    /* the platform-device path (a V-Cache driver bound under /sys/devices/platform/AMDI*) */
    snprintf(none, sizeof none, "%s/sys-x3d-platform", scratch());
    putf(none, "sys/devices/platform/AMDI0101:00/amd_x3d_mode", "frequency\n");
    setenv("SRS_TEST_SYSFS_ROOT", none, 1);
    bc_snap *p = newsnap();
    bc_collect_user(p);
    val_is(p, "os.x3d_mode", 1, BC_PART_USER, "frequency");
    /* no file: no item at all */
    snprintf(none, sizeof none, "%s/sys-x3d-none", scratch()); mkp(none);
    setenv("SRS_TEST_SYSFS_ROOT", none, 1);
    bc_snap *n = newsnap();
    bc_collect_user(n);
    CHECK(!bc_snap_get(n, "os.x3d_mode"), "no amd_x3d_mode file: no item (\"%s\")", vof(n, "os.x3d_mode"));
    CHECK(bc_snap_get(n, "cpu.model") != NULL, "...while the rest of the user part is still read");
    /* not due with the default options (software changes are shown on the page, not notified); due with the option on */
    fresh_state("x3dmode");
    bc_snap *g = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    bc_snap_set(g, "os.x3d_mode", BC_PART_USER, 1, "cache");
    CHECK(bc_accept_all(g) == 0, "accept all (switch = cache)");
    bc_snap *w = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    bc_snap_set(w, "os.x3d_mode", BC_PART_USER, 1, "frequency");
    bc_diffs *due = calloc(1, sizeof *due), *d = calloc(1, sizeof *d);
    if (!due || !d) exit(2);
    CHECK(bc_compare(g, w, d) == 1 && d->d[0].kind == BC_SOFTWARE && !strcmp(d->d[0].key, "os.x3d_mode"), "cache -> frequency is one software change (%d)", d->n);
    CHECK(due_now(w, &OPTS0, due) == 0 && !due_has(due, "os.x3d_mode", NULL), "default options: the switch is NOT due (%d)", due->n);
    bc_opts on = { 0, 1 };
    CHECK(due_now(w, &on, due) == 1 && due_has(due, "os.x3d_mode", "frequency"), "\"kernel and boot-option changes\" on: due (%d)", due->n);
    /* good settings from before the switch existed (an older SRS, or a kernel without the driver) + now with it: one ADDED
       software change, still not due with the default options */
    fresh_state("x3dmode-older");
    bc_snap *og = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    CHECK(!bc_snap_get(og, "os.x3d_mode"), "the older good settings have no X3D switch");
    CHECK(bc_accept_all(og) == 0, "accept all (no switch)");
    bc_snap *ow = boot_snap(FIX_BOOT_ID, BC_PART_ROOT | BC_PART_USER);
    bc_snap_set(ow, "os.x3d_mode", BC_PART_USER, 1, "cache");
    CHECK(bc_compare(og, ow, d) == 1 && d->d[0].state == BC_D_ADDED && d->d[0].kind == BC_SOFTWARE && !strcmp(d->d[0].key, "os.x3d_mode")
          && !strcmp(d->d[0].now, "cache"), "older good settings: exactly one ADDED software change (%d, state %d)", d->n, d->n ? d->d[0].state : -1);
    CHECK(due_now(ow, &OPTS0, due) == 0, "...not due with the default options (%d)", due->n);
    free(og); free(ow);
    env_amd("proc-amd");
    free(s); free(c); free(p); free(n); free(g); free(w); free(due); free(d);
}

/* a capture of what an item writes: the text, and how many pieces count as a value under the "nothing to show" rule of
   srs-gui's empty-item scan (gui_tabs.inc em_text: not bold, not a label, grey note or red error, not "-" / "none") */
typedef struct { char *buf; size_t n, cap; int vals; } t28cap;
static void t28_add(t28cap *c, const char *s)
{
    size_t l = strlen(s);
    if (c->n + l + 1 > c->cap) { c->cap = (c->n + l + 1) * 2; c->buf = realloc(c->buf, c->cap); if (!c->buf) exit(2); }
    memcpy(c->buf + c->n, s, l + 1); c->n += l;
}
/* (a subset of em_text: it does not copy em_text's "(none)", "n/a" and checkbox (☐ ☑) exclusions, nor its "srs-gui - "
   title-line rule; none of those appears in [x3d] or [irqmap]) */
static void t28_text(srs_out *o, int color, int bold, int mono, const char *s)
{
    t28cap *c = o->ctx; (void)mono;
    char t[512]; snprintf(t, sizeof t, "%s", s);
    char *a = t; while (*a == ' ') a++;
    if (*a && !bold && color != C_LABEL && color != C_GRAY && color != C_RED && strcmp(a, "-") && strcasecmp(a, "none")) c->vals++;
    t28_add(c, s);
}
static void t28_tab(srs_out *o) { t28_add(o->ctx, "\t"); }
static void t28_par(srs_out *o) { t28_add(o->ctx, "\n"); }
static void t28_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }
static char *t28_render(const char *id, const char *arg, int *vals)   /* the item's text (free it) */
{
    t28cap c = { NULL, 0, 0, 0 };
    srs_out o; memset(&o, 0, sizeof o);
    o.text = t28_text; o.tab = t28_tab; o.par = t28_par; o.tabs = t28_tabs; o.ctx = &c; o.gui = 1; o.arg = arg;
    t28_add(&c, "");
    const srs_item *it = srs_section_find(id);
    if (it) srs_section_render(it, &o);
    if (vals) *vals = c.vals;
    return c.buf;
}
static const char *ffix(const char *dir, const char *name)   /* absolute path of tests/DIR/NAME (F's fixtures, read only) */
{
    static char out[4][PATH_MAX]; static int k;
    char rel[300]; snprintf(rel, sizeof rel, "tests/%s/%s", dir, name);
    char *o = out[k++ & 3];
    if (!realpath(rel, o)) { printf("fixture %s missing (run from the repository root)\n", rel); exit(2); }
    return o;
}

/* [x3d]: a two-CCD X3D (made up: this PC has one CCD, so the second CCD's 32 MB can only come from the fixture) and a CPU
   without V-Cache, whose one sentence is a grey note - nothing to show, so srs-gui's empty-item scan hides the item */
static void t_x3d_report_item(void)
{
    const srs_item *it = srs_section_find("x3d");
    CHECK(it && !strcmp(it->title, "X3D V-Cache") && !strcmp(it->group, "cpu") && it->bucket == B_LINUX && it->fn && !it->live_ms && !it->needs_root,
          "the [x3d] row: X3D V-Cache, cpu group, Linux data");
    setenv("SRS_TEST_SYSFS_ROOT", ffix("x3d_fixtures", "2ccd-9950x3d"), 1);
    int v = -1;
    char *t = t28_render("x3d", NULL, &v);
    CHECK(strstr(t, "CCD 0: 96 MB, V-Cache; CCD 1: 32 MB") && strstr(t, "Cache preference switch (amd_x3d_mode): cache.") && v > 0,
          "two-CCD X3D: the CCDs, the switch, shown as values (%d): %s", v, t);
    free(t);
    setenv("SRS_TEST_SYSFS_ROOT", ffix("x3d_fixtures", "intel"), 1);
    t = t28_render("x3d", NULL, &v);
    CHECK(!strcmp(t, "This CPU has no 3D V-Cache.\n") && v == 0, "no V-Cache: the one sentence, as a note only (vals %d): \"%s\"", v, t);
    free(t);
    {   /* no L3 at all (a VM, an Arm board, a tree x3d_read finds nothing in): nothing to show either */
        char none[400];
        snprintf(none, sizeof none, "%s/sys-x3d-empty", scratch()); mkp(none);
        setenv("SRS_TEST_SYSFS_ROOT", none, 1);
        t = t28_render("x3d", NULL, &v);
        CHECK(v == 0, "no L3 found: no value text, so the tab is left out (vals %d): \"%s\"", v, t);
        free(t);
    }
    setenv("SRS_TEST_SYSFS_ROOT", ffix("x3d_fixtures", "1ccd-7800x3d"), 1);
    t = t28_render("x3d", NULL, &v);
    CHECK(strstr(t, "On a one-CCD CPU this switch has no effect.") && v > 0, "one CCD: the plain sentence, a value (%s)", t);
    free(t);
    env_amd("proc-amd");
}

/* [irqmap] on a made-up /proc (12 device interrupts of names this PC cannot have) and a stand-in systemctl: the 10 busiest,
   and every one with the item's argument "all" (what the GUI's Show all asks for) */
static void t_irqmap_report_item(void)
{
    const srs_item *it = srs_section_find("irqmap");
    CHECK(it && !strcmp(it->title, "Where Interrupts Land") && !strcmp(it->group, "cpu") && it->bucket == B_LINUX && it->fn && !it->needs_root,
          "the [irqmap] row: Where Interrupts Land, cpu group, Linux data");
    char root[400], text[4000], rel[200];
    snprintf(root, sizeof root, "%s/proc-t28", scratch());
    size_t o = (size_t)snprintf(text, sizeof text, "           CPU0       CPU1       CPU2       CPU3\n");
    for (int i = 0; i < 12; i++) {
        o += (size_t)snprintf(text + o, sizeof text - o, " %3d: %10d %10d %10d %10d  PCI-MSIX-0000:%02x:00.0 0-edge      t28madeup%d\n",
                              40 + i, (12 - i) * 1000, 7, 0, 0, i + 1, i);
        snprintf(rel, sizeof rel, "proc/irq/%d/smp_affinity_list", 40 + i); putf(root, rel, "0-3\n");
        snprintf(rel, sizeof rel, "proc/irq/%d/effective_affinity_list", 40 + i); putf(root, rel, "0\n");
    }
    snprintf(text + o, sizeof text - o, "LOC:   5   5   5   5   Local timer interrupts\n");
    putf(root, "proc/interrupts", text);
    setenv("SRS_TEST_PROC_ROOT", root, 1);
    setenv("SRS_TEST_SYSTEMCTL", ffix("irq_fixtures", "fake-systemctl"), 1);
    unsetenv("SRS_FAKE_IRQBALANCE");
    int v = -1;
    char *t = t28_render("irqmap", NULL, &v);
    CHECK(strstr(t, "irqbalance is not running (service inactive).") != NULL, "the stand-in systemctl answered (%s)", t);
    CHECK(strstr(t, "t28madeup0") && strstr(t, "t28madeup9") && !strstr(t, "t28madeup10") && !strstr(t, "t28madeup11"), "the 10 busiest only");
    CHECK(strstr(t, "Showing the 10 busiest of 12 device interrupts.") != NULL, "says 10 of 12 (%s)", t);
    CHECK(!strstr(t, "Local timer"), "never the timer line");
    free(t);
    t = t28_render("irqmap", "all", &v);
    CHECK(strstr(t, "t28madeup10") && strstr(t, "t28madeup11") && !strstr(t, "Showing the 10 busiest"), "\"all\": every one of the 12 (%s)", t);
    free(t);
    unsetenv("SRS_TEST_PROC_ROOT");
    unsetenv("SRS_TEST_SYSTEMCTL");
}

/* the folders: XDG first, ~/.cache and ~/.local/share when unset or not absolute; made 0700 */
static void t_dirs(void)
{
    char home[600]; snprintf(home, sizeof home, "%s/home-dirs", scratch()); mkp(home);
    setenv("HOME", home, 1);
    setenv("XDG_CACHE_HOME", "relative/cache", 1);
    unsetenv("XDG_DATA_HOME");
    char c[700], d[700], w[800];
    CHECK(bc_dirs(c, sizeof c, d, sizeof d) == 0, "bc_dirs");
    snprintf(w, sizeof w, "%s/.cache/srs/boot-check", home);
    CHECK(!strcmp(c, w), "cache fallback \"%s\"", c);
    snprintf(w, sizeof w, "%s/.local/share/srs/boot-check", home);
    CHECK(!strcmp(d, w), "data fallback \"%s\"", d);
    struct stat st;
    CHECK(stat(c, &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700, "cache folder 0700");
    CHECK(stat(d, &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700, "data folder 0700");
    CHECK(bc_dirs(c, 10, d, sizeof d) == -1, "too small a buffer: -1");
    setenv("HOME", scratch(), 1);   /* back to main's scratch folders, for the tests that come after */
    snprintf(w, sizeof w, "%s/xdg-cache", scratch()); setenv("XDG_CACHE_HOME", w, 1);
    snprintf(w, sizeof w, "%s/xdg-data", scratch()); setenv("XDG_DATA_HOME", w, 1);
    snprintf(w, sizeof w, "%s/xdg-config", scratch()); setenv("XDG_CONFIG_HOME", w, 1);
}

int main(void)
{
    t_short_exact();
    t_short_prefix();
    t_short_other();
    t_snap_roundtrip();
    t_snap_end_roundtrip();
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
    /* Task 8: the words */
    t_notify_text();
    t_notify_text_more();
    t_render();
    t_readers_make_no_folders();
    t_shared_helpers();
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
    t_collect_cmdline_cut();
    t_collect_mesa();
    t_journal_text_masked();   /* (after SRS_TESTING=1: the user's name is the made-up one) */
    t_collect_user_no_service();
    t_collect_user_intel();
    t_settle_cap();
    t_settle_stale_lact();
    /* Task 6 */
    t_update_first_wins();
    t_update_stale_root_cache();
    t_update_root_late();
    t_update_incomplete_not_stored();
    t_due_no_baseline();
    t_due_once_per_value();
    t_due_returns_then_changes();
    t_due_measured_hysteresis();
    t_due_unreadable_keeps_notified();
    t_due_software_off();
    t_keep_one();
    t_accept_all_keeps_unreadable();
    t_history_order_by_seq();
    t_history_cap();
    t_end_due_once();
    t_end_root_replaces_live();
    t_read_now_root_replaces();
    t_locks_separate();
    t_setting_changes();
    t_opts();
    t_dirs();
    /* Task 28 */
    t_x3d_mode_item();
    t_x3d_report_item();
    t_irqmap_report_item();
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", FIX_BOOT_ID, 1);
    t_settle_service();   /* 4.3 final review A1; last: see its case 6 */
    { char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch()); if (system(cmd)) {} }
    printf("bootcheck-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
