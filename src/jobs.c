#include "jobs.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#define MAX_THREADS 64
#define SPIN_ROUNDS 2000  // waiting this long (tens of microseconds) is cheaper than sleeping and waking

// --- Platform layer -------------------------------------------------------
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE Thread;
typedef SRWLOCK Lock;
typedef CONDITION_VARIABLE Signal;
#define THREAD_FUNC DWORD WINAPI
#define THREAD_RETURN 0
static void lock_init(Lock *l, Signal *s) { InitializeSRWLock(l); InitializeConditionVariable(s); }
static void lock(Lock *l) { AcquireSRWLockExclusive(l); }
static void unlock(Lock *l) { ReleaseSRWLockExclusive(l); }
static void signal_wait(Signal *s, Lock *l) { SleepConditionVariableSRW(s, l, INFINITE, 0); }
static void signal_all(Signal *s) { WakeAllConditionVariable(s); }
static void thread_yield(void) { SwitchToThread(); }
static bool thread_start(Thread *t, LPTHREAD_START_ROUTINE fn, void *arg) {
    *t = CreateThread(NULL, 0, fn, arg, 0, NULL);
    return *t != NULL;
}
static void thread_join(Thread t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
static int core_count(void) { SYSTEM_INFO info; GetSystemInfo(&info); return (int)info.dwNumberOfProcessors; }
static void cpu_pause(void) { YieldProcessor(); }
double wall_seconds(void) {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return (double)now.QuadPart / (double)frequency.QuadPart;
}
#else
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
typedef pthread_t Thread;
typedef pthread_mutex_t Lock;
typedef pthread_cond_t Signal;
#define THREAD_FUNC void *
#define THREAD_RETURN NULL
static void lock_init(Lock *l, Signal *s) { pthread_mutex_init(l, NULL); pthread_cond_init(s, NULL); }
static void lock(Lock *l) { pthread_mutex_lock(l); }
static void unlock(Lock *l) { pthread_mutex_unlock(l); }
static void signal_wait(Signal *s, Lock *l) { pthread_cond_wait(s, l); }
static void signal_all(Signal *s) { pthread_cond_broadcast(s); }
static void thread_yield(void) { sched_yield(); }
static bool thread_start(Thread *t, void *(*fn)(void *), void *arg) { return pthread_create(t, NULL, fn, arg) == 0; }
static void thread_join(Thread t) { pthread_join(t, NULL); }
static int core_count(void) { return (int)sysconf(_SC_NPROCESSORS_ONLN); }
static void cpu_pause(void) {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#endif
}
double wall_seconds(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}
#endif

// Sequentially consistent operations
#if defined(_MSC_VER)
typedef volatile long Atomic;
typedef volatile __int64 Atomic64;
static long get(Atomic *a) { return _InterlockedOr(a, 0); }
static void set(Atomic *a, long v) { _InterlockedExchange(a, v); }
static long add(Atomic *a, long v) { return _InterlockedExchangeAdd(a, v); }  // returns the old value
static long peek(Atomic *a) { return *a; }
static uint64_t peek64(Atomic64 *a) { return (uint64_t)*a; }
// Puts in the new value if the old one is still there, and says whether it was
static bool swap64(Atomic64 *a, uint64_t old, uint64_t value) { return _InterlockedCompareExchange64(a, (__int64)value, (__int64)old) == (__int64)old; }
#else
typedef long Atomic;
typedef uint64_t Atomic64;
static long get(Atomic *a) { return __atomic_load_n(a, __ATOMIC_SEQ_CST); }
static void set(Atomic *a, long v) { __atomic_store_n(a, v, __ATOMIC_SEQ_CST); }
static long add(Atomic *a, long v) { return __atomic_fetch_add(a, v, __ATOMIC_SEQ_CST); }
static long peek(Atomic *a) { return __atomic_load_n(a, __ATOMIC_ACQUIRE); }
static uint64_t peek64(Atomic64 *a) { return __atomic_load_n(a, __ATOMIC_ACQUIRE); }
static bool swap64(Atomic64 *a, uint64_t old, uint64_t value) { return __atomic_compare_exchange_n(a, &old, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
#endif

// --- Tiny numbers ---------------------------------------------------------
// Speed: a spin or speed that fades by a share per step never reaches zero. It ends at the smallest numbers a float
// can hold and stays there, and the processor works with those about a hundred times slower. After a few minutes
// a third of all creatures drifted like that. While a loop runs, such numbers count as zero, on every thread
// and also with one thread, so the result does not depend on the number of threads.
#if defined(__SSE2__) || defined(_M_X64)
#include <xmmintrin.h>
#define TINY_AS_ZERO 0x8040  // results and inputs below the smallest normal number are zero
static unsigned tiny_as_zero(void) {
    unsigned before = _mm_getcsr();
    _mm_setcsr(before | TINY_AS_ZERO);
    return before;
}
static void tiny_as_before(unsigned before) { _mm_setcsr(before); }
#else
static unsigned tiny_as_zero(void) { return 0; }
static void tiny_as_before(unsigned before) { (void)before; }
#endif

// --- Pool -----------------------------------------------------------------
// Speed: every thread has its own share of the chunks of a loop, always the same part of it, and takes others only
// when its own are done. So in every loop over the creatures a thread works on the same ones as in the loop before,
// and their data is still in the cache of its core. With one counter for all, any thread took any chunk, and
// the data of every creature moved from core to core several times per step.
// A share is one number, so that it can be changed in one go: the round it was set up for, the next chunk for the
// thread itself, and the end, from where the others take theirs. Each lies in its own lines of memory.
#define SHARE_BITS 24  // for a chunk number
#define MOST_CHUNKS ((1 << SHARE_BITS) - 1)
typedef struct {
    Atomic64 chunks;
    char apart[120];
} Share;

static uint64_t share_of(int round, int64_t first, int64_t end) { return (uint64_t)round << 2 * SHARE_BITS | (uint64_t)first << SHARE_BITS | (uint64_t)end; }

typedef struct { struct Jobs *jobs; int thread; } Start;

struct Jobs {
    int threads;
    Thread handles[MAX_THREADS];
    Start starts[MAX_THREADS];

    // The current loop. Written only while it is closed and no worker is active.
    JobFn fn;
    void *context;
    int count, chunk, chunks;
    int round;  // changes with every loop, 1 to 65535

    Share shares[MAX_THREADS];
    Atomic open;        // the loop fields are valid
    Atomic active;      // workers that may be looking at them
    Atomic generation;  // grows with every loop; changed under the lock
    Atomic quit;
    Lock lock;
    Signal wake;
    int sleeping;  // protected by the lock
};

// Takes a chunk from the share of a thread: the next one if it is its own, else the last. Returns -1 if none is left.
static int take_chunk(Jobs *j, int owner, bool own) {
    Share *share = &j->shares[owner];
    for (;;) {
        uint64_t seen = peek64(&share->chunks), now = seen;
        bool begun = (int)(seen >> 2 * SHARE_BITS) == j->round;
        // Whoever comes first sets it up for this loop; everybody works out the same
        if (!begun) now = share_of(j->round, (int64_t)owner * j->chunks / j->threads, (int64_t)(owner + 1) * j->chunks / j->threads);
        int first = (int)(now >> SHARE_BITS & MOST_CHUNKS), end = (int)(now & MOST_CHUNKS);
        if (first >= end) {
            if (!begun) swap64(&share->chunks, seen, now);  // so that nothing old is ever taken for new
            return -1;
        }
        if (swap64(&share->chunks, seen, own ? share_of(j->round, first + 1, end) : share_of(j->round, first, end - 1))) return own ? first : end - 1;
    }
}

static void work(Jobs *j, int thread) {
    for (int n = 0; n < j->threads; n++) {  // its own share, then what the others have left
        int owner = (thread + n) % j->threads;
        for (int c; (c = take_chunk(j, owner, n == 0)) >= 0;) {
            int begin = c * j->chunk, end = begin + j->chunk;
            j->fn(j->context, begin, end < j->count ? end : j->count);
        }
    }
}

static THREAD_FUNC worker(void *arg) {
    Start *start = arg;
    Jobs *j = start->jobs;
    long seen = 0;
    tiny_as_zero();
    for (;;) {
        for (int i = 0; i < SPIN_ROUNDS && peek(&j->generation) == seen; i++) cpu_pause();
        if (peek(&j->generation) == seen) {
            lock(&j->lock);
            j->sleeping++;
            while (peek(&j->generation) == seen) signal_wait(&j->wake, &j->lock);
            j->sleeping--;
            unlock(&j->lock);
        }
        seen = get(&j->generation);
        if (get(&j->quit)) return THREAD_RETURN;
        // Announce first, then look: the owner closes first, then waits for the
        // announced ones. A worker arriving late therefore never touches a dead loop.
        add(&j->active, 1);
        if (get(&j->open)) work(j, start->thread);
        add(&j->active, -1);
    }
}

static void wake_workers(Jobs *j) {
    lock(&j->lock);
    add(&j->generation, 1);
    bool someone_sleeps = j->sleeping > 0;
    unlock(&j->lock);
    if (someone_sleeps) signal_all(&j->wake);
}

void jobs_run(Jobs *j, int count, int chunk, JobFn fn, void *context) {
    if (count <= 0) return;
    int chunks = (count + chunk - 1) / chunk;
    unsigned before = tiny_as_zero();  // the caller gets its own way of counting back
    if (j->threads == 1 || chunks == 1 || chunks > MOST_CHUNKS) {
        for (int begin = 0; begin < count; begin += chunk)
            fn(context, begin, begin + chunk < count ? begin + chunk : count);
        tiny_as_before(before);
        return;
    }
    j->fn = fn;
    j->context = context;
    j->count = count;
    j->chunk = chunk;
    j->chunks = chunks;
    j->round = j->round % 0xFFFF + 1;
    set(&j->open, 1);
    wake_workers(j);
    work(j, 0);
    set(&j->open, 0);
    for (int i = 0; get(&j->active) > 0; i++) {
        if (i < SPIN_ROUNDS) cpu_pause();
        else thread_yield();
    }
    tiny_as_before(before);
}

Jobs *jobs_create(int threads) {
    Jobs *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    if (threads <= 0) threads = core_count();
    if (threads > MAX_THREADS) threads = MAX_THREADS;
    lock_init(&j->lock, &j->wake);
    for (int i = 1; i < threads; i++) j->starts[i] = (Start){j, i};
    j->threads = 1;
    while (j->threads < threads && thread_start(&j->handles[j->threads], worker, &j->starts[j->threads])) j->threads++;
    return j;
}

void jobs_destroy(Jobs *j) {
    if (!j) return;
    set(&j->quit, 1);
    wake_workers(j);
    for (int i = 1; i < j->threads; i++) thread_join(j->handles[i]);
    free(j);
}

int jobs_threads(const Jobs *j) { return j->threads; }
