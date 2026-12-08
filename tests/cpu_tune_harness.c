/* tests/cpu_tune_harness.c - a tiny program around cpu_tune.c for tests/cpu-tune-test.sh: it reads one command per line on standard
 * input, calls the matching ctune_* function and prints one JSON line with the return value and what the call left in the session /
 * status. The session lives for the whole run, so one run can begin, set and end. It talks to whatever socket the test's environment
 * names (SRS_TESTING=1, SRS_TEST_SYSFS_ROOT, SRS_BURNERD_SOCKET); the harness itself never writes anything real.
 *
 *   begin [ignore] [accept] [floor N]    set CORE CO [ignore]    hb    end    check    status    tools    sleep MS
 *   agree-get    agree-set    agree-withdraw    par N
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_tune.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

int main(void)
{
    ctune_session *s = calloc(1, sizeof *s);
    ctune_svc *v = calloc(1, sizeof *v);
    cs_read *rb = calloc(1, sizeof *rb);
    char line[256];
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
        else printf(",\"error\":\"unknown command\"");
        printf("}\n");
    }
    free(s); free(v); free(rb);
    return 0;
}
