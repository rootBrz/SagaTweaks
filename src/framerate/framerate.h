/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"

#define GAME_HZ 60.0f /* the rate every per-frame constant of the game was tuned at */
#define GAME_FRAME (1.0f / 60.0f)

extern int g_ticks;        /* 60 Hz ticks in this logic frame: 0 on most frames at a high rate */
extern float g_step_scale; /* the frame's share of a 60 Hz frame, at most 1 */

/* Adds a frame to the accumulator and takes the whole ticks out of it. */
int TakeTicks(float *accumulator, float frame_time);

void MeasureStep(float frame_time);

int ClocksReady(void);
void ClocksInstall(void);

/* Runs the game's own frame, or skips it when LogicHz asks for fewer updates. */
void RunLogicFrame(Area *area, int *out);

int LimiterReady(void);
void LimiterInstall(void);
void ApplyMaxFps(void);
void PaceFrame(void);

int RefreshRateReady(void);
void RefreshRateInstall(void);
void RefreshRateFrame(void);

void FixJumps(float frame_time);

int PushesReady(void);
void PushesInstall(void);
void ScalePushes(void);

int DampingReady(void);
void DampingInstall(void);
void ScaleDamping(float frame_time);

int CollisionReady(void);
void CollisionInstall(void);
void ScaleCollision(void);

int SmoothingReady(void);
void SmoothingInstall(void);

/* Rounds up or down at random so that the fraction is kept on average. */
int RoundKeepingMean(double value);

int RoundingReady(void);
void RoundingInstall(void);
void ScaleRotations(void);

int FoliageReady(void);
void FoliageInstall(void);

int ParticlesReady(void);
void ParticlesInstall(void);
void ScaleParticles(void);

int TrailsReady(void);
void TrailsInstall(void);

int CountersReady(void);
void CountersInstall(void);
void ScaleCounters(void);

int HatchReady(void);
void HatchInstall(void);

int RollsReady(void);
void RollsInstall(void);
