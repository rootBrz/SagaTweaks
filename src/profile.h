/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "common.h"

extern int g_profile;

enum {
    PROFILE_GAME_UPDATE,
    PROFILE_LIMITER,
    PROFILE_LOCK_RENDER,
    PROFILE_LOCK_TEXTURE,
    PROFILE_LOCK_OTHER,
    PROFILE_TEXTURE,
    PROFILE_SHADER,
    PROFILE_FILE,
    PROFILE_WAV,
    PROFILE_PROMPTS,
    PROFILE_PRESENT,
    PROFILE_D3DX,
    PROFILE_VS_CREATE,
    PROFILE_PS_CREATE,
    PROFILE_TEXTURE_API,
    PROFILE_COUNT
};

int ProfileReady(void);
void ProfileInstall(void);
void ProfileFrame(void);
LONGLONG ProfileStart(int slot);
void ProfileStop(int slot, LONGLONG start);
