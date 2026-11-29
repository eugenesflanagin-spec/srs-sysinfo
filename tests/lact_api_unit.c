/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tests/lact_api_unit.c - lact_api.c without a window (SRS 3.0, third Fable check L3, L4, L6): which socket SRS may talk
 * to for every mix of the test settings (it never connects to the real one: la_socket only decides a path), the owner
 * check of the real socket (on scratch files and sockets of this user, never on /run/lactd.sock), and LACT's answers as
 * the client reads them - an error's description and its innermost source, an answer cut off before its newline, an
 * answer that is not one whole JSON object - from a tiny scripted server on a SCRATCH socket in a child process.
 *
 *   lact-api-unit      (its own scratch folder under /tmp: made with mkdtemp, emptied and removed at the end)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "lact_api.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

/* (lact_api.c needs only this of gpu_tune.c: the made-up root, as gpu_tune.c t_root reads it) */
const char *gtune_test_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    return r && r[0] == '/' && r[1] && strlen(r) < 200 ? r : "";
}

static int fails, oks;
static void check(int c, const char *what, const char *got)
{
    if (c) { oks++; printf("  ok    %s\n", what); }
    else { fails++; printf("  FAIL  %s%s%s\n", what, got ? ": " : "", got ? got : ""); }
}

static void env(const char *testing, const char *root, const char *sock)
{
    unsetenv("SRS_TESTING"); unsetenv("SRS_TEST_SYSFS_ROOT"); unsetenv("SRS_TEST_LACTD_SOCKET");
    if (testing) setenv("SRS_TESTING", testing, 1);
    if (root) setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    if (sock) setenv("SRS_TEST_LACTD_SOCKET", sock, 1);
}

/* a server that answers each connection's first line with the next canned answer (raw bytes, maybe no newline) */
static pid_t serve(const char *path, const char *const *answers, int n)
{
    struct sockaddr_un a;
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    pid_t p;
    unlink(path);
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 8)) { perror("scratch socket"); exit(2); }
    if ((p = fork()) == 0) {
        int i = 0;
        for (;;) {
            int c = accept(s, NULL, NULL);
            char b[4096];
            ssize_t r;
            size_t got = 0;
            if (c < 0) _exit(0);
            while (got < sizeof b - 1 && (r = recv(c, b + got, sizeof b - 1 - got, 0)) > 0) {
                got += (size_t)r;
                if (memchr(b, '\n', got)) break;
            }
            if (send(c, answers[i % n], strlen(answers[i % n]), MSG_NOSIGNAL) < 0) { /* (the client went) */ }
            i++;
            close(c);   /* (each canned answer ends the connection: one request each) */
        }
    }
    close(s);
    return p;
}

int main(int argc, char **argv)
{
    char path[200], why[1200], sock[300], root[300], file[300];
    la_card c;
    pid_t p;
    int rc;
    char dir[] = "/tmp/srs-lact-unit-XXXXXX";
    (void)argc;
    (void)argv;
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(root, sizeof root, "%s/root", dir);
    snprintf(sock, sizeof sock, "%s/lactd-unit.sock", dir);
    snprintf(file, sizeof file, "%s/not-a-socket", dir);
    printf("== which socket (la_socket decides a path only: nothing is connected)\n");
    env(NULL, NULL, NULL);
    rc = la_socket(path, sizeof path, why, sizeof why);
    check(rc == 0 && !strcmp(path, LA_SOCKET), "no test setting: the real socket", rc ? why : path);
    env("1", root, sock);
    rc = la_socket(path, sizeof path, why, sizeof why);
    check(rc == 0 && !strcmp(path, sock), "SRS_TESTING=1, a made-up root and a test socket: the test socket", rc ? why : path);
    {
        static const char *const real[] = { "/run/lactd.sock", "/run//lactd.sock", "/proc/self/root/run/lactd.sock", "/run/./lactd.sock" };
        size_t k;
        for (k = 0; k < sizeof real / sizeof real[0]; k++) {
            char w[200];
            env("1", root, real[k]);
            rc = la_socket(path, sizeof path, why, sizeof why);
            snprintf(w, sizeof w, "test mode, the test socket named %s: refused", real[k]);
            check(rc == -1 && !strstr(why, "\n"), w, rc ? NULL : path);
        }
    }
    {
        static const struct { const char *t, *r, *s, *what; } mix[] = {
            { "yes", "R", "S", "SRS_TESTING=yes (not 1) with a made-up root and a test socket" },
            { "0", NULL, NULL, "SRS_TESTING=0 alone" },
            { NULL, "R", NULL, "a made-up root alone (the card readers take it: a made-up card never meets the real LACT)" },
            { NULL, "R", "S", "a made-up root and a test socket without SRS_TESTING" },
            { NULL, NULL, "S", "a test socket alone" },
            { "1", NULL, "S", "SRS_TESTING=1 and a test socket without a made-up root" },
            { "1", "/", "S", "SRS_TESTING=1 with \"/\" as the root (not a made-up one)" },
            { "1", "relative/root", "S", "SRS_TESTING=1 with a relative root" },
        };
        size_t k;
        for (k = 0; k < sizeof mix / sizeof mix[0]; k++) {
            char w[300];
            env(mix[k].t, mix[k].r ? (!strcmp(mix[k].r, "R") ? root : mix[k].r) : NULL, mix[k].s ? sock : NULL);
            rc = la_socket(path, sizeof path, why, sizeof why);
            snprintf(w, sizeof w, "%s: refused, neither socket", mix[k].what);
            check(rc == -1, w, rc ? NULL : path);
        }
    }

    printf("== the owner check of the real socket (on scratch files of this user)\n");
    {
        FILE *f = fopen(file, "w");
        if (f) fclose(f);
        check(!la_socket_owner_ok(file, why, sizeof why) && strstr(why, "is not a socket"), "a plain file: not LACT's socket", why);
        unlink(sock);
        check(!la_socket_owner_ok(sock, why, sizeof why) && strstr(why, "does not answer"), "nothing there: does not answer", why);
        {
            static const char *const a1[] = { "{\"status\":\"ok\",\"data\":null}\n" };
            p = serve(sock, a1, 1);
            if (getuid() != 0)
                check(!la_socket_owner_ok(sock, why, sizeof why) && strstr(why, "is not owned by root"), "a socket of this user: not root's, refused", why);
            else printf("  skip  the owner check (this test runs as root)\n");
            kill(p, SIGTERM);
            waitpid(p, NULL, 0);
        }
    }

    printf("== LACT's answers as the client reads them (a scripted server on the scratch socket)\n");
    env("1", root, sock);
    {   /* an error with a nested source (L3): the description and the innermost cause, never raw JSON */
        static const char *const a[] = {
            "{\"status\":\"error\",\"data\":{\"description\":\"Failed to deserialize\",\"source\":{\"description\":\"invalid type: string \\\"confirm\\\", "
            "expected internally tagged enum ConfirmCommand\",\"source\":null}}}\n" };
        p = serve(sock, a, 1);
        rc = la_confirm(1, why, sizeof why);
        check(rc == -1 && !strcmp(why, "LACT refused: Failed to deserialize: invalid type: string \"confirm\", expected internally tagged enum ConfirmCommand"),
              "an error: its description and its innermost source (third Fable check L3)", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {
        static const char *const a[] = { "{\"status\":\"error\",\"data\":{\"description\":\"No pending config changes\",\"source\":null}}\n" };
        p = serve(sock, a, 1);
        rc = la_confirm(1, why, sizeof why);
        check(rc == 1 && strstr(why, "No pending config changes"), "\"No pending config changes\": the timer ran out first (1)", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {
        static const char *const a[] = { "{\"status\":\"ok\",\"data\":null}\n" };
        p = serve(sock, a, 1);
        rc = la_confirm(1, why, sizeof why);
        check(rc == 0, "ok: confirmed (0)", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {   /* cut off before the newline (L4): an error, also when the bytes so far look like an answer */
        static const char *const a[] = { "{\"status\":\"ok\",\"data\":{\"version\":\"0.10.1\",\"commit\":\"x\"}}" };
        p = serve(sock, a, 1);
        rc = la_read("1002:7550-1234:5678-0000:0c:00.0", &c, why, sizeof why);
        check(rc == -1 && strstr(why, "cut off"), "an answer without its newline: cut off, an error (third Fable check L4)", why);
        la_free(&c);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {   /* a set_gpu_config answer cut to ...,"data":1 with a newline: not one whole object */
        static const char *const a[] = { "{\"status\":\"ok\",\"data\":1\n" };
        int t;
        p = serve(sock, a, 1);
        rc = la_set("1002:7550-1234:5678-0000:0c:00.0", "{\"voltage_offset\":-60}", &t, why, sizeof why);
        check(rc == -2 && t == -1, "a change's answer that is not one whole JSON object: not known (-2), no timer taken from it", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {   /* LACT refused the change (an error answer): -1, and no revert sent (L2: the server gets one request only) */
        static const char *const a[] = { "{\"status\":\"error\",\"data\":{\"description\":\"There is an unconfirmed configuration change pending\",\"source\":null}}\n",
                                         "{\"status\":\"ok\",\"data\":null}\n" };
        int t;
        p = serve(sock, a, 2);
        rc = la_set("1002:7550-1234:5678-0000:0c:00.0", "{\"voltage_offset\":-60}", &t, why, sizeof why);
        check(rc == -1 && !strcmp(why, "LACT has an unconfirmed change pending from another program; confirm or cancel it in LACT first"),
              "another program's change pending: refused with the plain words (third Fable check L2)", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    {
        static const char *const a[] = { "{\"status\":\"ok\",\"data\":7}\n" };
        int t;
        p = serve(sock, a, 1);
        rc = la_set("1002:7550-1234:5678-0000:0c:00.0", "{\"voltage_offset\":-60}", &t, why, sizeof why);
        check(rc == 0 && t == 7, "the change taken: LACT's timer in seconds", why);
        kill(p, SIGTERM); waitpid(p, NULL, 0);
    }
    unlink(sock);
    unlink(file);
    rmdir(dir);
    printf("%s (%d ok, %d FAIL)\n", fails ? "SOME FAILED" : "ALL OK", oks, fails);
    return fails != 0;
}
