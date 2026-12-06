/* memtest_fault.h - Memory Test (SRS 4.0): fault injection for the tests (spec 11.1). SRS_TEST_MEMTEST_FAULT is read only
 * with SRS_TESTING=1; otherwise mf_from_env returns NULL and no fault code runs (every hook in memtest_algo.c sits behind
 * `if (faults)`, at a chunk boundary or in the compare path; the normal kernels have no per-word branch).
 *
 * Spec: models separated by ',' (at most MF_MAX faults). Words are indices in worker 0's area; the hooks do nothing for any
 * other worker's area.
 *   stuck:<w>:<b>:<v>     after every write phase that touched word w, bit b is forced to v
 *   transition:<w>:<b>    a snapshot of word w before each write phase that touches it; after the phase, a bit b that went
 *                         from 0 (snapshot) to 1 is cleared
 *   coupling:<A>:<B>:<b>  after a write phase that touched word A, bit b of word B is flipped, when B lies in the same
 *                         range that phase wrote (the same chunk; for the move tests the same half), never elsewhere
 *   alias:<pA>:<pB>       real aliasing: worker 0's area is memfd-backed and 4 KiB page pB maps page pA's file offset
 *                         (mtest_area_alloc; the engine asks mf_has(f, "alias")); no hook of its own
 *   retention:<w>:<b>:<s> during a refresh hold of at least s seconds, bit b of word w is flipped
 *   readflip:<w>:<b>:<n>  the first n compare reads of word w see bit b flipped; memory stays right
 *   burst:<count>         once per step, at the first write-to-verify boundary of random, block-move or wide-move, one bit
 *                         is flipped in each of count distinct words of the words about to be verified, drawn with
 *                         mtest_gen(0xB0B5, k), k = 0, 1, ... (a word already drawn is drawn again with the next k);
 *                         count is 1..MF_BURST_MAX
 *   sigbus:<w>  hang:<test>  oom   engine-level: parsed here, acted on by the engine (Tasks 6-7)
 * A write phase is a sweep that stores test data (read-check-write sweeps included); the write-back of a mismatch is not.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_FAULT_H
#define SRS_MEMTEST_FAULT_H
#include <stddef.h>
#include <stdint.h>

#define MF_MAX 8                /* faults per spec; also the most fault words a compare sweep can hold */
/* The largest burst: the words of the smallest range a burst can land in. Test mode's smallest area is 1 MiB per worker
 * (131072 words) and a move test verifies half of it, 65536 words. A larger count is a parse error, so the count of
 * errors always equals the count asked for. */
#define MF_BURST_MAX 65536

typedef struct mf_faults mf_faults;
mf_faults *mf_from_env(char *why, size_t n);            /* NULL when SRS_TESTING!=1 or unset; NULL+why on a bad spec */
mf_faults *mf_parse(const char *spec, char *why, size_t n);
void mf_free(mf_faults *f);
int  mf_has(const mf_faults *f, const char *model);     /* "sigbus" "hang" "oom" "alias" ...: engine hooks */
long mf_param(const mf_faults *f, const char *model, int i);   /* the first such fault's i-th number; -1 = none (hang: the MT_* test) */

/* The hooks (memtest_algo.c calls them only when job.faults != NULL). worker = the owner of the area passed. */
void mf_begin_step(mf_faults *f, int worker);           /* job start: re-arms the once-per-step burst */
void mf_pre_write(mf_faults *f, int worker, const uint64_t *area, size_t lo, size_t hi);
void mf_post_write(mf_faults *f, int worker, uint64_t *area, size_t lo, size_t hi);
int  mf_read_words(const mf_faults *f, int worker, size_t lo, size_t hi, size_t *idx, int max);   /* readflip words in [lo, hi) with reads left, ascending */
uint64_t mf_on_read(mf_faults *f, int worker, size_t idx, uint64_t v);
void mf_before_verify(mf_faults *f, int worker, int test, uint64_t *area, size_t lo, size_t hi);   /* burst: [lo,hi) = the words to be verified */
void mf_in_hold(mf_faults *f, int worker, uint64_t *area, size_t words, double hold_s);           /* retention */
int  mf_burst_list(const mf_faults *f, unsigned long long *off, int *bit, int max);   /* the last burst: byte offsets in the area, bits; the count */
/* 1 when this step's burst landed on fewer words than asked (the range verified was smaller, or its memory could not be
   had), with why ("burst 100 landed on 50 words: only 50 words were verified"); 0 after a full burst and at every
   mf_begin_step of worker 0. The engine refuses
   a step whose verified words are fewer than the count before it starts (Task 6), so in SRS this stays 0. */
int  mf_burst_short(const mf_faults *f, char *why, size_t n);
/* sigbus:<w>: fn(u, w) is called once per mf_faults, right after the first write phase of worker 0 that touched word w
   (outside the lock: fn may siglongjmp). The engine passes its SIGBUS handler body. */
void mf_on_sigbus(mf_faults *f, void (*fn)(void *u, size_t word), void *u);

#endif
