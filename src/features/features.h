/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"
#include "support/patch.h"

extern const Feature k_logo_skip_feature;
void StartupFrame(const Area *area);

/* Start brings the running cutscene, and the ones that follow it, to its end. */
void CutsceneSkipFrame(const Area *area);

extern const Feature k_extras_feature;

/* Turns the extras of the last session on again when a save game starts. */
void ExtrasFrame(const Area *area);

void HoverAttackFrame(void);

extern const Feature k_jawa_sound_feature;

extern const Feature k_character_sounds_feature;
extern const Feature k_indiana_voice_feature;

/* Yoda's hover seat and the battle droids' blaster sound. */
extern const Feature k_cut_content_feature;

extern const Feature k_high_jump_feature;

extern const Feature k_dark_cave_feature;
extern const Feature k_echo_feature;

extern const Feature k_speed_blur_feature;
