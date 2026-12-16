// Small thread pool that splits loops across CPU cores, plus the few atomics the simulation needs.
#ifndef JOBS_H
#define JOBS_H

#include <stdint.h>

typedef struct Jobs Jobs;

// Handles items [begin, end) of a loop. Chunks run in any order and on any thread,
// so the result must not depend on either.
typedef void (*JobFn)(void *context, int begin, int end);

Jobs *jobs_create(int threads);  // 0 = one per logical core; includes the calling thread
void jobs_destroy(Jobs *jobs);
int jobs_threads(const Jobs *jobs);
double wall_seconds(void);  // for measuring durations

// Runs fn over [0, count) in pieces of at most chunk items and returns when all are done.
// Every begin is a multiple of chunk.
void jobs_run(Jobs *jobs, int count, int chunk, JobFn fn, void *context);

#if defined(_MSC_VER)
#include <intrin.h>
static inline void atomic_add_i32(int32_t *p, int32_t v) { _InterlockedExchangeAdd((volatile long *)p, v); }
static inline void atomic_min_u64(uint64_t *p, uint64_t v) {
    uint64_t old = *(volatile uint64_t *)p;
    while (v < old) {
        uint64_t seen = (uint64_t)_InterlockedCompareExchange64((volatile __int64 *)p, (__int64)v, (__int64)old);
        if (seen == old) break;
        old = seen;
    }
}
#else
static inline void atomic_add_i32(int32_t *p, int32_t v) { __atomic_fetch_add(p, v, __ATOMIC_RELAXED); }
static inline void atomic_min_u64(uint64_t *p, uint64_t v) {
    uint64_t old = __atomic_load_n(p, __ATOMIC_RELAXED);
    while (v < old && !__atomic_compare_exchange_n(p, &old, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}
#endif

#endif
