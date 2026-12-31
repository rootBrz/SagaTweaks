/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"

int StartupReady(void);
void StartupInstall(void);
void StartupFrame(const Area *area);

/* Start brings the running cutscene, and the ones that follow it, to its end. */
void CutsceneSkipFrame(const Area *area);

int ExtrasReady(void);
void ExtrasInstall(void);

/* Turns the extras of the last session on again when a save game starts. */
void ExtrasFrame(const Area *area);

void HoverAttackFrame(void);

int JawaSoundReady(void);
void JawaSoundInstall(void);

int VaderBreathingReady(void);
void VaderBreathingInstall(void);

int HighJumpReady(void);
void HighJumpInstall(void);

int SpeedBlurReady(void);
void SpeedBlurInstall(void);
