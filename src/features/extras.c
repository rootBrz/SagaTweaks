/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include "game/menu.h"
#include "settings.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_MENU_TOGGLE 0x00494852 /* the Extras menu calls ADDR_SET_EXTRA */

static const char *const k_keys[EXTRA_WORDS] = { "ExtrasOn1", "ExtrasOn2" };

/* Saved even while the tweak is off, so that turning it on later finds them. */
static void __cdecl ToggleExtra(int extra, int on)
{
    uint32_t bits[EXTRA_WORDS] = { 0 };
    int i;

    GameSetExtra(extra, on);
    GameReadExtras(bits);
    for (i = 0; i < EXTRA_WORDS; i++)
        SaveSetting(k_keys[i], (int)bits[i]);
}

static void RestoreExtras(void)
{
    uint32_t bits[EXTRA_WORDS] = { 0 };
    int i;

    GameReadExtras(bits);
    for (i = 0; i < EXTRA_WORDS; i++)
        bits[i] = (uint32_t)ReadSetting(k_keys[i], (int)bits[i]) & game_bought_extras[i];
    GameWriteExtras(bits);
    Log("extras restored: %08x %08x\n", (unsigned)bits[0], (unsigned)bits[1]);
}

void ExtrasFrame(const Area *area)
{
    static int restored;

    if (InTitles(area))
        restored = 0;
    if (restored || !InLevel(area))
        return;
    restored = 1;
    if (g_settings.save_extras)
        RestoreExtras();
}

int ExtrasReady(void)
{
    return IsCallTo(ADDR_MENU_TOGGLE, ADDR_SET_EXTRA);
}

void ExtrasInstall(void)
{
    PatchGroup group = { .name = "extras" };

    PatchCall(&group, ADDR_MENU_TOGGLE, ToggleExtra);
    FinishPatches(&group);
}
