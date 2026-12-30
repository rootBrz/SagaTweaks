/* SPDX-License-Identifier: GPL-3.0-only */
#include "areas/areas.h"

#include <psapi.h>

#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_LOAD_CALL        0x004930D1
#define ADDR_ACTIVATE_CALL    0x004930F0
#define ADDR_CLEANUP_CALL     0x00493C06
#define ADDR_RESET_ALL_CALL   0x00492B56
#define ADDR_PUSH_LOADER      0x00560A1A /* push offset of the load function, for the worker thread */
#define ADDR_OTHER_AREA       0x0055F500
#define OTHER_AREA_HEAD       5
#define ADDR_STOP_LOAD        0x00560A89 /* mov [game_load_aborted], 1: another area than the nearest door's loads */
#define STOP_LOAD_SIZE        10
/* Moves the plants nearest to the camera to the end of their buffer. It takes all buffers for one, and writes over the
 * areas in between. Only the order changes, so it is not needed. */
#define ADDR_REORDER_PLANTS   0x00690D40

#define NONE (-1)
#define MAX_EXITS 256
#define MAX_TRIES 3 /* a door stops a load, and it starts again later */

typedef struct Neighbors {
    int16_t ids[MAX_AREAS];
    int count;
    int next;
    int tries;
    unsigned mark; /* areas used since then are neighbors */
} Neighbors;

static Neighbors g_neighbors;
static int g_area_is_new;
static int g_queued = NONE;
static SIZE_T g_memory_before;

static SIZE_T MemoryInUse(void)
{
    PROCESS_MEMORY_COUNTERS counters;

    memset(&counters, 0, sizeof counters);
    counters.cb = sizeof counters;
    return GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters) ? counters.PagefileUsage : 0;
}

static int BudgetLeft(void)
{
    SIZE_T in_use = MemoryInUse();

    if (!in_use || !g_memory_before)
        return 1;
    return in_use <= g_memory_before || in_use - g_memory_before <= (SIZE_T)g_settings.preload_mb * 1024 * 1024;
}

static int AddArea(int16_t *ids, int count, int id)
{
    int i;

    for (i = 0; i < count; i++)
        if (ids[i] == id)
            return count;
    ids[count] = (int16_t)id;
    return count + 1;
}

/* The current area, then its neighbors in the same level: hubs link to other levels too. */
static int FindNeighbors(const Area *current, int16_t *ids)
{
    int count = AddArea(ids, 0, current->id);
    int exit;
    int side;

    for (exit = 0; exit < current->exit_count; exit++) {
        for (side = 0; side < 2; side++) {
            int id = current->exits[exit].leads_to[side];

            if (id < 0 || id >= MAX_AREAS)
                continue;
            if (game_area_infos[id].group == current->group)
                count = AddArea(ids, count, id);
        }
    }
    return count;
}

static void PlanNeighbors(void)
{
    const Area *current = game_current_area;
    int i;

    g_neighbors.count = 0;
    g_neighbors.next = 1; /* the first one is the current area */
    g_neighbors.tries = 0;
    if (!current->exits || current->exit_count <= 0 || current->exit_count > MAX_EXITS)
        return;
    if (!g_memory_before)
        g_memory_before = MemoryInUse();
    if (!GrowPool(current))
        return;
    g_neighbors.count = FindNeighbors(current, g_neighbors.ids);
    if (g_neighbors.count > AreaSlots())
        g_neighbors.count = AreaSlots();
    g_neighbors.mark = MarkAreaUse();
    TouchArea(current);
    for (i = 1; i < g_neighbors.count; i++)
        TouchAreaId(g_neighbors.ids[i]);
    Log("area preload: area %d has %d neighbors to keep loaded\n", current->id, g_neighbors.count - 1);
}

static int MakeRoom(void)
{
    while (!TablesHaveRoom() || !BudgetLeft())
        if (!ReleaseOldArea(game_current_area, g_neighbors.mark))
            return 0;
    return 1;
}

static void QueueLoad(int id)
{
    g_queued = id;
    game_load_aborted = 0;
    game_area_to_load = id;
    game_area_being_loaded = id;
    GameQueueWork(AT(const uintptr_t, ADDR_PUSH_LOADER + 1));
}

static void LoadNextNeighbor(void)
{
    while (g_neighbors.next < g_neighbors.count) {
        int id = g_neighbors.ids[g_neighbors.next];

        if (IsAreaLoaded(id) || g_neighbors.tries == MAX_TRIES) {
            g_neighbors.next++;
            g_neighbors.tries = 0;
            continue;
        }
        if (!MakeRoom()) {
            Log("area preload: no room after %d of %d neighbors (%s)\n", g_neighbors.next - 1, g_neighbors.count - 1,
                TablesHaveRoom() ? "PreloadMemoryMB" : "the game's tables");
            g_neighbors.count = 0;
            return;
        }
        g_neighbors.tries++;
        QueueLoad(id);
        return;
    }
}

/* The game's version also stops the load when the area behind the nearest door is there already. */
static void __cdecl StopLoadForDoor(void)
{
    if (!IsAreaLoaded(game_target_area_id))
        game_load_aborted = 1;
}

/* The player goes through a door: the game waits for the load that runs. */
static void StopOtherLoad(void)
{
    const AreaInfo *next = (const AreaInfo *)game_next_level;

    if (next && g_queued != NONE && game_area_being_loaded == g_queued && next != &game_area_infos[g_queued])
        game_load_aborted = 1;
}

static int LevelStreamsAreas(const Area *area)
{
    if (!InLevel(area) || !area->loaded || !game_streams_areas || game_level_index == NONE)
        return 0;
    return !(game_level_records[game_level_index].flags & LEVEL_LOADS_IN_PLACE);
}

void PreloadFrame(void)
{
    if (!g_settings.preload_areas)
        return;
    StopOtherLoad();
    if (game_next_level || game_level_request || game_area_being_loaded != NONE || GameLoadingBusy())
        return;
    EmittersPrepare();
    g_queued = NONE;
    if (!LevelStreamsAreas(game_current_area))
        return;
    if (g_area_is_new) {
        g_area_is_new = 0;
        PlanNeighbors();
    }
    LoadNextNeighbor();
}

static void ForgetNeighbors(void)
{
    g_neighbors.count = 0;
    g_area_is_new = 0;
    g_memory_before = 0;
}

int __cdecl ActivateArea(void)
{
    int result = GameAreaActivate();

    g_neighbors.count = 0;
    g_area_is_new = 1;
    return result;
}

int __cdecl CleanUpArea(void)
{
    int result = GameAreaCleanup();

    if (game_pending_area_id == NONE) {
        EmptyPool();
        ForgetNeighbors();
    }
    return result;
}

static int __cdecl ResetAllAreas(void)
{
    int result = GameAreaResetAll();

    FreePool();
    ForgetNeighbors();
    return result;
}

int PreloadReady(void)
{
    if (!g_settings.preload_areas)
        return 1;
    return IsCallTo(ADDR_LOAD_CALL, ADDR_AREA_LOAD) && IsCallTo(ADDR_ACTIVATE_CALL, ADDR_AREA_ACTIVATE) &&
           IsCallTo(ADDR_CLEANUP_CALL, ADDR_AREA_CLEANUP) && IsCallTo(ADDR_RESET_ALL_CALL, ADDR_AREA_RESET_ALL) &&
           SITE_HOLDS(ADDR_PUSH_LOADER, 0x68, 0x30, 0x06, 0x56, 0x00) &&
           SITE_HOLDS(ADDR_STOP_LOAD, 0xC7, 0x05, 0x40, 0xD8, 0x93, 0x00, 0x01, 0x00, 0x00, 0x00) &&
           SITE_HOLDS(ADDR_REORDER_PLANTS, 0x81, 0xEC, 0x00, 0x0C, 0x00, 0x00) &&
           SITE_HOLDS(ADDR_OTHER_AREA, 0xB8, 0x58, 0xD8, 0x93, 0x00);
}

void PreloadInstall(void)
{
    PatchGroup group = { .name = "area preload" };

    PoolInit();
    if (!g_settings.preload_areas)
        return;
    PatchCall(&group, ADDR_LOAD_CALL, LoadArea);
    PatchValue(&group, ADDR_PUSH_LOADER + 1, (uint32_t)(uintptr_t)LoadArea);
    PatchCall(&group, ADDR_ACTIVATE_CALL, ActivateArea);
    PatchCall(&group, ADDR_CLEANUP_CALL, CleanUpArea);
    PatchCall(&group, ADDR_RESET_ALL_CALL, ResetAllAreas);
    PatchCallPadded(&group, ADDR_STOP_LOAD, StopLoadForDoor, STOP_LOAD_SIZE);
    PatchBytes(&group, ADDR_REORDER_PLANTS, (const uint8_t[]){ 0xC3 }, 1); /* ret */
    PatchJump(&group, ADDR_OTHER_AREA, OtherAreaId, OTHER_AREA_HEAD);
    FinishPatches(&group);
}
