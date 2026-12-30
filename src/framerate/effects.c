/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/area.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Foliage ===== */

#define ADDR_CHAINS_CALL  0x004922B7
#define ADDR_CHAINS       0x00544420
#define ADDR_STRANDS_CALL 0x004922CD
#define ADDR_STRANDS      0x00546380
#define ADDR_SWAY_CALL    0x004922D7
#define ADDR_SWAY         0x00545A80
#define ADDR_WOBBLE_CALL  0x0049233B
#define ADDR_WOBBLE       0x0066CC60

/* add game_wind_phase, 1 */
#define ADDR_WIND_ADD     0x0060B551
#define ADDR_WIND_ADD_END 0x0060B558
#define WIND_ADD_SIZE     7

#define game_wind_phase AT(int, 0x0097390C)

static int __cdecl StepChains(int argument)
{
    int result = 0;
    int i;

    for (i = 0; i < g_ticks; i++)
        result = CDECL_FN(int, ADDR_CHAINS, int)(argument);
    return result;
}

static int __cdecl StepStrands(int argument)
{
    int result = 0;
    int i;

    for (i = 0; i < g_ticks; i++)
        result = CDECL_FN(int, ADDR_STRANDS, int)(argument);
    return result;
}

static void __cdecl StepSway(int argument)
{
    int i;

    for (i = 0; i < g_ticks; i++)
        CDECL_FN(void, ADDR_SWAY, int)(argument);
}

static void __cdecl StepWobble(void)
{
    int i;

    for (i = 0; i < g_ticks; i++)
        CDECL_FN(void, ADDR_WOBBLE, void)();
}

/* Counts for itself: the renderer also runs on frames without game logic. */
void __cdecl AdvanceWind(void)
{
    static float seconds;
    int ticks;

    if (!g_settings.fix_counters) {
        game_wind_phase++;
        return;
    }
    seconds += game_frame_time;
    ticks = (int)(seconds * GAME_HZ + 0.05f);
    seconds -= (float)ticks / GAME_HZ;
    if (ticks > 0)
        game_wind_phase += ticks;
}

ASM_STUB(AdvanceWindStub,
    "pushfl\n"
    "pushal\n"
    "call _AdvanceWind\n"
    "popal\n"
    "popfl\n"
    RETURN_TO(ADDR_WIND_ADD_END)
);

int FoliageReady(void)
{
    return IsCallTo(ADDR_CHAINS_CALL, ADDR_CHAINS) && IsCallTo(ADDR_STRANDS_CALL, ADDR_STRANDS) &&
           IsCallTo(ADDR_SWAY_CALL, ADDR_SWAY) && IsCallTo(ADDR_WOBBLE_CALL, ADDR_WOBBLE) &&
           SITE_HOLDS(ADDR_WIND_ADD, 0x83, 0x05, 0x0C, 0x39, 0x97, 0x00, 0x01);
}

void FoliageInstall(void)
{
    PatchGroup group = { .name = "foliage, chains and wind at 60 Hz" };

    PatchCall(&group, ADDR_CHAINS_CALL, StepChains);
    PatchCall(&group, ADDR_STRANDS_CALL, StepStrands);
    PatchCall(&group, ADDR_SWAY_CALL, StepSway);
    PatchCall(&group, ADDR_WOBBLE_CALL, StepWobble);
    PatchJump(&group, ADDR_WIND_ADD, AdvanceWindStub, WIND_ADD_SIZE);
    FinishPatches(&group);
}

/* ===== Particles ===== */

#define ADDR_EMIT_WINDOW 0x008108E4 /* particles per emitter call = 30 * count * window */
#define game_emit_window AT(float, ADDR_EMIT_WINDOW)

/* 0 stays 0: nothing is emitted while time stands still. */
static float AtLeastOneFrame(float seconds)
{
    return seconds > 0.0f && seconds < GAME_FRAME ? GAME_FRAME : seconds;
}

/* --- Rolls: how many events a rate gives in one frame. Only the ones whose count goes to an emitter. --- */

#define ADDR_ROLL_PER_SECOND 0x0062C350
static const uintptr_t k_roll_per_second_calls[] = {
    0x004A0455, 0x004B231D, 0x004B24E0, 0x004A93AD, 0x004AA172, 0x0042F882, 0x0046AE96, 0x0049A75B, 0x004A8ABB,
    0x004AEC28, 0x004B2E75, 0x004B52F5, 0x004B563E, 0x004DBA9E, 0x00562A26, 0x00562A5A, 0x0056E776, 0x0062CF9C,
};

#define ADDR_ROLL_PER_FRAME 0x0062C300
static const uintptr_t k_roll_per_frame_calls[] = { 0x004A9FE7, 0x0044BDC0, 0x004A5A3C, 0x0062CFB5 };

static unsigned __cdecl RollPerSecond(float rate, float frame_time)
{
    return CDECL_FN(unsigned, ADDR_ROLL_PER_SECOND, float, float)(rate, AtLeastOneFrame(frame_time));
}

static unsigned __cdecl RollPerFrame(float rate, float frame_time)
{
    return CDECL_FN(unsigned, ADDR_ROLL_PER_FRAME, float, float)(rate, AtLeastOneFrame(frame_time));
}

/* --- Bursts: emitter calls made once per event instead of once per frame. --- */

#define ADDR_EMIT 0x00684C90
static const uintptr_t k_emit_burst_calls[] = { 0x005A9A39, 0x00436B7E, 0x004D3A68, 0x00556AF8, 0x00556B30 };

#define ADDR_EMIT_MOVING            0x0062C760
#define ADDR_EMIT_MOVING_BURST_CALL 0x0046C48C

static void __cdecl EmitBurst(int emitter, int position, int count, int argument_4, int argument_5)
{
    float window = game_emit_window;

    game_emit_window = AtLeastOneFrame(window);
    CDECL_FN(void, ADDR_EMIT, int, int, int, int, int)(emitter, position, count, argument_4, argument_5);
    game_emit_window = window;
}

static int __cdecl EmitMovingBurst(int table, int id, int position, int count, float *velocity)
{
    float window = game_emit_window;
    int result;

    game_emit_window = AtLeastOneFrame(window);
    result = CDECL_FN(int, ADDR_EMIT_MOVING, int, int, int, int, float *)(table, id, position, count, velocity);
    game_emit_window = window;
    return result;
}

/* --- Effects of animations: each record is a burst or emits on every frame. --- */

#define ADDR_ANIMATION_EFFECTS      0x0062C7E0
#define ADDR_ANIMATION_EFFECTS_CALL 0x0063042D
#define ADDR_HAS_RATE               0x0062CF74 /* fldz; fcomp [edx+10h] */

#define EVERY_FRAME 0xC /* flags: always, or during a time range */

typedef struct AnimationEffect {
    uint8_t unknown_0[16];
    float rate;
    uint32_t flags;
} AnimationEffect;
CHECK_FIELD(AnimationEffect, rate, 16);
CHECK_FIELD(AnimationEffect, flags, 20);

__attribute__((used)) static float g_frame_window;
__attribute__((used)) static uintptr_t g_animation_effects_return;

void __cdecl ChooseEmitWindow(const AnimationEffect *effect)
{
    int is_burst = !(effect->rate > 0.0f) && !(effect->flags & EVERY_FRAME);

    game_emit_window = is_burst ? AtLeastOneFrame(g_frame_window) : g_frame_window;
}

ASM_STUB(HasRateStub,
    SAVE_REGISTERS
    "pushl %edx\n"
    "call _ChooseEmitWindow\n"
    "addl $4, %esp\n"
    RESTORE_REGISTERS
    "fldz\n"
    "fcomps 0x10(%edx)\n"
    "ret\n"
);

ASM_STUB(AnimationEffectsStub,
    "movl " ASM_VALUE(ADDR_EMIT_WINDOW) ", %eax\n"
    "movl %eax, _g_frame_window\n"
    "popl _g_animation_effects_return\n"
    "movl $" ASM_VALUE(ADDR_ANIMATION_EFFECTS) ", %eax\n"
    "call *%eax\n"
    "movl _g_frame_window, %ecx\n"
    "movl %ecx, " ASM_VALUE(ADDR_EMIT_WINDOW) "\n"
    "pushl _g_animation_effects_return\n"
    "ret\n"
);

/* --- An emitter with lifetimes in calls and a fixed path step. --- */

#define ADDR_EMITTER_DELAY    0x00410A7B /* add [ebx+10Ch], -1 */
#define ADDR_EMITTER_LIFE     0x00410A82 /* add eax, -1; cmp [ebx+10Ch], esi */
#define ADDR_EMITTER_LIFE_END 0x00410A8B
#define ADDR_LOAD_PATH_STEP   0x00410ED5
#define ADDR_PATH_STEP        0x007F15DC
#define game_path_step AT(const float, ADDR_PATH_STEP)

static float g_path_step;

void ScaleParticles(void)
{
    g_path_step = game_path_step * g_step_scale;
}

ASM_STUB(CountEmitterDelay,
    "cmpl $0, _g_ticks\n"
    "jle 1f\n"
    "decl 0x10c(%ebx)\n"
    "1:\n"
    RETURN_TO(ADDR_EMITTER_LIFE)
);

ASM_STUB(CountEmitterLife,
    "cmpl $0, _g_ticks\n"
    "jle 1f\n"
    "decl %eax\n"
    "1: cmpl %esi, 0x10c(%ebx)\n"
    RETURN_TO(ADDR_EMITTER_LIFE_END)
);

int ParticlesReady(void)
{
    return AreCallsTo(k_roll_per_second_calls, COUNT(k_roll_per_second_calls), ADDR_ROLL_PER_SECOND) &&
           AreCallsTo(k_roll_per_frame_calls, COUNT(k_roll_per_frame_calls), ADDR_ROLL_PER_FRAME) &&
           AreCallsTo(k_emit_burst_calls, COUNT(k_emit_burst_calls), ADDR_EMIT) &&
           IsCallTo(ADDR_EMIT_MOVING_BURST_CALL, ADDR_EMIT_MOVING) &&
           IsCallTo(ADDR_ANIMATION_EFFECTS_CALL, ADDR_ANIMATION_EFFECTS) &&
           SITE_HOLDS(ADDR_HAS_RATE, 0xD9, 0xEE, 0xD8, 0x5A, 0x10) &&
           SITE_HOLDS(ADDR_EMITTER_DELAY, 0x83, 0x83, 0x0C, 0x01, 0x00, 0x00, 0xFF) &&
           SITE_HOLDS(ADDR_EMITTER_LIFE, 0x83, 0xC0, 0xFF, 0x39, 0xB3, 0x0C, 0x01, 0x00, 0x00) &&
           ReadsVariable(ADDR_LOAD_PATH_STEP, 0xD9, 0x05, ADDR_PATH_STEP);
}

void ParticlesInstall(void)
{
    PatchGroup group = { .name = "particle rates and bursts" };

    if (!g_settings.fix_gameplay)
        return;
    PatchCalls(&group, k_roll_per_second_calls, COUNT(k_roll_per_second_calls), RollPerSecond);
    PatchCalls(&group, k_roll_per_frame_calls, COUNT(k_roll_per_frame_calls), RollPerFrame);
    PatchCalls(&group, k_emit_burst_calls, COUNT(k_emit_burst_calls), EmitBurst);
    PatchCall(&group, ADDR_EMIT_MOVING_BURST_CALL, EmitMovingBurst);
    PatchCall(&group, ADDR_ANIMATION_EFFECTS_CALL, AnimationEffectsStub);
    PatchCall(&group, ADDR_HAS_RATE, HasRateStub);
    PatchJump(&group, ADDR_EMITTER_DELAY, CountEmitterDelay, 7);
    PatchJump(&group, ADDR_EMITTER_LIFE, CountEmitterLife, 9);
    g_path_step = game_path_step; /* never 0 before the first logic frame */
    PatchVariable(&group, ADDR_LOAD_PATH_STEP, &g_path_step);
    FinishPatches(&group);
}

/* ===== Trails ===== */

#define ADDR_ADD_SEGMENT 0x005A3730
static const uintptr_t k_add_segment_calls[] = { 0x0049FC89, 0x0049FD53, 0x004B1E8C };

/* A lightsaber streak. */
typedef struct Trail {
    uint8_t unknown_0[16];
    int in_use;
    uint8_t unknown_20[4];
    int color;
} Trail;
CHECK_FIELD(Trail, in_use, 16);
CHECK_FIELD(Trail, color, 24);

/* Segments come from a pool of 128 that a segment per frame drains at high rates. */
static void __cdecl AddSegmentOnTick(int points, float life, int color, Trail **trail, char flag, int entity)
{
    if (g_settings.fix_gameplay && g_ticks < 1 && *trail) {
        (*trail)->in_use = 1;
        (*trail)->color = color;
        return;
    }
    CDECL_FN(void, ADDR_ADD_SEGMENT, int, float, int, Trail **, char, int)(points, life, color, trail, flag, entity);
}

int TrailsReady(void)
{
    return AreCallsTo(k_add_segment_calls, COUNT(k_add_segment_calls), ADDR_ADD_SEGMENT);
}

void TrailsInstall(void)
{
    PatchGroup group = { .name = "trail segments at 60 Hz" };

    if (!g_settings.fix_gameplay)
        return;
    PatchCalls(&group, k_add_segment_calls, COUNT(k_add_segment_calls), AddSegmentOnTick);
    FinishPatches(&group);
}
