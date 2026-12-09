/* memtest_algo.h - Memory Test (SRS 4.0): the generator, SRS's 12 memory tests (spec 5.2), the DRAM-not-cache rule and
 * the base rounds. The tests run in-process on a plain uint64_t buffer, one call per worker area. mtest_area_alloc maps a
 * worker's area; nothing here pins or locks memory or touches it first (the engine does that).
 *
 * One job runs `units` chunk-repetitions. One unit = one full repetition of the test (spec 5.2 "One repetition") over one
 * chunk, every phase over the chunk before the next. Unit u works on chunk u % chunks, repetition u / chunks.
 *
 * The data rules (Task 4's oracle restates them). i = word index in the area, K = mtest_key(seed, step, seq, cycle, rep,
 * pass, worker) with the job's step/seq/cycle/worker and rep = the repetition (unit / chunks), so every repetition and
 * every sequence position gets new data (R3-2). rotl = rotate left (by 0 = unchanged). "pass" in an error record is the
 * phase number given for each test below.
 *   own-address  K = key(.., pass 0, ..). pass 0 writes i ^ K, verifies; pass 1 writes ~(i ^ K), verifies.
 *   walking      b = start_bit + 7 * cycle + repetition. pass 0: 1 << ((i + b) & 63); pass 1: the complement.
 *   pattern      P = pattern (have_pattern) else 0x5555555555555555. pass p of repetition r writes rotl(P, rot * (2r + p))
 *                (pass 1 complemented), verifies upward; reverse_verify adds a downward verify after each upward one.
 *   march        D = pattern (have_pattern) else 0. up(w D); up(r D, w ~D); up(r ~D, w D); down(r D, w ~D);
 *                down(r ~D, w D); down(r D). pass = element 0..5.
 *   moving-inv   P0 = rotl(pattern (have_pattern) else 1, rot). Round r (0..rounds-1, default 4) uses P = rotl(P0, q),
 *                q = (16 * r + r / 4) & 63, i.e. 0, 16, 32, 48 for the four default rounds: up write P; up (verify P,
 *                write ~P); down (verify ~P, write P); reverse_verify adds a downward verify of P. pass = round.
 *   random       4 passes. g = gen(key(.., pass, ..), i), v = rot ? g ^ rotl(g, rot) : g. Write the chunk, verify it
 *                (reverse_verify: then verify it downward). Cross-check: see below.
 *   random-inv   2 passes. v as random. Write v; one upward sweep reads, checks and writes ~v; verify ~v.
 *   block-move / wide-move  The chunk splits into halves A = [lo, lo+h) and B = [lo+h, lo+2h), h = floor(n / 2).
 *                k = shift_k mod (h / 8) lines, times 8 words (h >= 8), or shift_k mod h words (0 < h < 8), or 0 (h == 0).
 *                Copy c = 0..7 (pass = c), K_c = key(.., c, ..): even copies fill A[j] = gen(K_c, j), copy
 *                B[(h - 1 - j + k) % h] = A[j], verify B in the order the copy wrote it (B[k-1] down to B[0], then
 *                B[h-1] down to B[k]); odd copies do the same with A and B swapped. An odd leftover
 *                word lo + 2h is written gen(K_0, 2h) with copy 0's fill and verified with copy 0's verify.
 *                wide-move: vector loads and non-temporal stores at the job's ISA (scalar for any unaligned head and tail).
 *   scatter      2 passes. n = chunk words, M = smallest power of two >= n. Order: x(t+1) = (a * x(t) + c) mod M,
 *                x(0) = 0, visiting x(1)..x(M) (x(M) = 0), a = (mix64(K) << 2) | 1, c = mix64(K ^ 1) | 1 (full period:
 *                a % 4 == 1, c odd), values >= n skipped (cycle walking). Write gen(K, lo + x) in that order; verify in
 *                the order of K' = mix64(K ^ 2).
 *   stride       K = key(.., 0, ..). Fill gen(K, i), then for s = s0, s0+2, s0+4, s0+6 (s0 = stride_s; pass = 0..3)
 *                visit every 64-byte line of the chunk once in the order 0, 2^s, 2*2^s, ..., 1, 1+2^s, ...: read, check
 *                and write the complement of each word.
 *   fade         Whole area, no units. P = pattern (have_pattern) else 0x5555.... hold 0: fill P, hold, verify;
 *                hold 1: fill ~P, hold, verify. hold_fn(u, hold_s) does the waiting (NULL = no wait).
 *
 * On a mismatch (spec 5.1): the word is re-read twice, its cache line flushed before each re-read (x86-64) so the re-read
 * comes from DRAM; any correct re-read = MTE_READ, both wrong = MTE_STORED; on_error is called; then the expected value is
 * written back (that write-back is not a write phase).
 *
 * DRAM, not cache: job.flush = mtest_flush_needed(chunk bytes, workers, LLC bytes; an unknown LLC = flush). With it set,
 * the chunk is flushed with CLFLUSHOPT (CLFLUSH without it) + sfence before every verify or read-check sweep; wide-move
 * writes with non-temporal stores in every run instead. With it clear, a sweep that reverses direction (march's first
 * down element, moving-inv's down verify, the reverse_verify passes of pattern and random) first flushes its starting
 * end, min(n, 2 x llc_bytes / nworkers) bytes (R3-1). res.flushes counts the units that were flushed, res.nt_chunks the units written with
 * non-temporal stores.
 *
 * Stop is checked only at unit (chunk) boundaries: a chunk is never left half-checked by the kernels themselves.
 *
 * The heartbeat (Task 6 fix round 1): every sweep runs in blocks of MTEST_BEAT_WORDS (2^20) words; between two blocks of
 * a sweep the kernels bump *job.beat (relaxed) and call job.on_block(u). A unit can take many seconds on a large area
 * (a whole-area stride unit about 15 s at 20 GB), so the engine sends PROGRESS from these beats ("no heartbeat for
 * 10 s" is the watchdog's meaning), and its on_block is where Stop and a give-back take effect inside a unit: it may
 * siglongjmp out of the job (the unit is then not counted). Both NULL: no beat, no call (the tests' path).
 *
 * Fault injection (test runs only, spec 11.1, memtest_fault.h): with job.faults != NULL the kernels call the mf_* hooks at
 * chunk boundaries (mf_pre_write / mf_post_write around every write phase, with the words it wrote: the chunk, or for the
 * move tests the half filled, the leftover word and the half copied into; mf_before_verify before random's and the move
 * tests' verify; mf_in_hold after each fade hold) and in the compare path: every kernel is compiled twice, and a unit
 * whose chunk holds a readflip word (mf_read_words) runs the faulted twin, whose compare sends those words' reads through
 * mf_on_read. With faults == NULL no mf_* function is called and the normal kernels carry no fault code. A build with
 * -DMTEST_VERIFY_OFF skips every compare (the negative control's unit only, spec 11.3).
 *
 * Cross-check (random with st->cross, barrier != NULL): worker w's area is verified by worker (w+1) % n. So worker v
 * writes its own chunk and verifies the same chunk of its peer area: the engine passes worker (v-1+n) % n's area as peer,
 * and v checks it against that worker's data. Barrier waits per unit, every worker, always the same count: 2 at the unit
 * boundary (mtest_cross_boundary: the barrier's serial thread latches the stop decision and the gate flag between them,
 * so every worker of the group stops, or calls on_gate, at the same unit), then 2 per pass (after the write, after the verify): 10 per unit. A stand-in that
 * keeps arriving without work (Task 6's barrier rule) must call mtest_cross_boundary at each unit boundary (it may be the
 * serial thread that stores the latch) and then wait 8 times. The latch is one per process: one cross-check group runs
 * at a time (the engine runs one step at a time). When peer is NULL or peer_words != words the worker verifies its own
 * area but keeps the same barrier waits. peer, peer_owner and nworkers are read again at every unit, so the engine can
 * re-pair the ring at a chunk boundary while every worker of the group is parked (a give-back, a SIGBUS).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_ALGO_H
#define SRS_MEMTEST_ALGO_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include "memtest_profile.h"

enum { MTE_READ = 1, MTE_STORED = 2 };
#define MTEST_BEAT_WORDS (1u << 20)                  /* the heartbeat block: 2^20 words = 8 MiB */
typedef struct {
    int step, seq, cycle, pass, worker, cpu, kind, test;     /* worker = the area's owner (cross-check: the writer) */
    unsigned long long offset, vaddr, read, expect;   /* offset in bytes in the worker's area */
} mtest_err;
struct mf_faults;
typedef struct {
    const mtest_step *st;
    int step, seq, cycle, worker, cpu, nworkers;
    uint64_t *area; size_t words;            /* this worker's area */
    uint64_t *peer; size_t peer_words;       /* cross-check: the area this worker verifies, worker (w-1+n) % n's (NULL = own) */
    int peer_owner;                          /* > 0: peer belongs to worker peer_owner - 1 instead (the engine's ring over
                                                the workers left; area, peer and peer_owner are re-read at every unit) */
    unsigned long long units;                /* chunk-repetitions */
    size_t chunk_words; int flush, isa;      /* isa: resolved, never CM_ISA_AUTO (clamped to the CPU's best anyway) */
    unsigned long long llc_bytes;            /* last-level cache (0 = unknown): the reversal flush, 2 x LLC / nworkers */
    const int *stop;                         /* __atomic_load_n, at chunk boundaries */
    pthread_barrier_t *barrier;              /* cross-check lockstep, NULL otherwise */
    const int *gate;                         /* cross-check: latched with stop at each unit boundary; when set (and the
                                                group does not stop) every worker calls on_gate(u) there, after the
                                                boundary's waits and before the unit reads area/peer (the engine parks) */
    void (*on_gate)(void *u);
    unsigned long long *beat;                /* heartbeat: +1 every MTEST_BEAT_WORDS words inside a sweep (NULL = none) */
    void (*on_block)(void *u);               /* called at the same points; may siglongjmp out of the job (NULL = none) */
    void (*on_error)(void *u, const mtest_err *e);
    void (*on_chunk)(void *u, unsigned long long units_done);
    int  (*hold_fn)(void *u, double seconds); /* fade: 0 = held fully, 1 = stopped */
    double hold_s;
    struct mf_faults *faults;                /* NULL in normal runs */
    void *u;
} mtest_job;
enum { MTJ_DONE, MTJ_STOPPED };
typedef struct {
    unsigned long long units_done, flushes, nt_chunks, errors, read_errs, stored_errs;
    unsigned bit[64]; int status;
} mtest_jobres;

uint64_t mtest_mix64(uint64_t x);                       /* MurmurHash3 fmix64 (as burner.c mix64) */
uint64_t mtest_key(uint64_t seed, int step, int seq, int cycle, int rep, int pass, int worker);
uint64_t mtest_gen(uint64_t key, uint64_t idx);
int      mtest_algo_run(const mtest_job *j, mtest_jobres *r);   /* MTJ_DONE / MTJ_STOPPED (also in r->status) */
int      mtest_cross_boundary(const mtest_job *j);     /* cross-check unit boundary: 2 barrier waits; 1 = the group stops */
/* The barrier rule (Task 6): this thread's cross-check barrier waits so far (it only grows; take the difference over a
   job), and the stand-in for a worker whose job ended early (SIGBUS mid-unit, a give-back, a hang that was stopped):
   given the waits its job already made, it makes the rest of the current unit's waits and then arrives at every later
   unit's waits without work, until the group stops or j->units are done. No barrier is ever short of a participant. */
unsigned long long mtest_barrier_waits(void);
void     mtest_cross_standin(const mtest_job *j, unsigned long long waits_done);
int      mtest_base_reps(int test);                    /* the R table; 0 for fade */
unsigned long long mtest_units(int test, int main_pct, int step_pct, size_t area_words, size_t chunk_words, int *rounded_up);
int      mtest_flush_needed(size_t chunk_bytes, int nworkers, unsigned long long llc_bytes);
uint64_t mtest_area_sum(const uint64_t *a, size_t words);  /* FNV-1a 64 over the words' bytes, little-endian: known answers */
/* A worker's area: mmap'd, 2 MiB aligned, zero-filled; madvise(MADV_HUGEPAGE) when huge. memfd_alias (test runs with the
 * alias fault only): memfd-backed (MAP_SHARED) and 4 KiB page pb mapped onto page pa's file offset; normal runs pass 0
 * and get anonymous memory (spec 10.2). No locking, no first touch (the engine does both). NULL + why on failure. */
uint64_t *mtest_area_alloc(size_t bytes, int huge, int memfd_alias, long pa, long pb, char *why, size_t n);
void     mtest_area_free(uint64_t *a, size_t bytes);
/* Seconds for one run of p on area_bytes (all workers together) at bw bytes/s (<= 0: 67e9). Traffic step: 15 s per base
 * round x main Time % x step Time % / 10000 (at least one repetition = 1/R round) x area / 20 GB x 67e9 / bw; fade: 2 x W.
 * Cycles = 0 (until Stop) gives one cycle. Steps that cannot run count 0. */
double   mtest_estimate_s(const mtest_profile *p, double area_bytes, double bw_bytes_s);
int      mtest_fade_wait_s(const mtest_step *s);           /* min(600, wait_s * time_pct / 100), wait default 60 */
size_t   mtest_chunk_words(size_t area_words, long chunk_mb, int *clamped);   /* L17 */
int      mtest_resolve_isa(int asked, char *note, size_t n);                  /* M6: never above the CPU's best */
const char *mtest_isa_name(int isa);                    /* "SSE2" "AVX2" "AVX-512" ("auto" for CM_ISA_AUTO) */

#ifdef MTEST_COUNTERS
/* Test builds only (tests/memtest_algo_unit.c): what the kernels really did. Never compiled into SRS itself. */
typedef struct {
    unsigned long long reads;               /* verify / read-check compares, all jobs since the last reset */
    unsigned long long rev_flushes, rev_words;   /* reversal flushes (flush == 0) and the words they covered */
    int isa_used;                           /* the ISA the last wide-move job ran its kernels at */
    const uint64_t *cov_base; size_t cov_words;   /* coverage of one area (cov_base NULL = off) */
    unsigned char *cov_w, *cov_v;           /* per word: written / verified at least once */
    unsigned *cov_ord;                      /* per word (NULL = off): the order of its first verify, from 1 */
    unsigned cov_next;
    const uint64_t *rev_lo[16], *rev_hi[16]; int rev_n;   /* the first 16 reversal flushes: the flushed range [lo, hi) */
    unsigned long long mf_calls;            /* mf_* hook calls (memtest_fault.c), NULL or not: 0 when faults == NULL */
} mtest_counters;
extern mtest_counters mtest_cnt;
#endif

#endif
