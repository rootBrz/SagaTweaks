/* SPDX-License-Identifier: GPL-3.0-only */
/* Opt-in level-start area preloading with a bounded dynamic pool and LRU fallback. */
#include "all.h"
#include <psapi.h>

#define AREA_BUFFER_SIZE 0x51ACu
#define AREA_DATA_OFFSET 0x6000u
#define AREA_LOADED 0x110u
#define AREA_ID 0x11Cu
#define AREA_MAX 1024

int g_preload_all = 1;
int g_preload_mb = 512;

static uint8_t *g_areas[AREA_MAX + 2];
static unsigned g_area_age[AREA_MAX + 2];
static unsigned g_area_clock;
static int g_area_count = 2;
static void *g_dynamic;
static size_t g_dynamic_bytes;
static size_t g_area_data_size;
static unsigned g_hits, g_loads;
static int g_preload_level = -1;
static int g_preload_pending;
static int g_preloading;
static SIZE_T g_preload_base;

static uint8_t **CurrentArea(void) { return (uint8_t **)0x00802C54u; }
static uint8_t **LoadingArea(void) { return (uint8_t **)0x00802C58u; }
static int AreaLoaded(const uint8_t *area) { return *(const int *)(area + AREA_LOADED); }
static int AreaId(const uint8_t *area) { return *(const int *)(area + AREA_ID); }

static SIZE_T PrivateUsage(void)
{
    PROCESS_MEMORY_COUNTERS counters;

    memset(&counters, 0, sizeof counters);
    counters.cb = sizeof counters;
    return GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters) ? counters.PagefileUsage : 0;
}

static int AreaIndex(const uint8_t *area)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i] == area)
            return i;
    return -1;
}

static void TouchArea(uint8_t *area)
{
    int i = AreaIndex(area);

    if (i >= 0)
        g_area_age[i] = ++g_area_clock;
}

static void ResetDynamicArea(uint8_t *area)
{
    DWORD base = (DWORD)(area + AREA_DATA_OFFSET);

    memset(area, 0, AREA_BUFFER_SIZE);
    *(DWORD *)(area + 0x100) = base;
    *(DWORD *)(area + 0x104) = base;
    *(DWORD *)(area + 0x108) = base + g_area_data_size;
}

static int __cdecl OtherAreaId(uint8_t *current)
{
    int target = *(const int *)0x00802C5Cu;
    int fallback = -1;
    int i;

    for (i = g_dynamic ? 2 : 0; i < g_area_count; i++) {
        if (g_areas[i] != current && AreaLoaded(g_areas[i])) {
            int id = AreaId(g_areas[i]);

            if (fallback == -1)
                fallback = id;
            if (id == target)
                return id;
        }
    }
    return fallback;
}

static uint8_t *SelectArea(uint8_t *current, int target)
{
    uint8_t *oldest = NULL;
    unsigned oldest_age = 0xFFFFFFFFu;
    int first = g_dynamic ? 2 : 0;
    int i;

    if (!current)
        return g_areas[0];
    for (i = first; i < g_area_count; i++)
        if (g_areas[i] != current && AreaLoaded(g_areas[i]) && AreaId(g_areas[i]) == target)
            return g_areas[i];
    for (i = first; i < g_area_count; i++)
        if (g_areas[i] != current && !AreaLoaded(g_areas[i]))
            return g_areas[i];
    for (i = first; i < g_area_count; i++) {
        if (g_areas[i] != current && g_area_age[i] < oldest_age) {
            oldest = g_areas[i];
            oldest_age = g_area_age[i];
        }
    }
    return oldest ? oldest : g_areas[first];
}

int __cdecl AreaLoad(void)
{
    int target = *(const int *)0x0093D848u;
    uint8_t *area;
    int reused, result;
    const uint8_t *meta = *(uint8_t **)0x00951B78u + (size_t)target * 0x130;
    char line[512];

    GrassPrepare();
    ((void (__cdecl *)(void))0x006DF940u)();
    area = SelectArea(*CurrentArea(), target);
    /* sub_560630 loads in place (no slot swap) when the level record has flag 8; levels like PodSprint_Status rely on it. */
    if (!g_preloading && *CurrentArea() && *LoadingArea() == *CurrentArea() && *(const int *)0x00803784u != -1 &&
        (*(const uint8_t *)(156 * (size_t)*(const int *)0x00803784u + *(const size_t *)0x00951354u + 122) & 8))
        area = *CurrentArea();
    *LoadingArea() = area;
    reused = AreaLoaded(area) && AreaId(area) == target;
    if (reused)
        g_hits++;
    else
        g_loads++;
    snprintf(line, sizeof line,
             "area pool: target %d %s, reuse %u, loads %u, slot %p, mem %08lx/%08lx/%08lx, flags %08lx, path %s, worker %d, busy %d",
             target, reused ? "REUSED" : "load", g_hits, g_loads, area,
             *(DWORD *)(area + 0x100), *(DWORD *)(area + 0x104), *(DWORD *)(area + 0x108),
             *(DWORD *)(meta + 100), meta + 64, ((int (__cdecl *)(void))0x004FF0A0u)(),
             ((int (__cdecl *)(void))0x004FEB90u)());
    Log(line);
    result = ((int (__cdecl *)(void *, int))0x0055FFB0u)(area, target);
    if (result) {
        *(int *)0x0093D84Cu = target;
        result = ((int (__cdecl *)(void *))0x0048CE00u)(area);
    }
    *(int *)0x0093D84Cu = -1;
    if (AreaLoaded(area))
        *(int *)0x00802C68u = target;
    return result;
}

static int AllocatePool(int count, uint8_t *current)
{
    size_t capacity = 0, budget;
    int i, max_slots;

    if (g_dynamic)
        return 1;
    if (current) {
        DWORD base = *(DWORD *)(current + 0x100);
        DWORD end = *(DWORD *)(current + 0x108);

        if (end > base)
            capacity = end - base;
    }
    if (!capacity) {
        uintptr_t base = *(uintptr_t *)0x007EF020u + *(DWORD *)0x0092487Cu;
        uintptr_t end = *(uintptr_t *)0x009248ACu;

        if (end > base)
            capacity = end - base;
    }
    capacity = (capacity + 4095u) & ~4095u;
    budget = (size_t)g_preload_mb * 1024u * 1024u;
    max_slots = capacity ? (int)(budget / capacity) : 0;
    if (max_slots < 1) {
        Log("area preload: current area capacity exceeds memory budget");
        return 0;
    }
    if (count > max_slots)
        count = max_slots;
    if (count > GrassSets() - 2)
        count = GrassSets() - 2;  /* every loaded area, the two stock slots included, needs a grass set */
    g_area_data_size = capacity;
    g_dynamic_bytes = (size_t)count * (AREA_DATA_OFFSET + capacity);
    g_dynamic = VirtualAlloc(NULL, g_dynamic_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_dynamic) {
        Log("area preload: pool allocation FAILED");
        g_dynamic_bytes = 0;
        g_area_data_size = 0;
        return 0;
    }
    for (i = 0; i < count; i++) {
        uint8_t *area = (uint8_t *)g_dynamic + (size_t)i * (AREA_DATA_OFFSET + capacity);

        g_areas[g_area_count] = area;
        g_area_age[g_area_count] = 0;
        g_area_count++;
        ResetDynamicArea(area);
    }
    return 1;
}

static int PreloadBudgetLeft(void)
{
    SIZE_T usage = PrivateUsage();

    if (!usage || !g_preload_base)
        return 1;
    return usage <= g_preload_base || usage - g_preload_base <= (SIZE_T)g_preload_mb * 1024u * 1024u;
}

static void ReleaseOtherDynamicAreas(uint8_t *current)
{
    int i;

    for (i = 2; i < g_area_count; i++) {
        if (g_areas[i] == current)
            continue;
        if (AreaLoaded(g_areas[i]))
            ((void (__cdecl *)(void *))0x0055F6C0u)(g_areas[i]);
        ResetDynamicArea(g_areas[i]);
        g_area_age[i] = 0;
    }
}

static void PreloadCurrentLevel(void)
{
    uint8_t *current = *CurrentArea();
    int current_id = current && AreaLoaded(current) ? AreaId(current) : -1;
    const uint8_t *records;
    static unsigned short ids[AREA_MAX];
    int record_count, count = 0, i, saved_target, saved_pending;
    int level;
    char line[160];

    if (!current || current_id < 0 || current_id >= AREA_MAX)
        return;
    level = *(const int *)(current + 296);
    if (level == *(const int *)0x00951B88u) {
        g_preload_level = -1;
        return;
    }
    if (level == g_preload_level)
        return;
    record_count = *(const int *)(current + 0x469C);
    records = *(const uint8_t **)(current + 0x4698);
    if (!records || record_count <= 0 || record_count > 256)
        return;
    ids[count++] = (unsigned short)current_id;
    for (i = 0; i < record_count; i++) {
        const uint8_t *record = records + (size_t)i * 296;
        int field;

        for (field = 240; field <= 242; field += 2) {
            int id = *(const short *)(record + field);
            int j;

            if (id < 0 || id >= AREA_MAX)
                continue;
            /* Hubs link many levels; the game only streams neighbors from the current level. */
            if (*(const signed char *)(*(const uint8_t **)0x00951B78u + (size_t)id * 0x130 + 0xA3) !=
                *(const int *)(current + 0x120))
                continue;
            for (j = 0; j < count; j++)
                if (ids[j] == id)
                    break;
            if (j == count)
                ids[count++] = (unsigned short)id;
        }
    }
    if (count <= 1) {
        snprintf(line, sizeof line, "area preload: current area %d has no same-level neighbors; skipped", current_id);
        Log(line);
        return;
    }
    ReleaseOtherDynamicAreas(current);
    g_preload_level = level;
    g_preload_base = PrivateUsage();
    if (!g_preload_base && count > 8) {
        count = 8;
        Log("area preload: process memory query unavailable, limiting pool to 8 areas");
    }
    if (!AllocatePool(count - 1, current))
        return;
    snprintf(line, sizeof line, "area preload: current area %d, %d areas, budget %d MiB", current_id, count, g_preload_mb);
    Log(line);
    g_preloading = 1;
    saved_target = *(const int *)0x0093D848u;
    saved_pending = *(const int *)0x00802C68u;
    for (i = 0; i < count; i++) {
        if (ids[i] == current_id)
            continue;
        {
            int slot;

            for (slot = 2; slot < g_area_count; slot++)
                if (!AreaLoaded(g_areas[slot]))
                    break;
            if (slot == g_area_count) {
                snprintf(line, sizeof line, "area preload: pool full after %d/%d areas", i, count);
                Log(line);
                break;
            }
        }
        if (!PreloadBudgetLeft()) {
            snprintf(line, sizeof line, "area preload: memory budget reached after %d/%d areas", i, count);
            Log(line);
            break;
        }
        *(int *)0x0093D848u = ids[i];
        AreaLoad();
        while (((int (__cdecl *)(void))0x004FEB90u)())
            Sleep(1);
        *(int *)0x00802C68u = -1;
    }
    *(int *)0x0093D848u = saved_target;
    *(int *)0x0093D84Cu = -1;
    *(int *)0x00802C68u = saved_pending;
    *LoadingArea() = current;
    g_preloading = 0;
}

int __cdecl AreaActivate(void)
{
    int result = ((int (__cdecl *)(void))0x00560AA0u)();

    TouchArea(*CurrentArea());
    g_preload_pending = 1;
    return result;
}

void AreaFrame(void)
{
    if (!g_preload_pending || ((int (__cdecl *)(void))0x004FEB90u)())
        return;
    g_preload_pending = 0;
    PreloadCurrentLevel();
}

static void ReleaseDynamicAreas(int free_memory)
{
    int i;

    for (i = 2; i < g_area_count; i++) {
        if (AreaLoaded(g_areas[i]))
            ((void (__cdecl *)(void *))0x0055F6C0u)(g_areas[i]);
        ResetDynamicArea(g_areas[i]);
        g_area_age[i] = 0;
    }
    if (free_memory) {
        if (*CurrentArea() && AreaIndex(*CurrentArea()) >= 2)
            *CurrentArea() = g_areas[0];
        if (*LoadingArea() && AreaIndex(*LoadingArea()) >= 2)
            *LoadingArea() = *CurrentArea();
        if (g_dynamic)
            VirtualFree(g_dynamic, 0, MEM_RELEASE);
        g_dynamic = NULL;
        g_dynamic_bytes = 0;
        g_area_data_size = 0;
        g_area_count = 2;
        g_preload_base = 0;
    }
}

int __cdecl AreaCleanup(void)
{
    int result = ((int (__cdecl *)(void))0x005605B0u)();

    if (*(const int *)0x00802C68u == -1) {
        ReleaseDynamicAreas(0);
        g_preload_level = -1;
    }
    return result;
}

static int __cdecl ResetAreas(void)
{
    int result = ((int (__cdecl *)(void))0x0055F430u)();

    ReleaseDynamicAreas(1);
    memset(g_area_age, 0, sizeof g_area_age);
    g_area_clock = 0;
    g_preload_level = -1;
    g_preload_pending = 0;
    g_hits = g_loads = 0;
    return result;
}

int AreaReady(void)
{
    return !g_preload_all ||
           (Matches(0x004930D1u, (const uint8_t[]){ 0xE8, 0x5A, 0xD5, 0x0C, 0x00 }, 5) &&
            Matches(0x004930F0u, (const uint8_t[]){ 0xE8, 0xAB, 0xD9, 0x0C, 0x00 }, 5) &&
            Matches(0x00493C06u, (const uint8_t[]){ 0xE8, 0xA5, 0xC9, 0x0C, 0x00 }, 5) &&
            Matches(0x00492B56u, (const uint8_t[]){ 0xE8, 0xD5, 0xC8, 0x0C, 0x00 }, 5) &&
            Matches(0x00560A1Au, (const uint8_t[]){ 0x68, 0x30, 0x06, 0x56, 0x00 }, 5) &&
            Matches(0x0055F500u, (const uint8_t[]){ 0xB8, 0x58, 0xD8, 0x93, 0x00 }, 5));
}

void AreaInstall(void)
{
    int ok;

    g_areas[0] = (uint8_t *)0x0093D858u;
    g_areas[1] = (uint8_t *)0x00942A04u;
    if (!g_preload_all)
        return;
    ok = PatchCall(0x004930D1u, AreaLoad);
    ok &= PatchPtr(0x00560A1Bu, AreaLoad);
    ok &= PatchCall(0x004930F0u, AreaActivate);
    ok &= PatchCall(0x00493C06u, AreaCleanup);
    ok &= PatchCall(0x00492B56u, ResetAreas);
    ok &= PatchJmp(0x0055F500u, OtherAreaId, 5);
    Log(ok ? "area preload: dynamic pool enabled" : "area preload patch FAILED");
}
