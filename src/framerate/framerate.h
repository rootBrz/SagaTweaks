/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"
#include "support/patch.h"

#define GAME_HZ 60.0f /* the rate every per-frame constant of the game was tuned at */
#define GAME_FRAME (1.0f / 60.0f)

extern int g_ticks;        /* 60 Hz ticks in this logic frame: 0 on most frames at a high rate */
extern float g_step_scale; /* the frame's share of a 60 Hz frame, at most 1 */

/* Adds a frame to the accumulator and takes the whole ticks out of it. */
int TakeTicks(float *accumulator, float frame_time);

void MeasureStep(float frame_time);

extern const Feature k_clocks_feature;

/* Runs the game's own frame, or skips it when LogicHz asks for fewer updates. */
void RunLogicFrame(Area *area, int *out);

extern const Feature k_limiter_feature;
void ApplyMaxFps(void);
void PaceFrame(void);

extern const Feature k_refresh_rate_feature;
void RefreshRateFrame(void);

void FixJumps(float frame_time);

extern const Feature k_pushes_feature;
void ScalePushes(void);

extern const Feature k_damping_feature;
void ScaleDamping(float frame_time);

extern const Feature k_collision_feature;
void ScaleCollision(void);

extern const Feature k_smoothing_feature;

/* Rounds up or down at random so that the fraction is kept on average. */
int RoundKeepingMean(double value);

extern const Feature k_rounding_feature;
void ScaleRotations(void);

extern const Feature k_foliage_feature;

extern const Feature k_particles_feature;
void ScaleParticles(void);

extern const Feature k_trails_feature;

extern const Feature k_counters_feature;
void ScaleCounters(void);

extern const Feature k_hatch_crawl_feature;

extern const Feature k_rolls_feature;
