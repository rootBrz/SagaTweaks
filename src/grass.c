/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Grass and hand-placed plants for preloaded areas.
 *
 * Every area's .gra (sub_55FE90 -> sub_690F60) loads into global pools and per-set arrays that game start sizes for
 * the two stock area buffers: 512 records, 32 chains of placed plants (64 each), 8 sets (one per loaded area). With
 * the area preloader:
 * - the chains ran out; sub_690F60 then keeps the record with a stale chain index and at least 4 plants, drawn at
 *   another chain's offsets: floating plants (issue #3);
 * - a ninth area with a .gra gets no set (sub_690F60 returns -1): no grass or plants there.
 * The per-set arrays move to GRASS_SETS entries (every instruction that indexes them is patched, the three functions
 * that unroll or loop over 8 are replaced) and the pools get the stock budget for every set. All of it happens on
 * the main thread, in AreaLoad, while no set is loaded.
 */
#include "all.h"

#define STOCK_SETS 8
#define GRASS_SETS 64  /* record +36 keeps the set in a signed byte, sub_689C80 takes it as char: at most 127 */

#define ADDR_GRASS_ON     0x00947BBCu  /* the game loads .gra files at all */
#define ADDR_INSTANCES    0x029629D8u  /* plants registered by the active sets */
#define ADDR_RECS_USED    0x029629E0u
#define ADDR_REC_COUNT    0x02962A08u
#define ADDR_CHAIN_COUNT  0x02962A0Cu
#define ADDR_CHAIN_LENGTH 0x02962A10u
#define ADDR_RECORDS      0x02962A14u  /* 80 bytes each, +4 = plant count (0 = free), +36 = set */
#define ADDR_CHAINS       0x02962A18u  /* chain_count * chain_length entries of 32 bytes */
#define ADDR_CHAIN_USED   0x02962A1Cu  /* int per chain */
#define ADDR_CHAINS_USED  0x02962A20u
#define RECORD_SIZE       80
#define RECORD_COUNT_OFS  4
#define CHAIN_ENTRY_SIZE  32

#define ADDR_ACTIVATE     0x00689C80u  /* sub_689C80(char set): place (first time) and register a set's plants */
#define ADDR_UNREGISTER_A 0x00545E10u
#define ADDR_UNREGISTER_B 0x00545540u
#define ADDR_RESET        0x0065EE90u  /* all sets and records free */
#define ADDR_DEACTIVATE   0x00689E70u  /* one set off, the other active sets registered again */
#define ADDR_REPLACE_ALL  0x00689F70u  /* every loaded set placed again and activated (editor, record selection) */
#define ADDR_FREE_SET_MAX 0x00690F9Eu  /* imm8 of "cmp eax, 8" in sub_690F60's free-set search */

enum { USED, LEVEL, ACTIVE, TERRAIN, INST, CACHED, PLACED, ARRAYS };

static const uintptr_t k_stock[ARRAYS] = {
    0x02920ACCu,  /* USED: set loaded */
    0x02961F54u,  /* LEVEL: the area's model data the plants come from */
    0x029211A8u,  /* ACTIVE: plants registered for drawing */
    0x02921844u,  /* TERRAIN: the area's terrain, for ground heights */
    0x0292FCE8u,  /* INST: the set's plant matrices */
    0x0292FD10u,  /* CACHED: ground heights known */
    0x0292FC0Cu,  /* PLACED: matrices built */
};

/* Every instruction outside the replaced functions that indexes a per-set array: the address of its disp32. */
static const struct { uintptr_t site; int array; } k_sites[] = {
    { 0x0065E0FBu, USED }, { 0x0065E107u, LEVEL }, { 0x0065E113u, INST }, { 0x0065E121u, ACTIVE },  /* sub_65E0E0 */
    { 0x00689C91u, USED }, { 0x00689C9Eu, LEVEL }, { 0x00689CABu, ACTIVE }, { 0x00689CB8u, PLACED },  /* sub_689C80 */
    { 0x00689CC5u, TERRAIN }, { 0x00689CD7u, CACHED }, { 0x00689CE8u, CACHED }, { 0x00689CFFu, PLACED },
    { 0x00689D66u, LEVEL }, { 0x00689E4Fu, ACTIVE },
    { 0x00689F4Eu, USED }, { 0x00689F54u, LEVEL }, { 0x00689F5Au, INST }, { 0x00689F60u, CACHED },  /* sub_689ED0 */
    { 0x00689F66u, PLACED },
    { 0x0068B783u, USED }, { 0x0068B799u, LEVEL }, { 0x0068B7A6u, USED }, { 0x0068B7ADu, TERRAIN },  /* sub_68B3B0 */
    { 0x0068B7B4u, INST },
    { 0x00690F93u, USED }, { 0x00690FF7u, INST }, { 0x00691425u, CACHED }, { 0x0069146Cu, CACHED },  /* sub_690F60 */
    { 0x00691527u, LEVEL }, { 0x00691534u, CACHED }, { 0x00691540u, USED }, { 0x00691546u, TERRAIN },
};

static const uint8_t k_reset_head[] = { 0x33, 0xC0, 0x33, 0xC9, 0x39 };
static const uint8_t k_deactivate_head[] = { 0x0F, 0xBE, 0x44, 0x24, 0x04 };
static const uint8_t k_replace_all_head[] = { 0x56, 0x57, 0x33, 0xFF, 0x89 };
static const uint8_t k_free_set_cmp[] = { 0x83, 0xF8, STOCK_SETS };

static int g_sets[ARRAYS][GRASS_SETS];
static int g_set_count = STOCK_SETS;
static int g_done;

int GrassSets(void)
{
    return g_set_count;
}

static void Unregister(void)
{
    *(int *)ADDR_INSTANCES = 0;
    ((int (__cdecl *)(void))ADDR_UNREGISTER_A)();
    ((int (__cdecl *)(void))ADDR_UNREGISTER_B)();
}

/* sub_65EE90 */
static int __cdecl GrassReset(void)
{
    uint8_t *records = *(uint8_t **)ADDR_RECORDS;
    int *chain_used = *(int **)ADDR_CHAIN_USED;
    int i;

    for (i = 0; i < *(const int *)ADDR_REC_COUNT; i++)
        *(int *)(records + (size_t)i * RECORD_SIZE + RECORD_COUNT_OFS) = 0;
    for (i = 0; i < GRASS_SETS; i++)
        g_sets[USED][i] = g_sets[LEVEL][i] = g_sets[ACTIVE][i] = 0;
    *(int *)ADDR_RECS_USED = 0;
    for (i = 0; i < *(const int *)ADDR_CHAIN_COUNT; i++)
        chain_used[i] = 0;
    *(int *)ADDR_CHAINS_USED = 0;
    return 0;
}

/* sub_689E70 */
static int __cdecl GrassDeactivate(int set)
{
    int i;

    set = (signed char)set;
    if (set < 0 || !g_sets[ACTIVE][set])
        return 0;
    g_sets[ACTIVE][set] = 0;
    Unregister();
    for (i = 0; i < GRASS_SETS; i++) {
        if (g_sets[ACTIVE][i]) {
            g_sets[ACTIVE][i] = 0;
            ((int (__cdecl *)(int))ADDR_ACTIVATE)(i);
        }
    }
    return 0;
}

/*
 * sub_689F70. The stock one activates every loaded set, which with only the two stock buffers drew at most the area
 * being streamed in. Here only the sets that were active are activated again, so preloaded areas' plants never draw
 * in the current one. The others are still marked for placing again when they are activated.
 */
static int __cdecl GrassReplaceAll(void)
{
    int was_active[GRASS_SETS], i;

    for (i = 0; i < GRASS_SETS; i++) {
        was_active[i] = g_sets[ACTIVE][i];
        g_sets[ACTIVE][i] = 0;
    }
    Unregister();
    for (i = 0; i < GRASS_SETS; i++) {
        if (!g_sets[USED][i])
            continue;
        g_sets[PLACED][i] = g_sets[CACHED][i] = 0;
        if (was_active[i])
            ((int (__cdecl *)(int))ADDR_ACTIVATE)(i);
    }
    return 0;
}

static int SitesMatch(void)
{
    size_t i;

    for (i = 0; i < sizeof k_sites / sizeof k_sites[0]; i++)
        if (!Matches(k_sites[i].site, &k_stock[k_sites[i].array], 4))
            return 0;
    return Matches(ADDR_RESET, k_reset_head, sizeof k_reset_head) &&
           Matches(ADDR_DEACTIVATE, k_deactivate_head, sizeof k_deactivate_head) &&
           Matches(ADDR_REPLACE_ALL, k_replace_all_head, sizeof k_replace_all_head) &&
           Matches(ADDR_FREE_SET_MAX - 2, k_free_set_cmp, sizeof k_free_set_cmp);
}

static int MoveSets(void)
{
    static const uint8_t count = GRASS_SETS;
    size_t i;
    int array, ok = 1;

    if (!SitesMatch())
        return 0;
    for (array = 0; array < ARRAYS; array++)
        memcpy(g_sets[array], (const void *)k_stock[array], STOCK_SETS * sizeof(int));
    for (i = 0; i < sizeof k_sites / sizeof k_sites[0]; i++)
        ok &= PatchPtr(k_sites[i].site, g_sets[k_sites[i].array]);
    ok &= PatchJmp(ADDR_RESET, GrassReset, 5);
    ok &= PatchJmp(ADDR_DEACTIVATE, GrassDeactivate, 5);
    ok &= PatchJmp(ADDR_REPLACE_ALL, GrassReplaceAll, 5);
    ok &= WritePatch(ADDR_FREE_SET_MAX, &count, 1);
    return ok;
}

/* The pools sub_65E040 lays out (records, chain entries, chain flags), each set with the whole stock budget. */
static int GrowPools(int sets)
{
    int records = *(const int *)ADDR_REC_COUNT * sets;
    int chains = *(const int *)(ADDR_CHAIN_COUNT) * sets;
    int length = *(const int *)ADDR_CHAIN_LENGTH;
    size_t chain_bytes = (size_t)chains * length * CHAIN_ENTRY_SIZE;
    uint8_t *pool = VirtualAlloc(NULL, (size_t)records * RECORD_SIZE + chain_bytes + (size_t)chains * sizeof(int),
                                 MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

    if (!pool)
        return 0;
    *(int *)ADDR_REC_COUNT = records;
    *(int *)ADDR_CHAIN_COUNT = chains;
    *(uint8_t **)ADDR_RECORDS = pool;
    *(uint8_t **)ADDR_CHAINS = pool + (size_t)records * RECORD_SIZE;
    *(uint8_t **)ADDR_CHAIN_USED = pool + (size_t)records * RECORD_SIZE + chain_bytes;
    return 1;
}

void GrassPrepare(void)
{
    int i;
    char line[128];

    if (g_done || !*(const int *)ADDR_GRASS_ON || !*(const int *)ADDR_RECORDS)
        return;
    for (i = 0; i < STOCK_SETS; i++)
        if (((const int *)k_stock[USED])[i])
            return;  /* a set's records live in the stock pools: try again at the next load */
    g_done = 1;
    if (MoveSets())
        g_set_count = GRASS_SETS;
    else
        Log("grass: set arrays not moved (unexpected code), 8 sets kept");
    if (!GrowPools(g_set_count)) {
        Log("grass: pool allocation FAILED, stock pools kept");
        return;
    }
    if (g_set_count == GRASS_SETS)
        GrassReset();
    else
        ((int (__cdecl *)(void))ADDR_RESET)();
    snprintf(line, sizeof line, "grass: %d sets, %d records, %d chains", g_set_count, *(const int *)ADDR_REC_COUNT,
             *(const int *)ADDR_CHAIN_COUNT);
    Log(line);
}
