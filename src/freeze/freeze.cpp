/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#include "freeze/freeze.h"

#include "freeze/direct_input.h"
#include "freeze/enum_cache.h"
#include "settings.h"

int FreezeInstall(void)
{
    return !g_settings.fix_device_freezes || installDirectInputHook();
}

int FreezeTakeRescan(void)
{
    return g_rescanNeeded.exchange(false);
}
