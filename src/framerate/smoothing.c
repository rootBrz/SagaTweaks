/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/area.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Smoothing ===== */

#define ADDR_APPROACH            0x0054FB40
#define APPROACH_HEAD            6
#define ADDR_APPROACH_ANGLE      0x00550070
#define APPROACH_ANGLE_HEAD      7

/* How much of the gap a frame closes: the same per second as 60 fps steps of rate / 60. */
static float ShareOfGap(float rate, float frame_time)
{
    float share_at_60 = rate / GAME_HZ;

    if (share_at_60 >= 1.0f)
        return 1.0f;
    return 1.0f - powf(1.0f - share_at_60, frame_time * GAME_HZ);
}

static double __cdecl Approach(float current, float target, float rate)
{
    float frame_time = game_frame_time;
    float share = frame_time * rate;

    if (frame_time < GAME_FRAME && rate > 0.0f)
        share = ShareOfGap(rate, frame_time);
    if (share > 1.0f)
        share = 1.0f;
    return (float)((target - current) * share + current);
}

#define HALF_TURN 0x8000
#define FULL_TURN 0x10000

static short __cdecl ApproachAngle(unsigned from, unsigned to, float rate)
{
    float frame_time = game_frame_time;
    float share = frame_time * rate;
    int start = (int)(from & 0xFFFF);
    int angle_delta = (int)(to & 0xFFFF) - start;

    if (g_settings.fix_gameplay && rate > 0.0f && frame_time < GAME_FRAME)
        share = ShareOfGap(rate, frame_time);
    if (share > 1.0f)
        share = 1.0f;
    if (angle_delta > HALF_TURN)
        angle_delta -= FULL_TURN;
    else if (angle_delta < -HALF_TURN)
        angle_delta += FULL_TURN;
    return (short)(start + RoundKeepingMean((double)angle_delta * (double)share));
}

int SmoothingReady(void)
{
    return SITE_HOLDS(ADDR_APPROACH, 0xD9, 0x05, 0x18, 0x50, 0x92, 0x00) &&
           SITE_HOLDS(ADDR_APPROACH_ANGLE, 0x51, 0xD9, 0x05, 0x18, 0x50, 0x92, 0x00);
}

void SmoothingInstall(void)
{
    PatchGroup group = { .name = "smoothing steps" };

    if (g_settings.fix_gameplay)
        PatchJump(&group, ADDR_APPROACH, Approach, APPROACH_HEAD);
    PatchJump(&group, ADDR_APPROACH_ANGLE, ApproachAngle, APPROACH_ANGLE_HEAD);
    FinishPatches(&group);
}

/* ===== Rounding ===== */

#define ADDR_TRUNCATE      0x006E6B90 /* double in st(0) to int */
#define ADDR_HEADING_CALL  0x00550121

/* Calls whose argument is a rate times the frame time. */
static const uintptr_t k_rate_calls[] = {
    0x0040CDA9, 0x0041044A, 0x00410CE7, 0x00410D08, 0x00416105, 0x00425925, 0x00425936,
    0x00432B7E, 0x00432BFA, 0x00432C5A, 0x004334B3, 0x00437607, 0x0043761C, 0x00469614,
    0x00469658, 0x00469771, 0x00478276, 0x00478299, 0x004782BC, 0x004782DF, 0x0049A883,
    0x004BB32C, 0x004D9671, 0x004E6CD9, 0x004E73FE, 0x004E7419, 0x00554E40, 0x005A3AEF,
};

/* Rotations by -16 and +16 angle units on every call, and their truncation. */
#define ADDR_LOAD_ROTATE_BACK    0x00620911
#define ADDR_ROTATE_BACK         0x0076AEC0
#define ADDR_LOAD_ROTATE_FORWARD 0x00620D11
#define ADDR_ROTATE_FORWARD      0x00758FB8
static const uintptr_t k_rotation_calls[] = { 0x00620929, 0x00620D1E };

static double g_rotate_back = -16.0;
static double g_rotate_forward = 16.0;

void ScaleRotations(void)
{
    g_rotate_back = -16.0 * g_step_scale;
    g_rotate_forward = 16.0 * g_step_scale;
}

static uint32_t NextRandom(void)
{
    static uint32_t state = 0x9E3779B9;

    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

int RoundKeepingMean(double value)
{
    int whole = (int)value;
    double fraction = value - (double)whole;
    double chance = fabs(fraction) * 16777216.0;
    uint32_t roll = NextRandom() & 0xFFFFFF;

    if (fraction == 0.0 || (double)roll >= chance)
        return whole;
    return fraction < 0.0 ? whole - 1 : whole + 1;
}

int __cdecl TruncateHeading(double value)
{
    return RoundKeepingMean(value);
}

/* What the game cut to 0 at 60 fps stays 0. */
int __cdecl TruncateRate(double value)
{
    double frame_time = game_frame_time;
    double value_at_60;

    if (frame_time <= 0.0)
        return (int)value;
    value_at_60 = value * (1.0 / 60.0) / frame_time;
    if (value_at_60 < 1.0 && value_at_60 > -1.0)
        return (int)value;
    return RoundKeepingMean(value);
}

#define TRUNCATE_STUB(name, function) \
    ASM_STUB(name, \
        "pushl %ecx\n" \
        "pushl %edx\n" \
        "subl $8, %esp\n" \
        "fstpl (%esp)\n" \
        "call _" #function "\n" \
        "addl $8, %esp\n" \
        "popl %edx\n" \
        "popl %ecx\n" \
        "ret\n")

TRUNCATE_STUB(TruncateHeadingStub, TruncateHeading);
TRUNCATE_STUB(TruncateRateStub, TruncateRate);

int RoundingReady(void)
{
    return IsCallTo(ADDR_HEADING_CALL, ADDR_TRUNCATE) &&
           AreCallsTo(k_rate_calls, COUNT(k_rate_calls), ADDR_TRUNCATE) &&
           AreCallsTo(k_rotation_calls, COUNT(k_rotation_calls), ADDR_TRUNCATE) &&
           ReadsVariable(ADDR_LOAD_ROTATE_BACK, 0xDD, 0x05, ADDR_ROTATE_BACK) &&
           ReadsVariable(ADDR_LOAD_ROTATE_FORWARD, 0xDD, 0x05, ADDR_ROTATE_FORWARD);
}

void RoundingInstall(void)
{
    PatchGroup group = { .name = "rounding of small steps" };

    PatchCall(&group, ADDR_HEADING_CALL, TruncateHeadingStub);
    if (g_settings.fix_gameplay) {
        PatchCalls(&group, k_rate_calls, COUNT(k_rate_calls), TruncateRateStub);
        PatchCalls(&group, k_rotation_calls, COUNT(k_rotation_calls), TruncateRateStub);
        PatchVariable(&group, ADDR_LOAD_ROTATE_BACK, &g_rotate_back);
        PatchVariable(&group, ADDR_LOAD_ROTATE_FORWARD, &g_rotate_forward);
    }
    FinishPatches(&group);
}
