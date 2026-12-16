#include "jobs.h"

#include <stdbool.h>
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
static long get(Atomic *a) { return _InterlockedOr(a, 0); }
static void set(Atomic *a, long v) { _InterlockedExchange(a, v); }
static long add(Atomic *a, long v) { return _InterlockedExchangeAdd(a, v); }  // returns the old value
static long peek(Atomic *a) { return *a; }
#else
typedef long Atomic;
static long get(Atomic *a) { return __atomic_load_n(a, __ATOMIC_SEQ_CST); }
static void set(Atomic *a, long v) { __atomic_store_n(a, v, __ATOMIC_SEQ_CST); }
static long add(Atomic *a, long v) { return __atomic_fetch_add(a, v, __ATOMIC_SEQ_CST); }
static long peek(Atomic *a) { return __atomic_load_n(a, __ATOMIC_ACQUIRE); }
#endif

// --- Pool -----------------------------------------------------------------
struct Jobs {
    int threads;
    Thread handles[MAX_THREADS];

    // The current loop. Written only while it is closed and no worker is active.
    JobFn fn;
    void *context;
    int count, chunk, chunks;

    Atomic next;        // next chunk to take
    Atomic open;        // the loop fields are valid
    Atomic active;      // workers that may be looking at them
    Atomic generation;  // grows with every loop; changed under the lock
    Atomic quit;
    Lock lock;
    Signal wake;
    int sleeping;  // protected by the lock
};

static void work(Jobs *j) {
    for (;;) {
        int c = (int)add(&j->next, 1);
        if (c >= j->chunks) return;
        int begin = c * j->chunk, end = begin + j->chunk;
        j->fn(j->context, begin, end < j->count ? end : j->count);
    }
}

static THREAD_FUNC worker(void *arg) {
    Jobs *j = arg;
    long seen = 0;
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
        if (get(&j->open)) work(j);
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
    if (j->threads == 1 || count <= chunk) {
        for (int begin = 0; begin < count; begin += chunk)
            fn(context, begin, begin + chunk < count ? begin + chunk : count);
        return;
    }
    j->fn = fn;
    j->context = context;
    j->count = count;
    j->chunk = chunk;
    j->chunks = (count + chunk - 1) / chunk;
    set(&j->next, 0);
    set(&j->open, 1);
    wake_workers(j);
    work(j);
    set(&j->open, 0);
    for (int i = 0; get(&j->active) > 0; i++) {
        if (i < SPIN_ROUNDS) cpu_pause();
        else thread_yield();
    }
}

Jobs *jobs_create(int threads) {
    Jobs *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    if (threads <= 0) threads = core_count();
    if (threads > MAX_THREADS) threads = MAX_THREADS;
    lock_init(&j->lock, &j->wake);
    j->threads = 1;
    while (j->threads < threads && thread_start(&j->handles[j->threads], worker, j)) j->threads++;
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
