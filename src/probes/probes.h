/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"
#include "game/character.h"
#include "game/device.h"
#include "support/common.h"

/* Profile=1: how long the game's slow paths take, once per second. */
typedef enum ProfileSlot {
    PROFILE_GAME_UPDATE,
    PROFILE_LIMITER,
    PROFILE_LOCK_RENDER,
    PROFILE_LOCK_TEXTURE,
    PROFILE_LOCK_OTHER,
    PROFILE_TEXTURE,
    PROFILE_SHADER,
    PROFILE_FILE,
    PROFILE_WAV,
    PROFILE_PRESENT,
    PROFILE_COMPILE,
    PROFILE_CREATE_VS,
    PROFILE_CREATE_PS,
    PROFILE_TEXTURE_API,
    PROFILE_SLOTS
} ProfileSlot;

/* Until this is called the functions below do nothing. */
void ProfileInit(void);

/* 0 = not measuring. */
LONGLONG ProfileStart(void);
DWORD MicrosecondsSince(LONGLONG start);
void ProfileStop(ProfileSlot slot, LONGLONG start);

void ProfileFrame(void);

int ProfileHooksReady(void);

/* Takes over calls that shaders/ and areas/ patch as well: install it after them. */
void ProfileHooksInstall(void);

extern int g_jump_fixes;
extern LONGLONG g_present_ticks; /* time spent in Present, performance counter units */

void LogFps(void);

void PollLiveIni(void);

void ProbeInputState(void);

void ProbeHero(float frame_time);

void ProbeLever(float frame_time);

void ProbeButtons(const Area *area, float frame_time);

void ProbeHatch(const Character *character, const float *from, float start_height, const float *path_point,
                float frame_time);

void ProbeEffects(void);

void ProbeCamera(void);

void AnimationProbeInstall(void);

void SweepProbeInstall(void);

/* Keeps the time since player 1's last jump, which the probe's lines show. */
void TimeJump(float frame_time);

void DrawProbeHook(void **device_vtable);
void DrawProbeFrame(void);

void ConstantProbeHook(void **device_vtable);
void ConstantProbeFrame(void);

void RememberTexture(IDirect3DTexture9 *texture, DWORD usage);
void TextureDumpFrame(int in_level);
