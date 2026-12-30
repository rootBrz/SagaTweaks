/* SPDX-License-Identifier: GPL-3.0-only */
#include "areas/areas.h"

#include "support/log.h"
#include "support/patch.h"

#define STOCK_SETS 8
#define MOVED_SETS 64 /* the game keeps a set's number in a signed byte */

typedef struct GrassRecord {
    uint8_t unknown_0[4];
    int plant_count; /* 0 = free */
    uint8_t unknown_8[72];
} GrassRecord;
CHECK_FIELD(GrassRecord, plant_count, 4);
CHECK_SIZE(GrassRecord, 80);

typedef struct PlacedPlant {
    uint8_t unknown_0[32];
} PlacedPlant;

#define game_grass_enabled     AT(const int, 0x00947BBC)
#define game_plants_registered AT(int, 0x029629D8)
#define game_records_used      AT(int, 0x029629E0)
#define game_record_count      AT(int, 0x02962A08)
#define game_chain_count       AT(int, 0x02962A0C)
#define game_chain_length      AT(const int, 0x02962A10)
#define game_records           AT(GrassRecord *, 0x02962A14)
#define game_chains            AT(PlacedPlant *, 0x02962A18)
#define game_chain_used        AT(int *, 0x02962A1C)
#define game_chains_used       AT(int, 0x02962A20)

#define ADDR_RESET        0x0065EE90
#define ADDR_DEACTIVATE   0x00689E70
#define ADDR_PLACE_AGAIN  0x00689F70
#define ADDR_FREE_SET_CMP 0x00690F9C /* cmp eax, 8 */

/* The game's per-set arrays. */
enum { USED, MODELS, ACTIVE, TERRAIN, INSTANCES, HEIGHTS_KNOWN, PLACED, ARRAYS };

static const uintptr_t k_stock_arrays[ARRAYS] = {
    [USED] = 0x02920ACC,      [MODELS] = 0x02961F54,        [ACTIVE] = 0x029211A8, [TERRAIN] = 0x02921844,
    [INSTANCES] = 0x0292FCE8, [HEIGHTS_KNOWN] = 0x0292FD10, [PLACED] = 0x0292FC0C,
};

typedef struct ArrayUse {
    uintptr_t operand;
    int array;
} ArrayUse;

static const ArrayUse k_array_uses[] = {
    { 0x0065E0FB, USED },          { 0x0065E107, MODELS },        { 0x0065E113, INSTANCES },
    { 0x0065E121, ACTIVE },        { 0x00689C91, USED },          { 0x00689C9E, MODELS },
    { 0x00689CAB, ACTIVE },        { 0x00689CB8, PLACED },        { 0x00689CC5, TERRAIN },
    { 0x00689CD7, HEIGHTS_KNOWN }, { 0x00689CE8, HEIGHTS_KNOWN }, { 0x00689CFF, PLACED },
    { 0x00689D66, MODELS },        { 0x00689E4F, ACTIVE },        { 0x00689F4E, USED },
    { 0x00689F54, MODELS },        { 0x00689F5A, INSTANCES },     { 0x00689F60, HEIGHTS_KNOWN },
    { 0x00689F66, PLACED },        { 0x0068B783, USED },          { 0x0068B799, MODELS },
    { 0x0068B7A6, USED },          { 0x0068B7AD, TERRAIN },       { 0x0068B7B4, INSTANCES },
    { 0x00690F93, USED },          { 0x00690FF7, INSTANCES },     { 0x00691425, HEIGHTS_KNOWN },
    { 0x0069146C, HEIGHTS_KNOWN }, { 0x00691527, MODELS },        { 0x00691534, HEIGHTS_KNOWN },
    { 0x00691540, USED },          { 0x00691546, TERRAIN },
};

static int g_sets[ARRAYS][MOVED_SETS];
static int g_set_count = STOCK_SETS;

/* Places a set's plants the first time, and registers them for drawing. */
static void GameActivateSet(int set) { CDECL_FN(int, 0x00689C80, int)(set); }
static void GameResetGrass(void) { CDECL_FN(int, ADDR_RESET, void)(); }

static void UnregisterPlants(void)
{
    game_plants_registered = 0;
    CDECL_FN(int, 0x00545E10, void)();
    CDECL_FN(int, 0x00545540, void)();
}

int GrassSets(void)
{
    return g_set_count;
}

/* --- Replacements for the game functions that are written for 8 sets --- */

static int __cdecl ResetGrass(void)
{
    int i;

    for (i = 0; i < game_record_count; i++)
        game_records[i].plant_count = 0;
    for (i = 0; i < MOVED_SETS; i++) {
        g_sets[USED][i] = 0;
        g_sets[MODELS][i] = 0;
        g_sets[ACTIVE][i] = 0;
    }
    game_records_used = 0;
    for (i = 0; i < game_chain_count; i++)
        game_chain_used[i] = 0;
    game_chains_used = 0;
    return 0;
}

static int __cdecl DeactivateSet(int argument)
{
    int set = (int8_t)argument;
    int i;

    if (set < 0 || !g_sets[ACTIVE][set])
        return 0;
    g_sets[ACTIVE][set] = 0;
    UnregisterPlants();
    for (i = 0; i < MOVED_SETS; i++) {
        if (!g_sets[ACTIVE][i])
            continue;
        g_sets[ACTIVE][i] = 0;
        GameActivateSet(i);
    }
    return 0;
}

/* The game's version activates every loaded set, which would draw the plants of preloaded areas. */
static int __cdecl PlaceSetsAgain(void)
{
    int was_active[MOVED_SETS];
    int i;

    memcpy(was_active, g_sets[ACTIVE], sizeof was_active);
    memset(g_sets[ACTIVE], 0, sizeof g_sets[ACTIVE]);
    UnregisterPlants();
    for (i = 0; i < MOVED_SETS; i++) {
        if (!g_sets[USED][i])
            continue;
        g_sets[PLACED][i] = 0;
        g_sets[HEIGHTS_KNOWN][i] = 0;
        if (was_active[i])
            GameActivateSet(i);
    }
    return 0;
}

/* --- Moving to more sets --- */

static int GrassCodeIsStock(void)
{
    int i;

    for (i = 0; i < COUNT(k_array_uses); i++)
        if (!SiteHolds(k_array_uses[i].operand, &k_stock_arrays[k_array_uses[i].array], sizeof(uintptr_t)))
            return 0;
    return SITE_HOLDS(ADDR_RESET, 0x33, 0xC0, 0x33, 0xC9, 0x39) &&
           SITE_HOLDS(ADDR_DEACTIVATE, 0x0F, 0xBE, 0x44, 0x24, 0x04) &&
           SITE_HOLDS(ADDR_PLACE_AGAIN, 0x56, 0x57, 0x33, 0xFF, 0x89) &&
           SITE_HOLDS(ADDR_FREE_SET_CMP, 0x83, 0xF8, STOCK_SETS);
}

static int MoveSets(void)
{
    static const uint8_t compare_moved_sets[] = { 0x83, 0xF8, MOVED_SETS };
    PatchGroup group = { .name = "grass sets" };
    int i;

    if (!GrassCodeIsStock()) {
        LogChangedSite(group.name);
        return 0;
    }
    for (i = 0; i < ARRAYS; i++)
        memcpy(g_sets[i], (const void *)k_stock_arrays[i], STOCK_SETS * sizeof(int));
    for (i = 0; i < COUNT(k_array_uses); i++)
        PatchValue(&group, k_array_uses[i].operand, (uint32_t)(uintptr_t)g_sets[k_array_uses[i].array]);
    PatchJump(&group, ADDR_RESET, ResetGrass, 5);
    PatchJump(&group, ADDR_DEACTIVATE, DeactivateSet, 5);
    PatchJump(&group, ADDR_PLACE_AGAIN, PlaceSetsAgain, 5);
    PatchBytes(&group, ADDR_FREE_SET_CMP, compare_moved_sets, sizeof compare_moved_sets);
    return FinishPatches(&group);
}

/* Every set gets what the game has for all of them: when the pools run out, plants float. */
static int GrowPools(int sets)
{
    int records = game_record_count * sets;
    int chains = game_chain_count * sets;
    size_t record_bytes = (size_t)records * sizeof(GrassRecord);
    size_t chain_bytes = (size_t)chains * game_chain_length * sizeof(PlacedPlant);
    uint8_t *memory = VirtualAlloc(NULL, record_bytes + chain_bytes + (size_t)chains * sizeof(int),
                                   MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

    if (!memory)
        return 0;
    game_record_count = records;
    game_chain_count = chains;
    game_records = (GrassRecord *)memory;
    game_chains = (PlacedPlant *)(memory + record_bytes);
    game_chain_used = (int *)(memory + record_bytes + chain_bytes);
    return 1;
}

static int AnyStockSetUsed(void)
{
    const int *used = (const int *)k_stock_arrays[USED];
    int i;

    for (i = 0; i < STOCK_SETS; i++)
        if (used[i])
            return 1;
    return 0;
}

void GrassPrepare(void)
{
    static int done;

    if (done || !game_grass_enabled || !game_records)
        return;
    if (AnyStockSetUsed()) /* its plants are in the stock pools: try again at the next load */
        return;
    done = 1;
    if (MoveSets())
        g_set_count = MOVED_SETS;
    else
        Log("grass: set arrays not moved, %d sets kept\n", STOCK_SETS);
    if (!GrowPools(g_set_count)) {
        Log("grass: pool allocation FAILED, stock pools kept\n");
        return;
    }
    if (g_set_count == MOVED_SETS)
        ResetGrass();
    else
        GameResetGrass();
    Log("grass: %d sets, %d records, %d chains\n", g_set_count, game_record_count, game_chain_count);
}
