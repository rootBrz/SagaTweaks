/* SPDX-License-Identifier: GPL-3.0-only */
#include "areas/areas.h"

#include "settings.h"
#include "support/log.h"

#define STOCK_AREAS 2
#define AREA_DATA_OFFSET 0x6000
#define PAGE 4096

/* The particle tables have 8 sets, two of them global. */
#define MAX_LOADED 6

/* Tables that all loaded areas share. The game made them for two areas and drops what does not fit. An area gets loaded
 * in advance only if the most that any area of the game puts in a table still fits (docs/PATCHES.md). */
#define game_effects_used     AT(const int, 0x02962A24)
#define game_effect_count     AT(const int, 0x02962098)
#define MOST_EFFECTS          64
#define game_placed_effects   AT(const int, 0x02962A2C)
#define PLACED_EFFECTS        512
#define MOST_PLACED_EFFECTS   128
#define game_emitters         AT(const int, 0x02920A94)
#define MOST_EMITTERS         64
#define game_placed_emitters  AT(const int, 0x02920A98)
#define PLACED_EMITTERS       40
#define MOST_PLACED_EMITTERS  24
#define game_bridges          AT(const int, 0x02962974)
#define BRIDGES               64
#define MOST_BRIDGES          16

static Area *g_areas[MAX_LOADED];
static unsigned g_last_used[MAX_LOADED];
static unsigned g_use_count;
static int g_area_count = STOCK_AREAS;
static uint8_t *g_pool;
static size_t g_area_capacity;

static int IndexOf(const Area *area)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i] == area)
            return i;
    return -1;
}

static int IsPooled(const Area *area)
{
    return area && IndexOf(area) >= STOCK_AREAS;
}

void PoolInit(void)
{
    g_areas[0] = (Area *)ADDR_STOCK_AREA_1;
    g_areas[1] = (Area *)ADDR_STOCK_AREA_2;
}

void TouchArea(const Area *area)
{
    int index = IndexOf(area);

    if (index >= 0)
        g_last_used[index] = ++g_use_count;
}

void TouchAreaId(int id)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i]->loaded && g_areas[i]->id == id)
            TouchArea(g_areas[i]);
}

unsigned MarkAreaUse(void)
{
    return g_use_count;
}

int IsAreaLoaded(int id)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i]->loaded && g_areas[i]->id == id)
            return 1;
    return 0;
}

int TablesHaveRoom(void)
{
    if (game_effects_used + MOST_EFFECTS > game_effect_count)
        return 0;
    if (game_placed_effects + MOST_PLACED_EFFECTS > PLACED_EFFECTS)
        return 0;
    if (game_emitters + MOST_EMITTERS > EmitterLimit())
        return 0;
    return game_placed_emitters + MOST_PLACED_EMITTERS <= PLACED_EMITTERS && game_bridges + MOST_BRIDGES <= BRIDGES;
}

static void ClearArea(Area *area)
{
    uintptr_t memory = (uintptr_t)area + AREA_DATA_OFFSET;

    memset(area, 0, sizeof *area);
    area->memory_start = memory;
    area->memory_used = memory;
    area->memory_end = memory + g_area_capacity;
}

/* Replaces the game's version, which knows two areas: the one the player goes to, else any other. */
int __cdecl OtherAreaId(const Area *current)
{
    int any = -1;
    int i;

    for (i = 0; i < g_area_count; i++) {
        if (g_areas[i] == current || !g_areas[i]->loaded)
            continue;
        if (g_areas[i]->id == game_target_area_id)
            return g_areas[i]->id;
        if (any == -1)
            any = g_areas[i]->id;
    }
    return any;
}

static Area *FindLoaded(const Area *current, int id)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i] != current && g_areas[i]->loaded && g_areas[i]->id == id)
            return g_areas[i];
    return NULL;
}

static Area *FindEmpty(const Area *current)
{
    int i;

    for (i = 0; i < g_area_count; i++)
        if (g_areas[i] != current && !g_areas[i]->loaded)
            return g_areas[i];
    return NULL;
}

static Area *FindOldest(const Area *current)
{
    Area *oldest = NULL;
    unsigned oldest_use = 0xFFFFFFFF;
    int i;

    for (i = 0; i < g_area_count; i++) {
        if (g_areas[i] == current || g_last_used[i] >= oldest_use)
            continue;
        oldest = g_areas[i];
        oldest_use = g_last_used[i];
    }
    return oldest;
}

static void ReleaseArea(Area *area)
{
    if (area->id == game_pending_area_id) /* else a door would take the area as loaded */
        game_pending_area_id = -1;
    GameAreaRead(area, -1);
}

int ReleaseOldArea(const Area *current, unsigned mark)
{
    Area *oldest = NULL;
    unsigned oldest_use = mark;
    int i;

    for (i = 0; i < g_area_count; i++) {
        if (g_areas[i] == current || !g_areas[i]->loaded || g_last_used[i] > oldest_use)
            continue;
        oldest = g_areas[i];
        oldest_use = g_last_used[i];
    }
    if (!oldest)
        return 0;
    ReleaseArea(oldest);
    return 1;
}

static Area *AreaToLoadInto(const Area *current, int id)
{
    Area *area;

    if (!current)
        return g_areas[0];
    area = FindLoaded(current, id);
    if (!area)
        area = FindEmpty(current);
    if (!area)
        area = FindOldest(current);
    return area ? area : g_areas[0];
}

/* Levels like PodSprint_Status load over the current area. */
static int LoadsInPlace(void)
{
    return game_current_area && game_loading_area == game_current_area && game_level_index != -1 &&
           (game_level_records[game_level_index].flags & LEVEL_LOADS_IN_PLACE);
}

static void LogLoad(const Area *area, int id, int reused)
{
    Log("area pool: area %d (%s) %s, slot %p, %s\n", id, game_area_infos[id].path, reused ? "reused" : "loading",
        (const void *)area, GameOnWorkerThread() ? "in the background" : "on the main thread");
}

static void LogTables(const Area *area, int id)
{
    Log("area pool: area %d %s, %u KB of %u, effects %d/%d and %d/%d, emitters %d/%d and %d/%d, bridges %d/%d\n", id,
        area->loaded ? "loaded" : "stopped", (unsigned)(area->memory_used - area->memory_start) / 1024,
        (unsigned)(area->memory_end - area->memory_start) / 1024, game_effects_used, game_effect_count,
        game_placed_effects, PLACED_EFFECTS, game_emitters, EmitterLimit(), game_placed_emitters, PLACED_EMITTERS,
        game_bridges, BRIDGES);
}

static int LoadInto(Area *area, int id)
{
    int reused = area->loaded && area->id == id;
    int result;

    game_pending_area_id = -1; /* the slot may hold that area until now */
    game_loading_area = area;
    LogLoad(area, id, reused);
    result = GameAreaRead(area, id);
    if (result) {
        game_area_being_loaded = id;
        result = GameAreaSetUp(area);
        LogTables(area, id);
    }
    TouchArea(area);
    if (area->loaded)
        game_pending_area_id = id;
    game_area_being_loaded = -1;
    return result;
}

int __cdecl LoadArea(void)
{
    const Area *current = game_current_area;
    int id = game_area_to_load;

    GrassPrepare();
    GameAreaLoadPrepare();
    if (LoadsInPlace())
        return LoadInto(game_current_area, id);
    while (current && !FindLoaded(current, id) && !TablesHaveRoom())
        if (!ReleaseOldArea(current, g_use_count))
            break;
    return LoadInto(AreaToLoadInto(current, id), id);
}

/* As much memory as the game gives its own areas. */
static size_t StockCapacity(const Area *current)
{
    uintptr_t heap = game_area_heap_base + game_area_heap_offset;

    if (current && current->memory_end > current->memory_start)
        return current->memory_end - current->memory_start;
    return game_area_heap_end > heap ? game_area_heap_end - heap : 0;
}

int GrowPool(const Area *current)
{
    size_t capacity;
    size_t slot_size;
    int count;
    int i;

    if (g_pool)
        return 1;
    capacity = (StockCapacity(current) + PAGE - 1) & ~(size_t)(PAGE - 1);
    slot_size = AREA_DATA_OFFSET + capacity;
    count = capacity ? (int)((size_t)g_settings.preload_mb * 1024 * 1024 / slot_size) : 0;
    if (count > MAX_LOADED - STOCK_AREAS)
        count = MAX_LOADED - STOCK_AREAS;
    if (count > GrassSets() - STOCK_AREAS)
        count = GrassSets() - STOCK_AREAS;
    if (count < 1) {
        Log("area preload: an area does not fit in the memory budget\n");
        return 0;
    }
    g_pool = VirtualAlloc(NULL, (size_t)count * slot_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_pool) {
        Log("area preload: pool allocation FAILED\n");
        return 0;
    }
    g_area_capacity = capacity;
    for (i = 0; i < count; i++) {
        g_areas[g_area_count] = (Area *)(g_pool + (size_t)i * slot_size);
        g_last_used[g_area_count] = 0;
        ClearArea(g_areas[g_area_count]);
        g_area_count++;
    }
    Log("area preload: %d slots of %u KB\n", count, (unsigned)(slot_size / 1024));
    return 1;
}

int AreaSlots(void)
{
    return g_area_count;
}

void EmptyPool(void)
{
    int i;

    for (i = STOCK_AREAS; i < g_area_count; i++) {
        if (g_areas[i]->loaded)
            GameAreaRelease(g_areas[i]);
        ClearArea(g_areas[i]);
        g_last_used[i] = 0;
    }
}

void FreePool(void)
{
    EmptyPool();
    if (IsPooled(game_current_area))
        game_current_area = g_areas[0];
    if (IsPooled(game_loading_area))
        game_loading_area = game_current_area;
    if (g_pool)
        VirtualFree(g_pool, 0, MEM_RELEASE);
    g_pool = NULL;
    g_area_capacity = 0;
    g_area_count = STOCK_AREAS;
    memset(g_last_used, 0, sizeof g_last_used);
    g_use_count = 0;
}
