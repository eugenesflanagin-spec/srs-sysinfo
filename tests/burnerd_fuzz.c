/* tests/burnerd_fuzz.c - fuzz target for srs-burnerd's request reader, its whole answer path and the OverDrive table
 * reader (design 2.7: "a fuzz target for the request parser and for the OverDrive table parser").
 *
 *   make fuzz-burnerd             libFuzzer (clang -fsanitize=fuzzer,address,undefined), FUZZ_SECONDS, one thread
 *   make test-burnerd             the same function, built with gcc -DBD_FUZZ_REPLAY: every seed file once, then
 *                                 --mutate N mutations of them (a fixed random seed), under ASan + UBSan
 *
 * Each input is used three ways: as a request line (bd_parse), as a request line answered by bd_answer on a made-up root
 * that does not exist (so no real /sys is ever read), and as an OverDrive table text. The answer must always be one line
 * of JSON that starts with {"ok": and has no raw control character; anything else aborts.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_card.h"
#include "burnerd_api.h"
#include "burnerd_req.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FUZZ_ROOT "/nonexistent/srs-burnerd-fuzz-root"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    bd_request rq;
    bd_buf o = { 0 };
    char err[200], *text;
    bc_card c;
    size_t i;
    if (size > BD_MAX_LINE + 16) return 0;
    if (!bd_parse((const char *)data, size, &rq, err, sizeof err)) {
        if (rq.method < BDM_STATUS || rq.method > BDM_GPU_TELEMETRY) abort();
        if (rq.has_pci && !bc_pci_ok(rq.pci)) abort();
    } else if (!err[0]) abort();   /* a refusal always says why */
    bd_answer(FUZZ_ROOT, 0, (const char *)data, size, &o);
    if (!o.b || o.n < 8 || strncmp(o.b, "{\"ok\":", 6) || o.b[o.n - 1] != '\n') abort();
    for (i = 0; i + 1 < o.n; i++) if ((unsigned char)o.b[i] < 0x20 || (unsigned char)o.b[i] >= 0x7f) abort();
    bd_buf_free(&o);
    if ((text = malloc(size + 1))) {
        memcpy(text, data, size);
        text[size] = 0;
        memset(&c, 0, sizeof c);
        bc_od_parse(&c, text);
        if (c.od < BC_OD_UNREADABLE || c.od > BC_OD_OLDER) abort();
        free(text);
    }
    return 0;
}

#ifdef BD_FUZZ_REPLAY
static unsigned long long rnd = 0x5eed5eedULL;
static unsigned rnext(void) { rnd = rnd * 6364136223846793005ULL + 1442695040888963407ULL; return (unsigned)(rnd >> 33); }

int main(int argc, char **argv)
{
    static unsigned char seeds[64][4096];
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
    if (!ns) { fprintf(stderr, "usage: burnerd-fuzz-replay [--mutate N] SEED-FILE...\n"); return 2; }
    for (i = 0; i < mutate; i++) {
        static unsigned char buf[8192];
        static const char *const tokens[] = { "\"", "\\", "\\u", "{", "}", "[", ",", ":", "true", "null", "-0.5e9", "\"wake\":", "\"pci\":", "\n", "\xff", "\\ud800" };
        unsigned j = rnext() % (unsigned)ns;
        size_t n = lens[j], k, edits = 1 + rnext() % 6;
        memcpy(buf, seeds[j], n);
        for (k = 0; k < edits; k++) {
            unsigned op = rnext() % 4;
            size_t at = n ? rnext() % (n + 1) : 0;
            if (op == 0 && n) buf[at % n] = (unsigned char)rnext();                               /* change a byte */
            else if (op == 1 && n) { memmove(buf + at % n, buf + at % n + 1, n - at % n - 1); n--; } /* drop a byte */
            else if (op == 2) {                                                                    /* put a token in */
                const char *t = tokens[rnext() % (sizeof tokens / sizeof tokens[0])];
                size_t tl = strlen(t);
                if (n + tl < sizeof buf) { memmove(buf + at + tl, buf + at, n - at); memcpy(buf + at, t, tl); n += tl; }
            } else if (n && n * 2 < sizeof buf) { memcpy(buf + n, buf, n); n *= 2; }               /* double it */
        }
        LLVMFuzzerTestOneInput(buf, n);
        runs++;
    }
    printf("fuzz replay: %d seeds, %ld inputs, no failure\n", ns, runs);
    return 0;
}
#endif
