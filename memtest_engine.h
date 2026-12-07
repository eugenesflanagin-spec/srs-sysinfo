/* memtest_engine.h - Memory Test (SRS 4.0): the engine child and its pipe protocol (spec 4 approach B, 9.2, 10.2-10.3).
 *
 * The controller (memtest.c, Task 7) starts the engine with mtk_spawn FROM ITS OWN CONTROLLER THREAD (PR_SET_PDEATHSIG
 * follows the forking thread): /proc/self/exe --memtest-engine, stdin = the command pipe, stdout = the event pipe,
 * stderr = $XDG_CACHE_HOME/srs/memtest-engine.log ($HOME/.cache when XDG_CACHE_HOME is unset). /proc/self/exe runs the
 * same inode after a package upgrade, so the two ends are always the same build.
 * Every fd the child dups onto 0..2 is moved to 3 or above first, so an SRS started with fd 0, 1 or 2 closed cannot
 * cross them (stderr on the event pipe).
 *
 * The protocol: fixed 1024-byte records (mtk_msg), one write() each (< PIPE_BUF: atomic, so threads never interleave).
 * Every received record goes through mtk_check before use. A partial record at EOF is discarded.
 *
 *   controller -> engine
 *     ALLOC    once, first: workers, per-worker MiB, lock granularity, lock, huge pages, the CPU of each worker.
 *              Answered by READY, or by FAIL (then the engine exits 1).
 *     STEP     one step on every worker that still has its area, at once: ONE mtest_algo_run per worker per STEP (a
 *              pause or a give-back never splits a job, so the once-per-step burst fires once). units 0 = the engine
 *              computes them (mtest_units with main_pct and the step's Time %, rounded_up reported); chunk_words 0 = from
 *              the step's ChunkMB; llc_bytes 0 = the engine's own reading (READY.llc_bytes); isa CM_ISA_AUTO = resolved here;
              nworkers_cross is informational (the engine pairs cross-check over the areas it still has, any two or more).
 *              Answered by PROGRESS / ERROR / HOLD / SIGBUS records and one STEP_END, or by FAIL (the step did not run;
 *              the engine waits for the next command), e.g. a burst larger than the words the step verifies.
 *     STOP     the running step ends with status STOPPED within one heartbeat block (2^20 words inside a sweep; a hold:
 *              within 100 ms). The unit it cut short is not counted (units_done counts whole units).
 *     SHRINK   keep = k: the areas of workers >= k are unlocked and unmapped, answered by SHRUNK. In a plain step the
 *              workers park at the next heartbeat block; in a cross-check step the whole group parks at its next unit
 *              boundary (a peer still reads the area until the ring is re-paired there). The released workers stay
 *              pinned and idle for the rest of the run (ruling R-h). During a step SHRUNK comes before STEP_END.
 *     QUIT     stop, free everything, exit 0. EOF on stdin means the same.
 *   engine -> controller
 *     READY    workers, per_mib, locked_mib (lock_partial + why when not all of it), huge_pct (-1 = not readable),
 *              pin_failed (workers left unpinned: their CPU is outside the engine's allowed CPUs at start, or pinning
 *              failed; why names the CPUs), llc_bytes + llc_fallback (mtest_llc_read: the run record keeps the flag).
 *     PROGRESS per worker: at a finished unit, at most every 100 ms (the first and the last unit of a step always: the
 *              last one, units_done == units_total, tells the watchdog this worker's job is over; a worker that
 *              left its job early - SIGBUS, its own or a peer's, a give-back, Stop - is announced once the same way), and the
 *              heartbeat: at most once a second for a worker whose kernels made a beat (every 2^20 words,
 *              memtest_algo.h) or that is parked at a give-back or in a refresh hold. THE WATCHDOG'S MEANING
 *              (integrator ruling, fix round 1): no PROGRESS for 10 s = no heartbeat for 10 s = a hang; one unit may
 *              take far longer (a whole-area stride unit is about 15 s at 20 GB). units_done = the last finished unit.
 *     ERROR    full records, at most 256 per step (all workers together); STEP_END has every count.
 *     HOLD     once a second during a refresh hold: the seconds left.
 *     SIGBUS   the kernel took a page away (BUS_MCEERR_AR/AO): worker = the area's owner, code, the address, locked_mib =
 *              how much of that area was locked (the controller's lock figure drops by it with the area). That worker's
 *              step ends; its area is dropped for the rest of the run (unmapped after the step); the others go on.
 *     STEP_END one per step, the totals: status MTJ_DONE (every worker still in the step finished) or MTJ_STOPPED (STOP);
 *              worker_bus = the first worker whose step a SIGBUS ended (-1 = none); errors found in a dropped area after
 *              its SIGBUS, or in the area of a worker that left the step (until the cross-check ring is re-paired at the
              next chunk boundary), are not counted: not_counted says how many. units_done = the fewest units a worker that ran to the end finished; jobs =
 *              mtest_algo_run calls (= the workers that started the step); burst_short + note when a burst landed on
 *              fewer words than asked; note also says when cross-check fell back to each worker checking its own area.
 *              nonresident_pages = mincore's count over the areas when not fully locked.
 *     SHRUNK   the workers that still have an area, their MiB, and how much of that is locked (locked_mib <= mib_total).
 *     FAIL     why (ALLOC refused or failed: the engine then exits 1; a STEP refused: the engine goes on).
 *
 * Safety (spec 10.1, M11): outside SRS_TESTING=1 any SRS_TEST_MEMTEST_* or SRS_TEST_SYSFS_ROOT variable makes the engine
 * answer FAIL "test settings found outside test mode - not started" and exit before anything is allocated. Inside test
 * mode SRS_TEST_MEMTEST_MB (16..256) must be set and the ALLOC total must fit in it ("tests run only on a made-up size").
 * Test hooks (SRS_TESTING=1 only): SRS_TEST_MEMTEST_FAULT (memtest_fault.h; sigbus:<w> calls the SIGBUS handler body with
 * the made-up address of word w of worker 0 right after worker 0 writes it; hang:<test> = worker 0 sleeps without
 * finishing chunks in that test; oom = raise(SIGKILL) after READY), SRS_TEST_MEMTEST_NOLOCK (mlock fails at once),
 * SRS_TEST_MEMTEST_ALLOC_DELAY_MS (a sleep per granule), SRS_TEST_MEMTEST_MEMAVAIL (the lock floor reads it),
 * SRS_TEST_MEMTEST_PROTO=garbage|short (one bad record instead of READY, then exit), SRS_TEST_MEMTEST_BLOCK_DELAY_MS (a
 * sleep in every heartbeat block: a slow unit, for the heartbeat and Stop tests), SRS_TEST_MEMTEST_PEER_BUS=<w> (once, in a
 * cross-check step, worker w takes an AR SIGBUS on a word of the peer area it verifies: the verifier's path).
 *
 * x86-64 Linux only: elsewhere mtk_engine_main answers FAIL and returns 2, mtk_spawn refuses (mtest_available() is 0).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_ENGINE_H
#define SRS_MEMTEST_ENGINE_H
#include <stddef.h>
#include <stdint.h>
#include "memtest_algo.h"
#include "memtest_sys.h"

#define MTK_MAGIC 0x4D544B31u                 /* "MTK1" */
#define MTK_VER 1
#define MTK_LEN 1024
#define MTK_MAX_W MTEST_MAX_WORKERS           /* 256 (memtest_sys.h, L8) */
#define MTK_MAX_ERRORS 256                    /* full ERROR records per step */
enum { MTK_ALLOC = 1, MTK_STEP, MTK_STOP, MTK_SHRINK, MTK_QUIT,                       /* controller -> engine */
       MTK_READY = 16, MTK_PROGRESS, MTK_ERROR, MTK_HOLD, MTK_SIGBUS, MTK_STEP_END, MTK_SHRUNK, MTK_FAIL };
typedef struct {
    uint32_t magic, type, ver, len;           /* ver = 1; len = 1024 */
    union {
        struct { int32_t nworkers, lock, huge, pad; int64_t per_mib, gran_mib; uint16_t cpu[MTK_MAX_W]; } alloc;
        struct { mtest_step st; int32_t step, seq, cycle, nworkers_cross; uint64_t units, chunk_words, llc_bytes;
                 int32_t isa, hold_s, main_pct, pad; } step;          /* main_pct: the profile's Time % (0 = 100) */
        struct { int32_t keep; } shrink;
        struct { int32_t workers, lock_partial, huge_pct, pin_failed; int64_t per_mib, locked_mib;
                 char version[24], why[160]; uint64_t llc_bytes; int32_t llc_fallback, pad; } ready;
        struct { int32_t worker; uint64_t units_done, units_total; } progress;
        struct { mtest_err e; } error;
        struct { int32_t left_s; } hold;
        struct { int32_t worker, code; uint64_t addr; int64_t locked_mib; } sigbus;
        struct { int32_t step, status, rounded_up, worker_bus; uint64_t errors, read_errs, stored_errs, flushes,
                 nt_chunks, units_done, nonresident_pages; uint32_t bit[64]; int32_t jobs, burst_short; char note[160];
                 uint64_t not_counted; } end;
        struct { int32_t workers; int64_t mib_total, locked_mib; } shrunk;
        struct { char why[200]; } fail;
        unsigned char raw[1008];
    } u;
} mtk_msg;
_Static_assert(sizeof(mtk_msg) == MTK_LEN, "mtk_msg must be exactly 1024 bytes");

/* nworkers / area_words: what the receiver knows (0 = not known yet: the worker and offset checks are skipped). 0 ok;
   -1 + why (wrong magic, version or length, a type out of range, counts out of range, worker >= nworkers, an offset outside
   the area, a string without its NUL). */
int  mtk_check(const mtk_msg *m, int nworkers, size_t area_words, char *why, size_t n);
int  mtk_engine_main(int argc, char **argv);                                              /* --memtest-engine */
void mtk_init(mtk_msg *m, int type);                                                      /* zeroed, header filled */
int  mtk_send(int fd, const mtk_msg *m);                                                  /* 0 / -1 */
/* acc: MTK_LEN bytes the caller keeps per pipe, *accn its fill (start at 0). 1 = one record in m, 0 = need more (EAGAIN,
   EINTR or a part of a record), -1 = EOF or a read error (a partial record is discarded). */
int  mtk_recv(int fd, mtk_msg *m, unsigned char *acc, size_t *accn);
/* Starts the engine child (call it from the controller thread). *cmd_fd = its stdin (write commands), *ev_fd = its
   stdout (read events), both O_CLOEXEC. 0 ok; -1 + why. The caller reaps *pid. */
int  mtk_spawn(int *pid, int *cmd_fd, int *ev_fd, char *why, size_t n);

#endif
