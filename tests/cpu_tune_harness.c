/* tests/cpu_tune_harness.c - a tiny program around cpu_tune.c for tests/cpu-tune-test.sh: it reads one command per line on standard
 * input, calls the matching ctune_* function and prints one JSON line with the return value and what the call left in the session /
 * status. The session lives for the whole run, so one run can begin, set and end. It talks to whatever socket the test's environment
 * names (SRS_TESTING=1, SRS_TEST_SYSFS_ROOT, SRS_BURNERD_SOCKET); the harness itself never writes anything real.
 *
 *   begin [ignore] [accept] [floor N]    set CORE CO [ignore]    hb    end    check    status    tools    sleep MS
 *   agree-get    agree-set    agree-withdraw    par N
 *
 * 4.3 Task 37 (stream G): "cpu-tune-harness archmode" (an argument, no standard input) runs its own check of archmode's loop
 * sub-commands on a made-up /proc in a scratch folder: cpw_pstate_programs and ctune_programs name "archmode" only while its
 * script runs "scaling", "automode" or "charger" ("archmode status" run by hand is not a conflict). Run by make test-x3d;
 * the scripts that drive the harness on standard input (tests/cpu-tune-test.sh, tests/cpu-write-test.sh) are unchanged.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_tune.h"
#include "cpu_pstate.h"
#ifdef CTUNE_D_HARNESS
#include "load_gate.h"
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void jstr(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') printf("\\%c", c);
        else if (c < 0x20) printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}
static void ints(const char *k, const int *c, const int *v, int n)
{
    int i;
    printf(",\"%s\":[", k);
    for (i = 0; i < n; i++) printf("%s[%d,%d]", i ? "," : "", c[i], v[i]);
    putchar(']');
}
static void sess(const ctune_session *s)
{
    int i;
    printf(",\"open\":%d,\"pub\":", s->open); jstr(s->pub);
    printf(",\"floor\":%d,\"cap\":%d,\"n\":%d,\"tools\":", s->floor, s->cap, s->n); jstr(s->tools);
    printf(",\"code\":"); jstr(s->code);
    printf(",\"ask_tools\":"); jstr(s->ask_tools);
    printf(",\"msg\":"); jstr(s->msg);
    printf(",\"returned\":%d,\"ask\":%d,\"record_damaged\":%d,\"unsaved\":%d,\"saved_why\":", s->returned, s->ask, s->record_damaged, s->unsaved);
    jstr(s->saved_why);
    printf(",\"unconfirmed\":%d,\"returning\":%d,\"hb_fail\":%d", s->unconfirmed, s->returning, s->hb_fail);
    ints("start", s->core, s->start, s->n);
    ints("not_reset", s->not_reset_core, s->not_reset_co, s->not_reset_n);
    printf(",\"differs\":[");
    for (i = 0; i < s->differs_n; i++) printf("%s[%d,%d,%d]", i ? "," : "", s->differs_core[i], s->differs_want[i], s->differs_got[i] == CTUNE_NONE ? -999 : s->differs_got[i]);
    putchar(']');
}

#ifdef CTUNE_D_HARNESS
/* chain D (4.0 Task 8): built only with -DCTUNE_D_HARNESS (make's cpu-write-harness); A's harness stays as it was. The load gate's in-process
   probes are stand-ins (their own tests cover the real ones): LG_FAKE_BURN / LG_FAKE_GPU = 1 */
int burn_active(void) { const char *v = getenv("LG_FAKE_BURN"); return v && !strcmp(v, "1"); }
int gpu_busy(void) { const char *v = getenv("LG_FAKE_GPU"); return v && !strcmp(v, "1"); }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return 0; }
static void dsess(const ctune_session *s)
{
    int i;
    printf(",\"boost_ok\":%d,\"boost_code\":", s->boost_ok); jstr(s->boost_code);
    printf(",\"boost_ask\":%d,\"boost_why\":", s->boost_ask); jstr(s->boost_why);
    printf(",\"pstools\":"); jstr(s->pstools);
    printf(",\"applied\":"); jstr(s->applied);
    printf(",\"epp_locked\":%d,\"vstart_boost\":%d,\"vstart_epp\":", s->epp_locked, s->dinit ? s->v_start.boost : -9); jstr(s->dinit ? s->v_start.epp : "");
    printf(",\"vstart_max\":[");
    for (i = 0; s->dinit && i < s->v_start.n; i++) printf("%s%d", i ? "," : "", s->v_start.max_mhz[i]);
    printf("],\"vcur_boost\":%d,\"vcur_epp\":", s->dinit ? s->v_cur.boost : -9); jstr(s->dinit ? s->v_cur.epp : "");
    printf(",\"vcur_max\":[");
    for (i = 0; s->dinit && i < s->v_cur.n; i++) printf("%s%d", i ? "," : "", s->v_cur.max_mhz[i]);
    printf("],\"vcur_co\":[");
    for (i = 0; s->dinit && i < s->v_cur.n; i++) printf("%s%d", i ? "," : "", s->v_cur.co[i] == CS_CO_NONE ? -999 : s->v_cur.co[i]);
    printf("]");
    /* (Task 12) the limits part */
    printf(",\"lim_ok\":%d,\"lim_ask\":%d,\"lim_cap\":%d,\"lim_touched\":%d,\"tjmax\":%d,\"lim_ro\":%u,\"lim_code\":", s->lim_ok, s->lim_ask, s->lim_cap, s->lim_touched, s->tjmax, s->lim_ro);
    jstr(s->lim_code);
    printf(",\"lim_why\":"); jstr(s->lim_why);
    printf(",\"tjmax_source\":"); jstr(s->tjmax_source);
#define LARR(k, a) do { printf(",\"%s\":[", k); for (i = 0; i < CS_LIM_N; i++) printf("%s%d", i ? "," : "", (a)[i]); printf("]"); } while (0)
    LARR("vstart_lim", s->v_start.lim); LARR("vcur_lim", s->v_cur.lim); LARR("lim_max", s->lim_max); LARR("lim_floor", s->lim_floor);
    LARR("lim_applied", s->lim_applied);
#undef LARR
    printf(",\"lim_applied_have\":%d,\"lim_differs\":[", s->lim_applied_have);
    for (i = 0; i < s->lim_differs_n; i++) { printf("%s[", i ? "," : ""); jstr(s->lim_differs_what[i]); printf(",%d,%d]", s->lim_differs_want[i], s->lim_differs_got[i]); }
    {   /* (fix round 1, I-5) the service's whole last answer */
        char *a = ctune_lim_answer_dup();
        printf("],\"lim_raw\":"); jstr(a ? a : "");
        free(a);
    }
}
#endif

/* ---- 4.3 Task 37: archmode's loops in the "other power programs" list (see the top of this file) ---- */
static int am_pass, am_fail;
static char am_root[512];

static int am_write(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    if (fwrite(data, 1, len, f) != len) { fclose(f); return -1; }
    return fclose(f);
}
/* one made-up process: /proc/<pid>/cmdline (NUL-separated, as the kernel gives it) and /proc/<pid>/comm */
static void am_proc(int pid, const char *cmdline, size_t len, const char *comm)
{
    char d[600], f[700];
    snprintf(d, sizeof d, "%s/proc/%d", am_root, pid);
    if (mkdir(d, 0755) && errno != EEXIST) { am_fail++; printf("FAIL mkdir %s\n", d); return; }
    snprintf(f, sizeof f, "%s/cmdline", d);
    if (am_write(f, cmdline, len)) { am_fail++; printf("FAIL write %s\n", f); }
    snprintf(f, sizeof f, "%s/comm", d);
    if (am_write(f, comm, strlen(comm))) { am_fail++; printf("FAIL write %s\n", f); }
}
static void am_unproc(int pid)
{
    char f[700];
    snprintf(f, sizeof f, "%s/proc/%d/cmdline", am_root, pid); unlink(f);
    snprintf(f, sizeof f, "%s/proc/%d/comm", am_root, pid); unlink(f);
    snprintf(f, sizeof f, "%s/proc/%d", am_root, pid); rmdir(f);
}
/* both lists for one made-up process: named = 1 means both must say "archmode", 0 means neither may */
static void am_case(const char *what, const char *cmdline, size_t len, const char *comm, int named)
{
    char ps[400], pst[400], cool[400];
    int rc;
    am_proc(4101, cmdline, len, comm);
    cpw_pstate_programs(am_root, ps, sizeof ps);
    rc = ctune_programs(pst, sizeof pst, cool, sizeof cool);
    am_unproc(4101);
    if (named ? (!strcmp(ps, "archmode") && rc == 1 && !strcmp(pst, "archmode"))
              : (!strcmp(ps, "") && rc == 0 && !strcmp(pst, ""))) {
        am_pass++;
        printf("OK %s: cpw_pstate_programs \"%s\", ctune_programs %d \"%s\"\n", what, ps, rc, pst);
    } else {
        am_fail++;
        printf("FAIL %s: cpw_pstate_programs \"%s\", ctune_programs %d \"%s\" (want %s)\n", what, ps, rc, pst, named ? "archmode in both" : "none in both");
    }
}
#define AM(what, lit, comm, named) am_case(what, lit, sizeof lit - 1, comm, named)

static int archmode_check(void)
{
    const char *tmp = getenv("TMPDIR");
    char d[600], l[700];
    snprintf(am_root, sizeof am_root, "%s/cth-archmode-XXXXXX", tmp && tmp[0] == '/' && strlen(tmp) < 150 ? tmp : "/tmp");
    if (!mkdtemp(am_root)) { puts("FAIL archmode: mkdtemp"); return 1; }
    snprintf(d, sizeof d, "%s/proc", am_root);
    if (mkdir(d, 0755)) { puts("FAIL archmode: mkdir proc"); return 1; }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", am_root, 1);   /* ctune_programs' root (absolute, made up) */

    AM("archmode scaling (bash, the script, its loop)", "bash\0/usr/bin/archmode\0scaling\0", "archmode", 1);
    AM("archmode automode (/usr/bin/bash, /usr/local/bin)", "/usr/bin/bash\0/usr/local/bin/archmode\0automode\0", "archmode", 1);
    AM("archmode charger start (bash -e)", "/bin/bash\0-e\0/usr/bin/archmode\0charger\0start\0AC\0", "archmode", 1);
    AM("archmode status run by hand: not a conflict", "bash\0/usr/bin/archmode\0status\0", "archmode", 0);
    AM("archmode without a sub-command", "bash\0/usr/bin/archmode\0", "archmode", 0);
    AM("archmode aspm status", "bash\0/usr/bin/archmode\0aspm\0status\0", "archmode", 0);
    AM("another script's scaling argument", "bash\0/usr/bin/notarchmode\0scaling\0", "notarchmode", 0);

    /* archmode.service is a oneshot "restore-state" at start-up, not a loop: enabled at boot it is not named */
    snprintf(d, sizeof d, "%s/etc", am_root); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/etc/systemd", am_root); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/etc/systemd/system", am_root); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/etc/systemd/system/multi-user.target.wants", am_root); mkdir(d, 0755);
    snprintf(l, sizeof l, "%s/archmode.service", d);
    if (symlink("/usr/lib/systemd/system/archmode.service", l)) { am_fail++; puts("FAIL archmode: symlink"); }
    AM("archmode.service enabled at boot, archmode status running", "bash\0/usr/bin/archmode\0status\0", "archmode", 0);
    unlink(l);
    rmdir(d);
    snprintf(d, sizeof d, "%s/etc/systemd/system", am_root); rmdir(d);
    snprintf(d, sizeof d, "%s/etc/systemd", am_root); rmdir(d);
    snprintf(d, sizeof d, "%s/etc", am_root); rmdir(d);
    snprintf(d, sizeof d, "%s/proc", am_root); rmdir(d);
    rmdir(am_root);
    printf("cpu-tune-harness archmode: %d passed, %d failed\n", am_pass, am_fail);
    return am_fail ? 1 : 0;
}

int main(int argc, char **argv)
{
    ctune_session *s = calloc(1, sizeof *s);
    ctune_svc *v = calloc(1, sizeof *v);
    cs_read *rb = calloc(1, sizeof *rb);
    char line[256];
    if (argc > 1 && !strcmp(argv[1], "archmode")) { free(s); free(v); free(rb); return archmode_check(); }
    if (!s || !v || !rb) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    while (fgets(line, sizeof line, stdin)) {
        char *w[8];
        int nw = 0, i, rc;
        char *p;
        line[strcspn(line, "\n")] = 0;
        for (p = strtok(line, " "); p && nw < 8; p = strtok(NULL, " ")) w[nw++] = p;
        if (!nw) continue;
        printf("{\"cmd\":"); jstr(w[0]);
        if (!strcmp(w[0], "begin")) {
            int acc = 0, fl = 0;
            char ans[CT_TOOLS_MAX] = "";
            for (i = 1; i < nw; i++) {
                if (!strcmp(w[i], "ignore")) gtune_cpu_co_writer(ans, sizeof ans);   /* the user was shown what runs now */
                else if (!strncmp(w[i], "answered=", 9)) snprintf(ans, sizeof ans, "%s", w[i] + 9);
                else if (!strcmp(w[i], "accept")) acc = 1;
                else if (!strcmp(w[i], "floor") && i + 1 < nw) fl = atoi(w[++i]);
            }
            rc = ctune_begin_accept(s, ans, fl, acc);
            printf(",\"rc\":%d", rc); sess(s);
        } else if (!strcmp(w[0], "set") && nw >= 3) {
            memset(rb, 0, sizeof *rb);
            rc = ctune_set(s, atoi(w[1]), atoi(w[2]), nw > 3 && !strcmp(w[3], "ignore"), rb);
            printf(",\"rc\":%d,\"rb_state\":%d", rc, rb->state); ints("rb", rb->core, rb->co, rb->state == COS_OK ? rb->n : 0); sess(s);
        } else if (!strcmp(w[0], "hb")) { rc = ctune_heartbeat(s); printf(",\"rc\":%d", rc); sess(s); }
        else if (!strcmp(w[0], "end")) { rc = ctune_end(s); printf(",\"rc\":%d", rc); sess(s); }
        else if (!strcmp(w[0], "check")) { rc = ctune_return_check(s); printf(",\"rc\":%d", rc); sess(s); }
        else if (!strcmp(w[0], "status")) {
            memset(v, 0, sizeof *v);
            rc = ctune_status(v);
            printf(",\"rc\":%d,\"state\":%d,\"msg\":", rc, v->state); jstr(v->msg);
            printf(",\"proto_minor\":%d,\"have_tune\":%d,\"agreement\":%d,\"floor\":%d,\"floor_source\":", v->proto_minor == GTN_NONE ? -1 : v->proto_minor, v->have_tune, v->agreement, v->floor);
            jstr(v->floor_source);
            printf(",\"write_ok\":%d,\"write_why\":", v->write_ok); jstr(v->write_why);
            printf(",\"sess_open\":%d,\"sess_mine\":%d,\"sess_returning\":%d,\"sess_id\":", v->sess_open, v->sess_mine, v->sess_returning); jstr(v->sess_id);
            printf(",\"last_have\":%d,\"last_ok\":%d,\"last_id\":", v->last_have, v->last_ok); jstr(v->last_id);
            printf(",\"last_why\":"); jstr(v->last_why);
            printf(",\"last_unsaved\":%d,\"last_saved_why\":", v->last_unsaved); jstr(v->last_saved_why);
            printf(",\"last_core0_unconf\":%d,\"last_unconfirmed\":%d,\"prev\":%d,\"prev_core\":%d,\"prev_co\":%d,\"prev_phase\":", v->last_core0_unconf, v->last_unconfirmed, v->prev, v->prev_core, v->prev_co);
            jstr(v->prev_phase);
            printf(",\"prev_id\":"); jstr(v->prev_id);
            printf(",\"prev_time\":"); jstr(v->prev_time);
            printf(",\"prev_n\":%d", v->prev_n);
            ints("prev_start", v->prev_core_l, v->prev_start, v->prev_n);
            ints("prev_cur", v->prev_core_l, v->prev_cur, v->prev_n);
        } else if (!strcmp(w[0], "namescov") && nw >= 3) {   /* namescov RUNNING ANSWERED ("_" = space, ";" = comma): ctune_names_covered */
            char r[200], a[200], *q;
            snprintf(r, sizeof r, "%s", w[1]); snprintf(a, sizeof a, "%s", w[2]);
            for (q = r; *q; q++) { if (*q == '_') *q = ' '; if (*q == ';') *q = ','; }
            for (q = a; *q; q++) { if (*q == '_') *q = ' '; if (*q == ';') *q = ','; }
            printf(",\"rc\":%d", ctune_names_covered(r, a));
        } else if (!strcmp(w[0], "tools")) {
            char r[200], b[400];
            rc = ctune_tools(r, sizeof r, b, sizeof b);
            printf(",\"rc\":%d,\"running\":", rc); jstr(r); printf(",\"boot\":"); jstr(b);
        } else if (!strcmp(w[0], "agree-get")) {
            char d[40];
            rc = ctune_agreement_get(d, sizeof d);
            printf(",\"rc\":%d,\"date\":", rc); jstr(d);
        } else if (!strcmp(w[0], "agree-set")) printf(",\"rc\":%d", ctune_agreement_set());
        else if (!strcmp(w[0], "agree-withdraw")) printf(",\"rc\":%d", ctune_agreement_withdraw());
        else if (!strcmp(w[0], "par") && nw > 1) {
            const char *h = "", *t = ctune_agreement_par(atoi(w[1]), &h);
            printf(",\"head\":"); jstr(t ? h : ""); printf(",\"text\":"); jstr(t ? t : "");
        } else if (!strcmp(w[0], "cancel")) { ctune_cancel(s); }
        else if (!strcmp(w[0], "covered") && nw > 2) printf(",\"rc\":%d", ctune_tools_covered(w[1], w[2]));
        else if (!strcmp(w[0], "isreal") && nw > 2) printf(",\"rc\":%d", ctune_sock_is_real(w[1], w[2]));
        else if (!strcmp(w[0], "sleep") && nw > 1) usleep((useconds_t)atoi(w[1]) * 1000);
#ifdef CTUNE_D_HARNESS
        else if (!strcmp(w[0], "bset") && nw >= 5) {   /* bset BOOST EPP|- MAXMHZ CORE [ignore] */
            ctune_values *rv = calloc(1, sizeof *rv);
            int k;
            rc = ctune_boost_set(s, atoi(w[1]), strcmp(w[2], "-") ? w[2] : NULL, atoi(w[3]), atoi(w[4]), nw > 5 && !strcmp(w[5], "ignore"), rv);
            printf(",\"rc\":%d,\"rb_boost\":%d,\"rb_epp\":", rc, rv->boost); jstr(rv->epp);
            printf(",\"rb_max\":[");
            for (k = 0; k < rv->n; k++) printf("%s%d", k ? "," : "", rv->max_mhz[k]);
            printf("]"); sess(s); dsess(s); free(rv);
        } else if (!strcmp(w[0], "setco") && nw >= 3) {   /* a CO set, then the client keeps it for the drift */
            memset(rb, 0, sizeof *rb);
            rc = ctune_set(s, atoi(w[1]), atoi(w[2]), 0, rb);
            if (rc == CTUNE_OK) ctune_cur_co(s, atoi(w[1]), rb);
            printf(",\"rc\":%d", rc); sess(s); dsess(s);
        } else if (!strcmp(w[0], "dbegin")) { rc = ctune_begin_accept_lim(s, 0, 0, nw > 1 && !strcmp(w[1], "accept"), nw > 1 && !strcmp(w[nw - 1], "acceptlim")); printf(",\"rc\":%d", rc); sess(s); dsess(s); }
        else if (!strcmp(w[0], "dshow")) { sess(s); dsess(s); }
        else if (!strcmp(w[0], "taketest") && nw >= 2) {   /* taketest JSON-without-spaces: the begin boost block parser on its own */
            char *t = line + strlen(w[0]) + 1;
            memset(s, 0, sizeof *s);
            ctd_begin_take(s, t);
            sess(s); dsess(s);
        } else if (!strcmp(w[0], "statusd")) {
            memset(v, 0, sizeof *v);
            rc = ctune_status_d(v);
            printf(",\"rc\":%d,\"boost_write_ok\":%d,\"boost_why\":", rc, v->boost_write_ok); jstr(v->boost_why);
            printf(",\"agreement_needed\":%d,\"prev_kinds\":", v->agreement_needed); jstr(v->prev_kinds);
            printf(",\"live_have\":%d,\"prev_boost\":%d", v->live_have, v->prev_set.boost);
        } else if (!strcmp(w[0], "programs")) {
            char a[400], b2[400];
            rc = ctune_programs(a, sizeof a, b2, sizeof b2);
            printf(",\"rc\":%d,\"pstate\":", rc); jstr(a); printf(",\"cooler\":"); jstr(b2);
        } else if (!strcmp(w[0], "drift")) {
            char b2[600];
            rc = ctune_drift(s, b2, sizeof b2);
            printf(",\"rc\":%d,\"text\":", rc); jstr(b2);
        } else if (!strcmp(w[0], "qopen")) { rc = ctune_quiet_open(); printf(",\"rc\":%d,\"why\":", rc); jstr(ctune_quiet_why()); }
        else if (!strcmp(w[0], "qleft")) { rc = ctune_quiet_left(); printf(",\"rc\":%d,\"why\":", rc); jstr(ctune_quiet_why()); }
        else if (!strcmp(w[0], "qclose")) { ctune_quiet_close(); }
        else if (!strcmp(w[0], "live")) { printf(",\"note\":"); jstr(ctune_live_note()); }
        else if (!strcmp(w[0], "wlock")) { char why[300]; rc = ctune_write_lock(why, sizeof why); printf(",\"rc\":%d,\"why\":", rc); jstr(why); }
        else if (!strcmp(w[0], "wunlock")) { ctune_write_unlock(); }
        else if (!strcmp(w[0], "wblocked")) { char why[400]; rc = ctune_write_blocked(why, sizeof why); printf(",\"rc\":%d,\"why\":", rc); jstr(why); }
        else if (!strcmp(w[0], "wask")) { char why[400]; rc = ctune_write_ask(why, sizeof why); printf(",\"rc\":%d,\"why\":", rc); jstr(why); }
        else if (!strcmp(w[0], "lgb") && nw > 1) { char why[400]; rc = lg_blocked(atoi(w[1]), why, sizeof why); printf(",\"rc\":%d,\"why\":", rc); jstr(why); }
        else if (!strcmp(w[0], "realmhz") && nw > 1) printf(",\"mhz\":%.1f", ctune_real_mhz(atoi(w[1])));
        else if (!strcmp(w[0], "lset") && nw >= 5) {   /* (Task 12) lset PPT TDC EDC TCTL [ignore]   (-1 = leave) */
            ctune_values *rv = calloc(1, sizeof *rv);
            int l[CS_LIM_N], k;
            for (k = 0; k < CS_LIM_N; k++) l[k] = atoi(w[1 + k]);
            rc = ctune_limits_set(s, l, nw > 5 && !strcmp(w[5], "ignore"), rv);
            printf(",\"rc\":%d,\"rb_lim\":[", rc);
            for (k = 0; k < CS_LIM_N; k++) printf("%s%d", k ? "," : "", rv->lim[k]);
            printf("]"); sess(s); dsess(s); free(rv);
        } else if (!strcmp(w[0], "lread")) {   /* (Task 12) the four limits as this user reads the PM table (fresh) */
            int l[CS_LIM_N], k;
            char why[300];
            rc = ctune_read_limits(l, 1, why, sizeof why);
            printf(",\"rc\":%d,\"lim\":[", rc);
            for (k = 0; k < CS_LIM_N; k++) printf("%s%d", k ? "," : "", l[k]);
            printf("],\"why\":"); jstr(why);
        } else if (!strcmp(w[0], "waits") && nw > 1) printf(",\"set\":%d,\"ret\":%d,\"touched\":%d", ctune_set_wait_ms(atoi(w[1])), ctune_return_wait_ms(s), s->lim_touched);
        else if (!strcmp(w[0], "dend")) { rc = ctune_end_wait(s, ctune_return_wait_ms(s)); printf(",\"rc\":%d", rc); sess(s); dsess(s); }
        else if (!strcmp(w[0], "statuslim")) {   /* (Task 12) ctune_status_d's limits members */
            int k;
            memset(v, 0, sizeof *v);
            rc = ctune_status_d(v);
            printf(",\"rc\":%d,\"have_lim\":%d,\"lim_write_ok\":%d,\"tjmax_source\":", rc, v->have_lim, v->lim_write_ok); jstr(v->tjmax_source);
            printf(",\"prev_lim_touched\":%d,\"live_lim\":[", v->prev_lim_touched);
            for (k = 0; k < CS_LIM_N; k++) printf("%s%d", k ? "," : "", v->live.lim[k]);
            printf("],\"lim_max\":[");
            for (k = 0; k < CS_LIM_N; k++) printf("%s%d", k ? "," : "", v->lim_max[k]);
            printf("],\"lim_start\":[");
            for (k = 0; k < CS_LIM_N; k++) printf("%s%d", k ? "," : "", v->lim_start[k]);
            printf("]");
        }
#endif
        else printf(",\"error\":\"unknown command\"");
        printf("}\n");
    }
    free(s); free(v); free(rb);
    return 0;
}
