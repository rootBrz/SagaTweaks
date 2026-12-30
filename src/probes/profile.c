/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "support/log.h"

#define REPORT_INTERVAL_MS 1000

static const char *const k_names[PROFILE_SLOTS] = {
    "game update", "limiter/render", "render lock",  "texture lock", "other lock", "texture load", "shader build",
    "file I/O",    "WAV I/O",        "Present",      "D3DX compile", "Create VS",  "Create PS",    "Texture API",
};

typedef struct Counter {
    LONG calls;
    LONG total;
    LONG longest;
} Counter;

/* One per thread: a lock would add to the times that are measured. */
typedef struct ThreadCounters {
    struct ThreadCounters *next;
    Counter counters[PROFILE_SLOTS];
} ThreadCounters;

static ThreadCounters *g_threads;
static CRITICAL_SECTION g_threads_lock;
static LARGE_INTEGER g_frequency;
static __thread ThreadCounters *g_thread;

void ProfileInit(void)
{
    InitializeCriticalSection(&g_threads_lock);
    QueryPerformanceFrequency(&g_frequency);
}

static ThreadCounters *CurrentThread(void)
{
    if (g_thread)
        return g_thread;
    g_thread = calloc(1, sizeof *g_thread);
    if (!g_thread)
        return NULL;
    EnterCriticalSection(&g_threads_lock);
    g_thread->next = g_threads;
    g_threads = g_thread;
    LeaveCriticalSection(&g_threads_lock);
    return g_thread;
}

LONGLONG ProfileStart(void)
{
    LARGE_INTEGER now;

    if (!g_frequency.QuadPart || !CurrentThread())
        return 0;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

DWORD MicrosecondsSince(LONGLONG start)
{
    LARGE_INTEGER now;

    QueryPerformanceCounter(&now);
    return (DWORD)((double)(now.QuadPart - start) * 1000000.0 / (double)g_frequency.QuadPart);
}

void ProfileStop(ProfileSlot slot, LONGLONG start)
{
    Counter *counter;
    LONG time;

    if (!start || !g_thread)
        return;
    counter = &g_thread->counters[slot];
    time = (LONG)MicrosecondsSince(start);
    counter->calls++;
    counter->total += time;
    if (counter->longest < time)
        counter->longest = time;
}

static void MoveInto(Counter *sum, Counter *counter)
{
    LONG longest = InterlockedExchange(&counter->longest, 0);

    sum->calls += InterlockedExchange(&counter->calls, 0);
    sum->total += InterlockedExchange(&counter->total, 0);
    if (sum->longest < longest)
        sum->longest = longest;
}

static void CollectCounters(Counter sums[PROFILE_SLOTS])
{
    ThreadCounters *thread;
    int slot;

    EnterCriticalSection(&g_threads_lock);
    for (thread = g_threads; thread; thread = thread->next)
        for (slot = 0; slot < PROFILE_SLOTS; slot++)
            MoveInto(&sums[slot], &thread->counters[slot]);
    LeaveCriticalSection(&g_threads_lock);
}

void ProfileFrame(void)
{
    static DWORD last_report;
    Counter sums[PROFILE_SLOTS] = { 0 };
    DWORD now = GetTickCount();
    int slot;

    if (!g_frequency.QuadPart || now - last_report < REPORT_INTERVAL_MS)
        return;
    last_report = now;
    CollectCounters(sums);
    for (slot = 0; slot < PROFILE_SLOTS; slot++)
        if (sums[slot].calls || sums[slot].longest)
            Log("profile %-13s calls %5ld total %8.1f ms max %7.1f ms\n", k_names[slot], sums[slot].calls,
                sums[slot].total / 1000.0, sums[slot].longest / 1000.0);
}
