/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tests/memtest_profile_fuzz.c - fuzz target for Memory Test profiles (SRS 4.0, chain B): the .srsmt reader, the TestMem5
 * .cfg import, the import sheet and the writer.
 *
 *   make fuzz-memtest        libFuzzer (clang -fsanitize=fuzzer,address,undefined), FUZZ_SECONDS, one thread
 *   make test-memtest        the same function built with gcc -DMT_FUZZ_REPLAY: every seed of tests/memtest_corpus once,
 *                            then --mutate N mutations of them (a fixed random seed), under ASan + UBSan
 *
 * The input is split at the first NUL byte: SRS-TEXT \0 TM5-TEXT. Both parts are parsed. A profile that parses is
 * summarised (mtp_summary) and written back (mtp_to_srs); the written text must parse again. Every output must be a C
 * string of the right length and every step index must be < nstep. Anything else aborts.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "memtest_profile.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_profile(const mtest_profile *p, int isrs)
{
    char sum[16384];
    if (p->nstep < 1 || p->nstep > MTP_MAX_STEPS || p->nseq < 0 || p->nseq > MTP_MAX_SEQ || p->nnote < 0 || p->nnote > MTP_MAX_NOTES) abort();
    for (int i = 0; i < p->nseq; i++) if (p->seq[i] < 0 || p->seq[i] >= p->nstep) abort();
    if (!p->text || strlen(p->text) > p->textlen) abort();
    if (strlen(p->name) >= sizeof p->name || strlen(p->desc) >= sizeof p->desc) abort();
    for (int i = 0; i < p->nstep; i++) {
        const mtest_step *t = &p->step[i];
        if (t->test < MT_NONE || t->test >= MT_NTESTS) abort();
        if (strlen(t->unavailable) >= sizeof t->unavailable || strlen(t->src_line) >= sizeof t->src_line ||
            strlen(t->srs_line) >= sizeof t->srs_line || strlen(t->test_id) >= sizeof t->test_id) abort();
        if (t->test == MT_NONE && !t->unavailable[0]) abort();                       /* a step with no test says why */
    }
    for (int i = 0; i < p->nnote; i++) if (strlen(p->note[i]) >= sizeof p->note[i]) abort();
    int w = mtp_summary(p, (int)(p->nstep % 64) + 1, "AVX2", sum, sizeof sum);
    if (w < 0 || (size_t)w != strlen(sum)) abort();
    w = mtp_summary(p, 8, NULL, sum, 40);                                           /* a small buffer is cut, never overrun */
    if (w < 0 || w > 39 || (size_t)w != strlen(sum)) abort();
    if (mtp_runnable(p) > p->nseq) abort();
    char *t = mtp_to_srs(p);
    if (!t) abort();
    {
        mtest_profile q; char why[300];
        if (mtp_parse_srs(t, strlen(t), "fuzz", &q, why, sizeof why)) {
            if (isrs || !why[0]) abort();                                           /* what SRS writes, SRS reads back */
        } else {
            if (q.nstep != p->nstep || q.nseq != p->nseq) abort();
            mtp_free(&q);
        }
    }
    free(t);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    size_t cut = 0;
    while (cut < size && data[cut]) cut++;
    const char *a = (const char *)data, *b = cut < size ? (const char *)data + cut + 1 : (const char *)data + size;
    size_t na = cut, nb = cut < size ? size - cut - 1 : 0;
    char why[300];
    mtest_profile p;
    why[0] = 0;
    if (mtp_parse_srs(a, na, "fuzz.srsmt", &p, why, sizeof why) == 0) { check_profile(&p, 1); mtp_free(&p); }
    else if (!why[0]) abort();                                                      /* a refusal always says why */
    why[0] = 0;
    if (mtp_parse_tm5(b, nb, "fuzz.cfg", &p, why, sizeof why) == 0) { check_profile(&p, 0); mtp_free(&p); }
    else if (!why[0]) abort();
    return 0;
}

#ifdef MT_FUZZ_REPLAY
static unsigned long long rnd = 0x5eed5eedULL;
static unsigned rnext(void) { rnd = rnd * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(rnd >> 33); }

int main(int argc, char **argv)
{
    static unsigned char seeds[64][16384];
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
    if (!ns) { fprintf(stderr, "usage: memtest-fuzz-replay [--mutate N] SEED-FILE...\n"); return 2; }
    for (i = 0; i < mutate; i++) {
        static unsigned char buf[32768];
        static const char *const tokens[] = { "\0", "\n", "\r\n", ";", ",", "[", "]", "=", "[Step", "[Test", "[Main Section]\n", "[Global Memory Setup]\n",
            "Test Sequence=", "Tests=", "Cores=", "Time (%)=", "Function=", "Pattern Mode=", "Pattern Param0=", "Pattern Param1=", "Parameter=",
            "Test Block Size (Mb)=", "Enable=", "Sequence=", "Test=", "Seed=", "0x", "0xFFFFFFFFFFFFFFFF", "99999999999999999999", "-1", "64", "256",
            "MirrorMove128", "SimpleTest", "RefreshStable", "FooTest", "Lock Memory Granularity (Mb)=", "Testing Window Size (Mb)=", "\xff", "  ",
            "Memory Test config file v0.02\n", "[Profile]\n", "Format=srs-memtest-1\n" };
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
    printf("memtest fuzz replay: %d seeds, %ld inputs, no failure\n", ns, runs);
    return 0;
}
#endif
