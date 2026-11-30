/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tests/explain_fuzz.c - fuzz target for "Problems and errors" (SRS 3.1): the matcher and everything that reads text
 * from outside - a pasted line, /dev/kmsg records, journalctl's JSON and an entry file (sysreport-search explain --data).
 *
 *   make fuzz-explain        libFuzzer (clang -fsanitize=fuzzer,address,undefined), FUZZ_SECONDS, one thread
 *   make test-explain        the same function, built with gcc -DEX_FUZZ_REPLAY: every seed of tests/explain_corpus once,
 *                            then --mutate N mutations of them (a fixed random seed), under ASan + UBSan
 *
 * The input is split at NUL bytes: LINE \0 KMSG-TEXT \0 JOURNAL-TEXT \0 ENTRY-FILE. The line is cleaned and matched
 * against the shipped list (its device looked up under a made-up /sys that does not exist, never the real one) and
 * masked; the two log texts are read and grouped; the entry file is loaded and, when it loads, checked and used to match
 * the line. Every output must be a C string of the right length, every group's text non-empty; anything else aborts.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "explain.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *part(const char *b, size_t n, size_t *at, size_t *len)
{
    size_t s = *at, e = s;
    while (e < n && b[e]) e++;
    *len = e - s;
    *at = e < n ? e + 1 : n;
    return b + s;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const ex_set *b;
    char *buf, msg[EX_MAXLINE], parts[EX_MAXPARTS][EX_PARTLEN], fill[2000], err[400];
    const char *p[4];
    size_t len[4], at = 0;
    int i, k, org;
    if (!b) {
        setenv("SRS_TESTING", "1", 1);
        setenv("SRS_TEST_EXPLAIN_SYS", "/nonexistent-srs-fuzz-sys", 1);
        if (!(b = ex_builtin(err, sizeof err))) abort();
    }
    buf = malloc(size + 1);
    if (!buf) abort();
    memcpy(buf, data, size);
    buf[size] = 0;
    for (i = 0; i < 4; i++) p[i] = part(buf, size, &at, &len[i]);
    {   /* parts as their own strings (the text functions take C strings) */
        char *s[4];
        for (i = 0; i < 4; i++) { s[i] = malloc(len[i] + 1); if (!s[i]) abort(); memcpy(s[i], p[i], len[i]); s[i][len[i]] = 0; }
        ex_clean(s[0], msg, sizeof msg, &org);
        if (strlen(msg) >= sizeof msg) abort();
        k = ex_match(b, msg, org, parts);
        if (k >= b->n) abort();
        if (k >= 0) {
            ex_device d;
            for (i = 0; i < EX_MAXPARTS; i++) if (strlen(parts[i]) >= EX_PARTLEN) abort();
            ex_fill(&b->e[k], parts, b->e[k].detail, fill, sizeof fill);
            if (strlen(fill) >= sizeof fill) abort();
            if (ex_device_of(&b->e[k], parts, &d) && (strstr(d.value, "/") && strcmp(d.now, "Not looked up (an unusual name)."))) abort();
        }
        {
            char *m = strdup(s[0]);
            size_t l = strlen(m);
            if (!m) abort();
            ex_redact_more(m);
            if (strlen(m) != l) abort();   /* masking keeps the length */
            free(m);
        }
        {
            ex_report r;
            ex_collect_text(b, len[1] ? s[1] : NULL, len[2] ? s[2] : NULL, 1764000000LL, (int)(size % 3), (int)(size & 1), &r);
            for (i = 0; i < r.n; i++) if (!r.g[i].msg[0] || r.g[i].count < 1 || r.g[i].entry >= b->n) abort();
            ex_report_free(&r);
        }
        {
            ex_set set = { 0 };
            if (!ex_load_text(&set, "fuzz.txt", s[3], err, sizeof err)) {
                char out[2000];
                ex_check(&set, out, sizeof out);
                k = ex_match(&set, msg, EX_FROM_ANY, parts);
                if (k >= set.n) abort();
            } else if (!err[0]) abort();   /* a refusal always says why */
            ex_free(&set);
        }
        for (i = 0; i < 4; i++) free(s[i]);
    }
    free(buf);
    return 0;
}

#ifdef EX_FUZZ_REPLAY
static unsigned long long rnd = 0x5eed5eedULL;
static unsigned rnext(void) { rnd = rnd * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(rnd >> 33); }

int main(int argc, char **argv)
{
    static unsigned char seeds[64][8192];
    size_t lens[64];
    int ns = 0, i, mutate = 0, first = 1;
    long runs = 0;
    if (argc > 2 && !strcmp(argv[1], "--mutate")) { mutate = atoi(argv[2]); first = 3; }
    for (i = first; i < argc && ns < 64; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
        lens[ns] = fread(seeds[ns], 1, sizeof seeds[ns], f);
        fclose(f);
        LLVMFuzzerTestOneInput(seeds[ns], lens[ns]);
        ns++;
        runs++;
    }
    if (!ns) { fprintf(stderr, "usage: explain-fuzz-replay [--mutate N] SEED-FILE...\n"); return 2; }
    for (i = 0; i < mutate; i++) {
        static unsigned char buf[16384];
        static const char *const tokens[] = { "\0", "\n", ";", ",", "[", "]", "(", ")", "{", "}", "\\", "\"", "\\u0000", "<4>", "[  1.5] ",
                                              "3,1,2,-;", "kernel: ", "Nov 28 10:00:00 MYPC kernel: ", "usb 1-2: ", "error -71", "\xff", "  ",
                                              "id: x\n", "match: ", "(a|b)*", "[[:alpha:]]", "{1,64}", "\\d", "parts: p=1\n", "{p}", "sample: ",
                                              "\"MESSAGE\":", "\"_TRANSPORT\":\"kernel\",", "\"PRIORITY\":\"3\",", "[1,2,3]", "../../", "::1", "192.168.0.1" };
        unsigned j = rnext() % (unsigned)ns;
        size_t n = lens[j], k, edits = 1 + rnext() % 6;
        memcpy(buf, seeds[j], n);
        for (k = 0; k < edits; k++) {
            unsigned op = rnext() % 4;
            size_t at = n ? rnext() % (n + 1) : 0;
            if (op == 0 && n) buf[at % n] = (unsigned char)rnext();
            else if (op == 1 && n) { memmove(buf + at % n, buf + at % n + 1, n - at % n - 1); n--; }
            else if (op == 2) {
                const char *t = tokens[rnext() % (sizeof tokens / sizeof tokens[0])];
                size_t tl = t[0] ? strlen(t) : 1;
                if (n + tl < sizeof buf) { memmove(buf + at + tl, buf + at, n - at); memcpy(buf + at, t, tl); n += tl; }
            } else if (n && n * 2 < sizeof buf) { memcpy(buf + n, buf, n); n *= 2; }
        }
        LLVMFuzzerTestOneInput(buf, n);
        runs++;
    }
    printf("explain fuzz replay: %d seeds, %ld inputs, no failure\n", ns, runs);
    return 0;
}
#endif
