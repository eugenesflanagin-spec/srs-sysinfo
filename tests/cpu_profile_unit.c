/* tests/cpu_profile_unit.c - chain D Task 9: CPU profiles (cpu_profile.c), pure code: text in, text out, files in a scratch folder.
 * No service, no real /sys, no request. Built with ASan + UBSan (make test-cpu-write).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_profile.h"
#include "burner_profile.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c, what) do { checks++; if (!(c)) { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static const char GOOD[] =
    "[CPU profile]\nname = Quiet\ncpu = AMD Ryzen 7 7800X3D 8-Core Processor\ncodename = 20\ncores = 8\nsaved = 2026-12-06 10:00\n"
    "[Curve Optimizer]\ncore0 = -10\ncore3 = -9\n[Limits]\nppt_w = 88\ntctl_c = 85\n"
    "[Boost]\nboost = on\nepp = balance_performance\nmax_mhz_core2 = 4800\n";

static void blank(cpw_profile *p) { memset(p, 0, sizeof *p); ctune_values_clear(&p->v); p->codename = -1; }

static int same(const cpw_profile *a, const cpw_profile *b)
{
    int i;
    if (strcmp(a->name, b->name) || strcmp(a->cpu, b->cpu) || strcmp(a->saved, b->saved) || a->codename != b->codename || a->ncores != b->ncores) return 0;
    for (i = 0; i < CT_MAX_CORES; i++) if (a->v.co[i] != b->v.co[i] || a->v.max_mhz[i] != b->v.max_mhz[i]) return 0;
    for (i = 0; i < CS_LIM_N; i++) if (a->v.lim[i] != b->v.lim[i]) return 0;
    return a->v.boost == b->v.boost && !strcmp(a->v.epp, b->v.epp);
}

static void t_prof_parse_good(void)
{
    cpw_profile p;
    char why[200] = "";
    CHECK(cpw_prof_parse(GOOD, &p, why, sizeof why) == 0, "the example file parses");
    CHECK(!strcmp(p.name, "Quiet") && p.codename == 20 && p.ncores == 8, "header fields");
    CHECK(p.v.co[0] == -10 && p.v.co[3] == -9 && p.v.co[1] == CS_CO_NONE, "CO values, others not set");
    CHECK(p.v.lim[CS_LIM_PPT] == 88 && p.v.lim[CS_LIM_TCTL] == 85 && p.v.lim[CS_LIM_TDC] == -1, "limits");
    CHECK(p.v.boost == 1 && !strcmp(p.v.epp, "balance_performance") && p.v.max_mhz[2] == 4800 && p.v.max_mhz[0] == -1, "boost, EPP, max clock");
    {   /* CRLF, comments, blank lines, odd spacing */
        char crlf[1024], *o = crlf;
        const char *s;
        for (s = GOOD; *s; s++) { if (*s == '\n') *o++ = '\r'; *o++ = *s; }
        *o = 0;
        CHECK(cpw_prof_parse(crlf, &p, why, sizeof why) == 0 && p.v.co[3] == -9, "CRLF is accepted");
        CHECK(cpw_prof_parse("# a comment\n\n[CPU profile]\n  name=Q  \n; another\n[Limits]\n\tppt_w\t=\t70\n", &p, why, sizeof why) == 0 && p.v.lim[0] == 70, "comments, blanks, spacing");
    }
}

static void t_prof_roundtrip(void)
{
    cpw_profile a, b;
    char txt[4096], why[200];
    int i;
    CHECK(cpw_prof_parse(GOOD, &a, why, sizeof why) == 0, "parse");
    CHECK(cpw_prof_format(&a, txt, sizeof txt) == 0, "format");
    CHECK(cpw_prof_parse(txt, &b, why, sizeof why) == 0, "parse of the formatted text");
    CHECK(same(&a, &b), "format then parse gives an equal profile");
    CHECK(!strstr(txt, "tdc_a") && !strstr(txt, "core1 "), "unset values stay unset (not written)");
    blank(&a); snprintf(a.name, sizeof a.name, "Full"); snprintf(a.cpu, sizeof a.cpu, "X"); a.codename = 20; a.ncores = 8;
    for (i = 0; i < 8; i++) { a.v.co[i] = -i * 5; a.v.max_mhz[i] = 4000 + i * 100; }
    for (i = 0; i < CS_LIM_N; i++) a.v.lim[i] = 60 + i;
    a.v.boost = 0; snprintf(a.v.epp, sizeof a.v.epp, "power");
    CHECK(cpw_prof_format(&a, txt, sizeof txt) == 0 && cpw_prof_parse(txt, &b, why, sizeof why) == 0 && same(&a, &b), "a full profile round-trips");
    CHECK(cpw_prof_format(&a, txt, 40) == -1, "a too small buffer is refused");
}

static void bad(const char *what, const char *text, const char *need)
{
    cpw_profile p;
    char why[300] = "";
    int rc = cpw_prof_parse(text, &p, why, sizeof why);
    checks++;
    if (rc != -1 || !why[0] || (need && !strstr(why, need))) { printf("  FAIL  refused: %s (rc %d, why \"%s\")\n", what, rc, why); fails++; }
}

static void t_prof_bad(void)
{
    static char big[70000];
    const char *H = "[CPU profile]\nname = Q\n";
    char t[512];
    bad("a positive CO", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = 3\n", "above 0");
    bad("an explicit +", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = +3\n", NULL);
    bad("CO below -50", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = -51\n", NULL);
    bad("-0", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = -0\n", NULL);
    bad("core99 with 8 cores", "[CPU profile]\nname = Q\ncores = 8\n[Curve Optimizer]\ncore99 = -5\n", "core99");
    bad("core256", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore256 = -5\n", NULL);
    bad("core05 (not canonical)", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore05 = -5\n", NULL);
    bad("ppt_w = abc", "[CPU profile]\nname = Q\n[Limits]\nppt_w = abc\n", "ppt_w");
    bad("ppt_w too high", "[CPU profile]\nname = Q\n[Limits]\nppt_w = 5000\n", NULL);
    bad("ppt_w 0", "[CPU profile]\nname = Q\n[Limits]\nppt_w = 0\n", NULL);
    bad("tctl above 115", "[CPU profile]\nname = Q\n[Limits]\ntctl_c = 116\n", NULL);
    bad("EPP with a space", "[CPU profile]\nname = Q\n[Boost]\nepp = balance power\n", "epp");
    bad("EPP not one of the four", "[CPU profile]\nname = Q\n[Boost]\nepp = default\n", NULL);
    bad("EPP number", "[CPU profile]\nname = Q\n[Boost]\nepp = 128\n", NULL);
    bad("boost = 2", "[CPU profile]\nname = Q\n[Boost]\nboost = 2\n", NULL);
    bad("max clock 99", "[CPU profile]\nname = Q\n[Boost]\nmax_mhz_core0 = 99\n", NULL);
    bad("max clock 10001", "[CPU profile]\nname = Q\n[Boost]\nmax_mhz_core0 = 10001\n", NULL);
    bad("duplicate key", "[CPU profile]\nname = Q\n[Limits]\nppt_w = 70\nppt_w = 80\n", "twice");
    bad("duplicate core", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore1 = -5\ncore1 = -6\n", "twice");
    bad("duplicate section", "[CPU profile]\nname = Q\n[Limits]\nppt_w = 70\n[Limits]\ntdc_a = 40\n", "twice");
    bad("unknown section", "[CPU profile]\nname = Q\n[Voltage]\nvcore = 1\n", "section");
    bad("unknown key", "[CPU profile]\nname = Q\n[Limits]\nfoo = 1\n", "foo");
    bad("key before a section", "name = Q\n", NULL);
    bad("junk line", "[CPU profile]\nname = Q\nthis is junk\n", NULL);
    bad("empty value", "[CPU profile]\nname = Q\n[Limits]\nppt_w =\n", NULL);
    bad("no name", "[CPU profile]\ncores = 8\n", "name");
    bad("a bad name", "[CPU profile]\nname = ../x\n", NULL);
    bad("a control byte", "[CPU profile]\nname = Q\ncpu = A\x01" "B\n", NULL);
    bad("a bare CR inside a line", "[CPU profile]\nname = Q\ncpu = A\rB\n", NULL);
    bad("an unclosed section", "[CPU profile\nname = Q\n", NULL);
    bad("a non-ASCII byte in cpu", "[CPU profile]\nname = Q\ncpu = \xc3\xa9\n", NULL);
    bad("codename not a number", "[CPU profile]\nname = Q\ncodename = x\n", NULL);
    bad("cores 0", "[CPU profile]\nname = Q\ncores = 0\n", NULL);
    snprintf(t, sizeof t, "%scpu = %0*d\n", H, 300, 1);
    bad("an overlong line", t, "long");
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
    {   size_t l = 0; int k = 0;   /* more than 64 KiB in short, valid-looking lines */
        l += (size_t)snprintf(big, sizeof big, "%s", H);
        while (l + 20 < sizeof big - 1) l += (size_t)snprintf(big + l, sizeof big - l, "# filler %d\n", k++);
        bad("more than 64 KiB", big, "64");
    }
    {   cpw_profile p; char why[100];
        CHECK(cpw_prof_parse(NULL, &p, why, sizeof why) == -1, "NULL text refused");
        CHECK(cpw_prof_parse("", &p, why, sizeof why) == -1, "empty text refused (no name)");
    }
}

static void t_prof_fits(void)
{
    cpw_profile p;
    char why[200] = "";
    CHECK(cpw_prof_parse(GOOD, &p, why, sizeof why) == 0, "parse");
    CHECK(cpw_prof_fits(&p, "AMD Ryzen 7 7800X3D 8-Core Processor", 20, 8, why, sizeof why) == 1, "the same CPU fits");
    p.ncores = 16; snprintf(p.cpu, sizeof p.cpu, "AMD Ryzen 9 7950X 16-Core Processor");
    CHECK(cpw_prof_fits(&p, "AMD Ryzen 7 7800X3D 8-Core Processor", 20, 8, why, sizeof why) == 0 && strstr(why, "made on another CPU") && strstr(why, "16 cores"), "another model does not fit, and says so");
    cpw_prof_parse(GOOD, &p, why, sizeof why);
    CHECK(cpw_prof_fits(&p, "AMD Ryzen 7 7800X3D 8-Core Processor", 20, 6, why, sizeof why) == 0 && strstr(why, "another CPU"), "another core count does not fit");
    CHECK(cpw_prof_fits(&p, "AMD Ryzen 7 7800X3D 8-Core Processor", 21, 8, why, sizeof why) == 0, "another codename does not fit");
    CHECK(cpw_prof_fits(&p, NULL, 20, 8, why, sizeof why) == 0, "an unknown CPU never fits");
    blank(&p); snprintf(p.name, sizeof p.name, "N");
    CHECK(cpw_prof_fits(&p, "X", 20, 8, why, sizeof why) == 0 && why[0], "a profile with no CPU recorded never fits");
}

static cpw_profile mk(void) { cpw_profile p; blank(&p); snprintf(p.name, sizeof p.name, "P"); return p; }

static void t_prof_plan_order(void)
{
    cpw_profile p = mk();
    ctune_values now;
    cpw_step s[40];
    int i, k;
    ctune_values_clear(&now);
    for (i = 0; i < 8; i++) now.co[i] = -10;
    now.n = 8; now.lim[CS_LIM_PPT] = 88; now.lim[CS_LIM_TCTL] = 80; now.boost = 1;
    p.v.co[0] = -5; p.v.co[1] = -20; p.v.lim[CS_LIM_PPT] = 70; p.v.lim[CS_LIM_TCTL] = 85; p.v.boost = 0;
    k = cpw_prof_plan(&p, &now, s, 40, NULL, 0);
    CHECK(k == 5, "five steps");
    if (k == 5) {
        CHECK(s[0].kind == CPW_STEP_CO && s[0].idx == 0 && s[0].value == -5, "1: core0 -5 (toward 0)");
        CHECK(s[1].kind == CPW_STEP_LIM && s[1].idx == CS_LIM_PPT && s[1].value == 70, "2: PPT 70 (lowered)");
        CHECK(s[2].kind == CPW_STEP_CO && s[2].idx == 1 && s[2].value == -20, "3: core1 -20 (away from 0)");
        CHECK(s[3].kind == CPW_STEP_LIM && s[3].idx == CS_LIM_TCTL && s[3].value == 85, "4: Tctl 85 (raised)");
        CHECK(s[4].kind == CPW_STEP_BOOST && s[4].value == 0, "5: boost 0");
    }
    /* boost, then EPP, then max clock per core, after everything else; an unknown now is the careful side (away / raised) */
    p = mk();
    snprintf(p.v.epp, sizeof p.v.epp, "power"); p.v.max_mhz[3] = 4000; p.v.max_mhz[1] = 3000; p.v.boost = 1; p.v.co[2] = -7; p.v.lim[CS_LIM_EDC] = 100;
    ctune_values_clear(&now);
    k = cpw_prof_plan(&p, &now, s, 40, NULL, 0);
    CHECK(k == 6, "six steps from an unknown now");
    if (k == 6) {
        CHECK(s[0].kind == CPW_STEP_CO && s[1].kind == CPW_STEP_LIM && s[2].kind == CPW_STEP_BOOST && s[3].kind == CPW_STEP_EPP && !strcmp(s[3].epp, "power"), "CO, limit, boost, EPP");
        CHECK(s[4].kind == CPW_STEP_MAX && s[4].idx == 1 && s[5].kind == CPW_STEP_MAX && s[5].idx == 3 && s[5].value == 4000, "max clocks ascending by core");
    }
    CHECK(cpw_prof_plan(&p, &now, s, 5, NULL, 0) == -1, "too many steps: -1");
    p = mk(); p.v.co[0] = 4;
    { char pw[200] = ""; CHECK(cpw_prof_plan(&p, &now, s, 40, pw, sizeof pw) == -2 && strstr(pw, "above 0"), "a positive CO in a hand-made profile plans nothing, and says why"); }
    p = mk(); p.v.lim[CS_LIM_PPT] = 99999;
    CHECK(cpw_prof_plan(&p, &now, s, 40, NULL, 0) == -2, "a limit out of range plans nothing");
    p = mk(); snprintf(p.v.epp, sizeof p.v.epp, "default");
    CHECK(cpw_prof_plan(&p, &now, s, 40, NULL, 0) == -2, "an EPP word outside the four plans nothing");
}

static void t_prof_plan_skip_equal(void)
{
    cpw_profile p = mk();
    ctune_values now;
    cpw_step s[10];
    ctune_values_clear(&now);
    now.co[0] = -10; now.lim[CS_LIM_PPT] = 88; now.boost = 1; snprintf(now.epp, sizeof now.epp, "power"); now.max_mhz[2] = 4800;
    p.v.co[0] = -10; p.v.lim[CS_LIM_PPT] = 88; p.v.boost = 1; snprintf(p.v.epp, sizeof p.v.epp, "power"); p.v.max_mhz[2] = 4800;
    CHECK(cpw_prof_plan(&p, &now, s, 10, NULL, 0) == 0, "values equal to now give no step");
    CHECK(cpw_prof_plan(&p, &now, s, 0, NULL, 0) == 0, "and none with max 0");
}

static void t_prof_compare(void)
{
    cpw_profile p = mk();
    ctune_values st, now;
    char b[2048];
    ctune_values_clear(&st); ctune_values_clear(&now);
    p.v.co[0] = -10; p.v.lim[CS_LIM_PPT] = 88; p.v.boost = 1; snprintf(p.v.epp, sizeof p.v.epp, "power"); p.v.max_mhz[2] = 4800;
    st.co[0] = -5; st.lim[CS_LIM_PPT] = 120; st.boost = 1;
    now.co[0] = -8; now.lim[CS_LIM_PPT] = 100; now.boost = 0; snprintf(now.epp, sizeof now.epp, "balance_power");
    cpw_prof_compare_text(&p, &st, &now, b, sizeof b);
    CHECK(strstr(b, "Profile") && strstr(b, "BIOS") && strstr(b, "Now"), "three columns, BIOS on the start column");
    CHECK(strstr(b, "Core 0") && strstr(b, "-10") && strstr(b, "-5") && strstr(b, "-8"), "a CO row with all three values");
    CHECK(strstr(b, "88") && strstr(b, "120") && strstr(b, "100"), "a limit row");
    CHECK(strstr(b, "power") && strstr(b, "balance_power") && strstr(b, "4800"), "EPP and max clock rows");
    cpw_prof_compare_text(&p, NULL, NULL, b, sizeof b);
    CHECK(strstr(b, "BIOS") && strstr(b, "-10"), "NULL start / now are shown as unknown, not a crash");
    cpw_prof_compare_text(&p, &st, &now, b, 20);
    CHECK(strlen(b) < 20, "a small buffer is cut, not overrun");
}

static void t_prof_names(void)
{
    cpw_profile p = mk();
    char why[200], d[400], path[600];
    struct stat sb;
    snprintf(p.cpu, sizeof p.cpu, "X"); p.ncores = 8; p.codename = 20; p.v.lim[0] = 70;
    snprintf(p.name, sizeof p.name, "../x");
    CHECK(cpw_prof_save(&p, 0, why, sizeof why) == -1 && why[0], "../x refused on save");
    CHECK(cpw_prof_load("../x", &p, why, sizeof why) == -1, "../x refused on load");
    CHECK(cpw_prof_load("a/b", &p, why, sizeof why) == -1 && cpw_prof_load(".hidden", &p, why, sizeof why) == -1 && cpw_prof_load("..", &p, why, sizeof why) == -1, "separators and dot names refused");
    CHECK(cpw_prof_delete("../x", why, sizeof why) == -1 && cpw_prof_rename("../x", "y", why, sizeof why) == -1, "delete / rename refuse it");
    snprintf(p.name, sizeof p.name, "ok");
    CHECK(cpw_prof_rename("ok", "../y", why, sizeof why) == -1, "rename to ../y refused");
    cpw_prof_dir(d, sizeof d, 0);
    snprintf(path, sizeof path, "%s/../x.srscpu", d);
    CHECK(stat(path, &sb) != 0, "nothing was written outside the folder");
}

static void t_prof_save_positive_start(void)
{
    ctune_values st;
    cpw_profile p, q;
    char note[300] = "", txt[4096], why[200];
    int i, k;
    ctune_values_clear(&st);
    st.n = 8;
    for (i = 0; i < 8; i++) st.co[i] = -i;
    st.co[5] = 3;
    st.lim[CS_LIM_PPT] = 120; st.boost = 1;
    blank(&p); snprintf(p.name, sizeof p.name, "BIOS"); snprintf(p.cpu, sizeof p.cpu, "X"); p.codename = 20;
    k = cpw_prof_from_values(&st, &p, note, sizeof note);
    CHECK(k == 1, "one CO not saved");
    CHECK(p.v.co[5] == CS_CO_NONE && p.v.co[4] == -4, "core 5 is not set, the others are kept");
    CHECK(strstr(note, "core5: BIOS CO +3 is not saved (SRS never sets a CO above 0)"), "the note says it");
    CHECK(cpw_prof_format(&p, txt, sizeof txt) == 0, "it formats");
    CHECK(strstr(txt, "# core5: BIOS CO +3 is not saved (SRS never sets a CO above 0)\n") && !strstr(txt, "core5 ="), "the comment line is in the file, no core5 value");
    CHECK(cpw_prof_parse(txt, &q, why, sizeof why) == 0 && q.v.co[5] == CS_CO_NONE && q.v.co[6] == -6, "the file parses back");
    st.co[1] = 9; st.co[2] = -99;
    blank(&p); snprintf(p.name, sizeof p.name, "B2"); p.v.co[0] = -1;
    CHECK(cpw_prof_from_values(&st, &p, note, sizeof note) == 3 && strstr(note, "; ") && p.v.co[1] == CS_CO_NONE && p.v.co[2] == CS_CO_NONE, "several: joined, out-of-range also not saved");
    CHECK(cpw_prof_format(&p, txt, sizeof txt) == 0 && cpw_prof_parse(txt, &q, why, sizeof why) == 0, "and still a valid file");
    /* the note field cannot be used to smuggle a line into the file */
    snprintf(p.notes, sizeof p.notes, "# ok\n[Curve Optimizer]\ncore0 = 5\n");
    CHECK(cpw_prof_format(&p, txt, sizeof txt) == -1, "a notes line that is not a comment is refused by the formatter");
}

static void t_prof_polish(void)
{
    cpw_profile p = mk(), q, r;
    ctune_values st;
    char why[300] = "", note[400] = "", d[400];
    const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");
    /* M-7: two names, one slug */
    snprintf(p.name, sizeof p.name, "A b"); snprintf(p.cpu, sizeof p.cpu, "X"); p.ncores = 8; p.codename = 20; p.v.lim[0] = 70;
    CHECK(cpw_prof_save(&p, 0, why, sizeof why) == 0, "save A b");
    q = p; snprintf(q.name, sizeof q.name, "A-b"); q.v.lim[0] = 80;
    CHECK(cpw_prof_save(&q, 1, why, sizeof why) == -1 && strstr(why, "a profile with a similar name exists: A b"), "A-b with replace never overwrites A b");
    CHECK(cpw_prof_save(&q, 0, why, sizeof why) == -1 && strstr(why, "similar name"), "nor without replace");
    CHECK(cpw_prof_load("A b", &r, why, sizeof why) == 0 && r.v.lim[0] == 70, "A b is untouched");
    p.v.lim[0] = 75;
    CHECK(cpw_prof_save(&p, 1, why, sizeof why) == 0 && cpw_prof_load("A b", &r, why, sizeof why) == 0 && r.v.lim[0] == 75, "the same name may be replaced");
    cpw_prof_delete("A b", why, sizeof why);
    /* M-5: from_values on a partial struct, and every out-of-range start value dropped with a note */
    ctune_values_clear(&st);
    st.n = 4; st.co[0] = -3; st.lim[CS_LIM_PPT] = 99999; st.lim[CS_LIM_TDC] = 60; st.max_mhz[1] = 5; st.max_mhz[2] = 4500; st.boost = 1;
    snprintf(st.epp, sizeof st.epp, "default");
    memset(&r, 0xAB, sizeof r); r.notes[0] = 0; r.saved[0] = 0;
    CHECK(cpw_prof_from_values(&st, &r, note, sizeof note) == 3, "three start values dropped");
    CHECK(r.v.lim[CS_LIM_PPT] == -1 && r.v.lim[CS_LIM_TDC] == 60 && r.v.max_mhz[1] == -1 && r.v.max_mhz[2] == 4500 && r.v.epp[0] == 0 && r.v.co[0] == -3, "only the bad ones are dropped");
    CHECK(strstr(note, "ppt_w") && strstr(note, "core1") && strstr(note, "epp") && strstr(r.notes, "# ppt_w"), "each has a note and a comment line");
    snprintf(r.name, sizeof r.name, "FromBios"); snprintf(r.cpu, sizeof r.cpu, "X"); r.ncores = 4; r.codename = 20;
    CHECK(cpw_prof_save(&r, 0, why, sizeof why) == 0, "and the profile can be saved");
    /* M-6: no HOME and no XDG_CONFIG_HOME */
    unsetenv("XDG_CONFIG_HOME"); unsetenv("HOME");
    CHECK(cpw_prof_dir(d, sizeof d, 0) == NULL && cpw_prof_dir(d, sizeof d, 1) == NULL, "no folder without HOME");
    CHECK(cpw_prof_load("x", &q, why, sizeof why) == -1 && strstr(why, "HOME"), "load says HOME is not set");
    { cpw_profile *l = NULL; int n = 0, b = 0; CHECK(cpw_prof_list(&l, &n, &b, why, sizeof why) == -1 && strstr(why, "HOME"), "list too"); free(l); }
    CHECK(cpw_prof_save(&p, 1, why, sizeof why) == -1 && strstr(why, "HOME"), "save too");
    setenv("XDG_CONFIG_HOME", "relative/dir", 1);
    CHECK(cpw_prof_dir(d, sizeof d, 0) == NULL, "a relative XDG_CONFIG_HOME is not used either");
    if (xdg) setenv("XDG_CONFIG_HOME", xdg, 1); else unsetenv("XDG_CONFIG_HOME");
    if (home) setenv("HOME", home, 1);
}

static void t_prof_format_refuses_invalid(void)
{
    cpw_profile p = mk();
    char txt[2048];
    p.v.co[0] = 3;
    CHECK(cpw_prof_format(&p, txt, sizeof txt) == -1, "a positive CO never gets into a file");
    p = mk(); p.v.lim[CS_LIM_TCTL] = 200; CHECK(cpw_prof_format(&p, txt, sizeof txt) == -1, "a bad limit is refused");
    p = mk(); snprintf(p.v.epp, sizeof p.v.epp, "a\nb"); CHECK(cpw_prof_format(&p, txt, sizeof txt) == -1, "an EPP with a newline is refused");
    p = mk(); snprintf(p.cpu, sizeof p.cpu, "X\n[Limits]\nppt_w = 999"); CHECK(cpw_prof_format(&p, txt, sizeof txt) == -1, "a cpu string with a newline is refused");
}

static void write_raw(const char *path, const char *text, mode_t mode)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); chmod(path, mode); }
}

static void t_prof_files(void)
{
    cpw_profile p, q, *list = NULL;
    char why[300], d[400], path[600], cmd[800];
    struct stat st;
    int n = 0, broken = 0;
    const char *dd;
    CHECK(cpw_prof_list(&list, &n, &broken, why, sizeof why) == 0 && n == 0, "a missing folder is no profiles");
    free(list);
    cpw_prof_parse(GOOD, &p, why, sizeof why);
    CHECK(cpw_prof_save(&p, 0, why, sizeof why) == 0, "save");
    dd = cpw_prof_dir(d, sizeof d, 0);
    CHECK(dd && strstr(d, "/srs/cpu-profiles"), "the folder is under srs/cpu-profiles");
    CHECK(!stat(d, &st) && (st.st_mode & 0777) == 0700, "the folder is 0700");
    snprintf(path, sizeof path, "%s/quiet.srscpu", d);
    CHECK(!stat(path, &st) && (st.st_mode & 0777) == 0600, "the file is 0600");
    CHECK(cpw_prof_save(&p, 0, why, sizeof why) == -1 && strstr(why, "exists"), "an existing name is refused without replace");
    p.v.lim[CS_LIM_PPT] = 90;
    CHECK(cpw_prof_save(&p, 1, why, sizeof why) == 0, "replace");
    CHECK(cpw_prof_load("Quiet", &q, why, sizeof why) == 0 && q.v.lim[CS_LIM_PPT] == 90 && same(&p, &q), "load gives what was saved");
    CHECK(cpw_prof_load("Nothing", &q, why, sizeof why) == -1 && why[0], "a missing profile");
    {   cpw_profile e = mk();
        CHECK(cpw_prof_save(&e, 0, why, sizeof why) == -1, "a profile with no value and no CPU is refused");
        e.v.lim[0] = 70;
        CHECK(cpw_prof_save(&e, 0, why, sizeof why) == -1 && strstr(why, "CPU"), "a profile that does not say its CPU is refused");
    }
    CHECK(p.saved[0], "saved is set when empty");
    { cpw_profile e = mk(); snprintf(e.cpu, sizeof e.cpu, "X"); e.ncores = 4; e.codename = 20; e.v.co[1] = -4; snprintf(e.name, sizeof e.name, "Second one");
      CHECK(cpw_prof_save(&e, 0, why, sizeof why) == 0 && e.saved[0], "a second profile"); }
    /* broken files and tricks */
    snprintf(path, sizeof path, "%s/bad.srscpu", d); write_raw(path, "[CPU profile]\nname = bad\n[Curve Optimizer]\ncore0 = 5\n", 0600);
    snprintf(path, sizeof path, "%s/other.srscpu", d); write_raw(path, "[CPU profile]\nname = Different\n", 0600);   /* file name does not match its name */
    snprintf(path, sizeof path, "%s/.hid.srscpu", d); write_raw(path, GOOD, 0600);
    snprintf(path, sizeof path, "%s/target.txt", d); write_raw(path, GOOD, 0600);
    snprintf(cmd, sizeof cmd, "%s/linked.srscpu", d); CHECK(!symlink(path, cmd), "(test) a link");
    CHECK(cpw_prof_list(&list, &n, &broken, why, sizeof why) == 0, "list");
    CHECK(n == 2 && broken == 3, "two good, three broken (bad value, wrong file name, a link); dot file and .txt ignored");
    if (n == 2) CHECK(!strcmp(list[0].name, "Quiet") && !strcmp(list[1].name, "Second one"), "sorted by name");
    free(list);
    CHECK(cpw_prof_load("linked", &q, why, sizeof why) == -1 && why[0], "a file that is a link is never read");
    unlink(cmd);
    /* rename and delete */
    CHECK(cpw_prof_rename("Quiet", "Loud", why, sizeof why) == 0, "rename");
    CHECK(cpw_prof_load("Loud", &q, why, sizeof why) == 0 && !strcmp(q.name, "Loud") && q.v.lim[CS_LIM_PPT] == 90, "renamed profile has the new name and its values");
    CHECK(cpw_prof_load("Quiet", &q, why, sizeof why) == -1, "the old name is gone");
    CHECK(cpw_prof_rename("Loud", "Second one", why, sizeof why) == -1 && strstr(why, "exists"), "rename onto an existing name is refused");
    CHECK(cpw_prof_rename("Nothing", "X", why, sizeof why) == -1, "rename of a missing one");
    CHECK(cpw_prof_delete("Loud", why, sizeof why) == 0 && cpw_prof_load("Loud", &q, why, sizeof why) == -1, "delete");
    CHECK(cpw_prof_delete("Loud", why, sizeof why) == -1, "delete of a missing one");
    snprintf(path, sizeof path, "%s/lnk.srscpu", d); CHECK(!symlink("/etc/hostname", path), "(test) a link");
    CHECK(cpw_prof_delete("lnk", why, sizeof why) == -1 && !lstat(path, &st), "a link is not deleted as a profile");
    unlink(path);
    /* a link in place of the folder */
    snprintf(cmd, sizeof cmd, "%s.real", d);
    CHECK(!rename(d, cmd), "(test) move the folder");
    CHECK(!symlink(cmd, d), "(test) a link in its place");
    CHECK(cpw_prof_list(&list, &n, &broken, why, sizeof why) == -1 && strstr(why, "link"), "list refuses a folder that is a link");
    CHECK(cpw_prof_save(&p, 1, why, sizeof why) == -1, "save refuses it");
    CHECK(cpw_prof_dir(d, sizeof d, 1) == NULL, "cpw_prof_dir(make) refuses it");
    unlink(d); rename(cmd, d);
    /* a loose folder is closed up on save */
    chmod(d, 0755);
    CHECK(cpw_prof_list(&list, &n, &broken, why, sizeof why) == 0, "a folder others can only read is read");
    free(list);
    chmod(d, 0777);
    CHECK(cpw_prof_list(&list, &n, &broken, why, sizeof why) == -1, "a folder others can write is not read");
    CHECK(cpw_prof_save(&p, 1, why, sizeof why) == 0 && !stat(d, &st) && (st.st_mode & 0777) == 0700, "save makes it 0700 again");
}

/* ---- the fuzz / corpus test: a fixed seed, so a failure repeats ---- */
static unsigned long long rs = 0x9E3779B97F4A7C15ull;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 16); }

static void check_invariants(const char *text, int iter)
{
    cpw_profile p, q;
    char why[300], out[8192];
    int i;
    if (cpw_prof_parse(text, &p, why, sizeof why) != 0) { checks++; if (!why[0]) { printf("  FAIL  refused with no reason (iteration %d)\n", iter); fails++; } return; }
    checks++;
    for (i = 0; i < CT_MAX_CORES; i++) if (p.v.co[i] != CS_CO_NONE && (p.v.co[i] > 0 || p.v.co[i] < CS_CO_MIN)) { printf("  FAIL  accepted CO %d (iteration %d)\n", p.v.co[i], iter); fails++; return; }
    for (i = 0; i < CS_LIM_N; i++) { unsigned a; if (p.v.lim[i] != -1 && cs_lim_arg(20, i, p.v.lim[i], &a)) { printf("  FAIL  accepted limit %d = %d (iteration %d)\n", i, p.v.lim[i], iter); fails++; return; } }
    if (p.v.epp[0] && strcmp(p.v.epp, "performance") && strcmp(p.v.epp, "balance_performance") && strcmp(p.v.epp, "balance_power") && strcmp(p.v.epp, "power")) { printf("  FAIL  accepted EPP %s (iteration %d)\n", p.v.epp, iter); fails++; return; }
    if (cpw_prof_format(&p, out, sizeof out) != 0 || cpw_prof_parse(out, &q, why, sizeof why) != 0 || !same(&p, &q)) { printf("  FAIL  an accepted text does not round-trip (iteration %d)\n", iter); fails++; }
}

static void t_prof_fuzz(void)
{
    static const char *const corpus[] = {
        GOOD,
        "[CPU profile]\nname = Q\n",
        "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = -50\ncore255 = 0\n[Limits]\nppt_w = 1000\ntdc_a = 10\nedc_a = 10\ntctl_c = 30\n[Boost]\nboost = off\nepp = power\nmax_mhz_core0 = 100\n",
        "# c\r\n[CPU profile]\r\nname = Q\r\ncpu = A B\r\ncodename = 20\r\ncores = 256\r\n",
        "[Limits]\nppt_w = 1\n", "[[CPU profile]]\n", "[CPU profile]\nname = Q\nname = R\n", "\n\n\n", "=", "[", "]", "[]\n", "a=b\n", "[CPU profile]\nname =\n",
        "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore0 = 99999999999999999999\n", "[CPU profile]\nname = Q\n[Curve Optimizer]\ncore99999999999999999999 = -1\n",
        "[CPU profile]\nname = Q\n[Boost]\nmax_mhz_core0 = -1\nboost = on\n",
    };
    static const char ins[] = "[]=#;\r\n\t -+0123456789abcdz_\x01\x7f\xff";
    char buf[2048];
    size_t nc = sizeof corpus / sizeof *corpus;
    size_t it;
    int ok = 0;
    for (it = 0; it < nc; it++) check_invariants(corpus[it], -(int)it - 1);
    for (it = 0; it < 30000; it++) {
        const char *src = corpus[rnd() % nc];
        size_t l = strlen(src), m, k = 1 + rnd() % 4, j;
        memcpy(buf, src, l + 1);
        for (j = 0; j < k; j++) {
            m = l ? rnd() % l : 0;
            switch (rnd() % 5) {
            case 0: if (l) buf[m] = ins[rnd() % (sizeof ins - 1)]; break;                                   /* a flipped byte */
            case 1: if (l) { memmove(buf + m, buf + m + 1, l - m); l--; } break;                           /* a deleted byte */
            case 2: if (l + 2 < sizeof buf) { memmove(buf + m + 1, buf + m, l - m + 1); buf[m] = ins[rnd() % (sizeof ins - 1)]; l++; } break;   /* an inserted byte */
            case 3: l = m; buf[l] = 0; break;                                                                /* cut short */
            case 4: if (l * 2 + 2 < sizeof buf) { memcpy(buf + l, buf, l); l *= 2; buf[l] = 0; } break;     /* the text twice (duplicates) */
            }
            buf[l] = 0;
        }
        check_invariants(buf, (int)it);
        { cpw_profile p; char why[100]; if (!cpw_prof_parse(buf, &p, why, sizeof why)) ok++; }
    }
    CHECK(ok > 100, "the fuzz run still accepted some mutated texts (it is not refusing everything)");
}

int main(int argc, char **argv)
{
    char tmpl[300], cfg[340];
    const char *td = getenv("TMPDIR");
    static const struct { const char *n; void (*f)(void); } T[] = {
        { "parse_good", t_prof_parse_good }, { "roundtrip", t_prof_roundtrip }, { "bad", t_prof_bad }, { "fits", t_prof_fits },
        { "plan_order", t_prof_plan_order }, { "plan_skip_equal", t_prof_plan_skip_equal }, { "compare", t_prof_compare },
        { "names", t_prof_names }, { "save_positive_start", t_prof_save_positive_start }, { "format_refuses_invalid", t_prof_format_refuses_invalid },
        { "files", t_prof_files }, { "polish", t_prof_polish }, { "fuzz", t_prof_fuzz },
    };
    size_t i;
    const char *only = argc > 2 && !strcmp(argv[1], "--only") ? argv[2] : NULL;
    snprintf(tmpl, sizeof tmpl, "%s/cpuprofXXXXXX", td && *td == '/' ? td : "/tmp");
    if (!mkdtemp(tmpl)) { perror("mkdtemp"); return 1; }
    snprintf(cfg, sizeof cfg, "%s/cfg", tmpl);
    mkdir(cfg, 0700);
    setenv("XDG_CONFIG_HOME", cfg, 1);
    setenv("SRS_TESTING", "1", 1);
    for (i = 0; i < sizeof T / sizeof *T; i++) {
        if (only && strcmp(only, T[i].n)) continue;
        printf("== t_prof_%s\n", T[i].n);
        T[i].f();
    }
    {   char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", tmpl); if (strstr(tmpl, "/cpuprof") && system(cmd)) {} }
    printf("%d checks, %d failed\n", checks, fails);
    printf(fails ? "FAIL\n" : "ALL OK\n");
    return fails ? 1 : 0;
}
