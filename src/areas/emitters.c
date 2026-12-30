/* SPDX-License-Identifier: GPL-3.0-only */
#include "areas/areas.h"

#include "support/log.h"
#include "support/patch.h"

#define STOCK_EMITTERS 128
#define MOVED_EMITTERS 512 /* 8 sets, and no area has more than 62. Loops of the game go in steps of up to 8 */

typedef struct Emitter {
    char name[16];
    uint8_t unknown_16[360];
} Emitter;
CHECK_SIZE(Emitter, 376);

#define ADDR_CODE           0x00401000
#define CODE_SIZE           0x0034F6DE
#define ADDR_STOCK_EMITTERS 0x02913A58
#define ADDR_STOCK_END      (ADDR_STOCK_EMITTERS + STOCK_EMITTERS * sizeof(Emitter))
#define REFERENCES          126 /* operands that hold the address of a field of the first emitter */

#define game_selected_emitter AT(uintptr_t, 0x02920970) /* a leftover of the effect editor */

/* Operands that hold the address of a field behind the last emitter: where loops end. */
static const uintptr_t k_ends[] = {
    0x00571968, 0x00644621, 0x0064528E, 0x0064547D, 0x006454ED, 0x006456CD, 0x00647D26, 0x00648144, 0x00649343,
    0x0064A54C, 0x0064AAF1, 0x0064B002, 0x0064B076, 0x0064B0A7, 0x0064B6AA, 0x0064C1E1, 0x0064C72F, 0x0064C83C,
};
static const uintptr_t k_counts[] = {
    0x006445EC, 0x0064526A, 0x006453C9, 0x006454C9, 0x00645619, 0x0064B66A, 0x0064C431, 0x0064DA87,
};
static const uintptr_t k_sizes[] = { 0x0064A4FE, 0x0064C7F0 };

static Emitter g_emitters[MOVED_EMITTERS];
static int g_limit = STOCK_EMITTERS;

int EmitterLimit(void)
{
    return g_limit;
}

static int FindReferences(uintptr_t *sites)
{
    int count = 0;
    uintptr_t site;

    for (site = ADDR_CODE; site < ADDR_CODE + CODE_SIZE - sizeof(uintptr_t); site++) {
        if (AT(const uintptr_t, site) - ADDR_STOCK_EMITTERS >= sizeof(Emitter))
            continue;
        if (count == REFERENCES)
            return REFERENCES + 1;
        sites[count++] = site;
    }
    return count;
}

static int AllHold(const uintptr_t *sites, int count, uint32_t value)
{
    int i;

    for (i = 0; i < count; i++)
        if (!SiteHolds(sites[i], &value, sizeof value))
            return 0;
    return 1;
}

static int EndsAreStock(void)
{
    int i;

    for (i = 0; i < COUNT(k_ends); i++)
        if (AT(const uintptr_t, k_ends[i]) - ADDR_STOCK_END >= sizeof(Emitter))
            return 0;
    return 1;
}

static void PatchAll(PatchGroup *group, const uintptr_t *sites, int count, uint32_t value)
{
    int i;

    for (i = 0; i < count; i++)
        PatchValue(group, sites[i], value);
}

static void MoveEmitters(const uintptr_t *references)
{
    PatchGroup group = { .name = "emitters" };
    uint32_t moved_by = (uint32_t)((uintptr_t)g_emitters - ADDR_STOCK_EMITTERS);
    uint32_t end_moved_by = moved_by + sizeof g_emitters - STOCK_EMITTERS * sizeof(Emitter);
    int i;

    memcpy(g_emitters, (const void *)ADDR_STOCK_EMITTERS, STOCK_EMITTERS * sizeof(Emitter));
    if (game_selected_emitter)
        game_selected_emitter += moved_by;
    for (i = 0; i < REFERENCES; i++)
        PatchValue(&group, references[i], AT(const uint32_t, references[i]) + moved_by);
    for (i = 0; i < COUNT(k_ends); i++)
        PatchValue(&group, k_ends[i], AT(const uint32_t, k_ends[i]) + end_moved_by);
    PatchAll(&group, k_counts, COUNT(k_counts), MOVED_EMITTERS);
    PatchAll(&group, k_sizes, COUNT(k_sizes), sizeof g_emitters);
    if (FinishPatches(&group))
        g_limit = MOVED_EMITTERS;
}

/* The slots behind the stock ones are free: no name, and no effects. */
static void ClearNewEmitters(void)
{
    int i;

    for (i = STOCK_EMITTERS; i < MOVED_EMITTERS; i++)
        memset(g_emitters[i].unknown_16 + 128, 0xFF, 24); /* what the game's reset (0x64A4B0) does */
}

void EmittersPrepare(void)
{
    static int done;
    uintptr_t references[REFERENCES];

    if (done)
        return;
    done = 1;
    if (FindReferences(references) != REFERENCES || !EndsAreStock() ||
        !AllHold(k_counts, COUNT(k_counts), STOCK_EMITTERS) ||
        !AllHold(k_sizes, COUNT(k_sizes), STOCK_EMITTERS * sizeof(Emitter))) {
        Log("emitters: the game's code is not stock, %d kept\n", STOCK_EMITTERS);
        return;
    }
    ClearNewEmitters();
    MoveEmitters(references);
}
