/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/character.h"
#include "probes/probes.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Jump ===== */

#define JUMP_PAUSE 0.3f          /* a mover that keeps pushing the speed up must not be corrected every frame */
#define SHORT_FRAME 0.0158f      /* longer frames: the game's own jump is right */

/* The height the game's jump reaches at 60 fps. */
static double JumpHeightAt60(double speed, double gravity)
{
    double height = 0.0;

    for (; speed > 0.0; speed -= gravity / 60.0)
        height += speed / 60.0;
    return height;
}

static double GravityOf(const Character *character)
{
    const CharacterData *data = character->type->data;

    return data ? -(double)data->gravity : 0.0;
}

static int JumpStarted(float speed, float previous_speed)
{
    return speed >= 1.0f && previous_speed <= 0.5f && speed - previous_speed >= 1.0f;
}

/* Lifts the player by a whole 60 fps frame at once, so that the platform lets go, and picks the speed that still
 * ends at the 60 fps height. */
static int CorrectJump(Character *player, float frame_time)
{
    double gravity = GravityOf(player);
    double stock_speed = player->velocity[1];
    double step = frame_time;
    double height_left;
    double speed;
    double lift;

    if (!(gravity > 1.0 && gravity < 100.0))
        return 0;
    height_left = JumpHeightAt60(stock_speed, gravity) - stock_speed / 60.0;
    speed = gravity * (step / 2.0 + sqrt(step * step / 4.0 + 2.0 * height_left / gravity));
    lift = stock_speed / 60.0 - speed * step;
    if (!(speed > stock_speed * 0.9 && speed < stock_speed * 1.1 && lift >= 0.0))
        return 0;
    player->velocity[1] = (float)speed;
    player->position[1] += (float)lift;
    return 1;
}

void FixJumps(float frame_time)
{
    static float previous_speed[MAX_PLAYERS];
    static float pause[MAX_PLAYERS];
    int i;

    for (i = 0; i < MAX_PLAYERS; i++) {
        Character *player = game_players[i];

        pause[i] -= frame_time;
        if (!player)
            continue;
        if (JumpStarted(player->velocity[1], previous_speed[i]) && pause[i] <= 0.0f && frame_time < SHORT_FRAME &&
            CorrectJump(player, frame_time)) {
            pause[i] = JUMP_PAUSE;
            g_jump_fixes++;
        }
        previous_speed[i] = player->velocity[1];
    }
}

/* ===== Pushes ===== */

/* Speed the game adds on every call while two things touch. */
#define ADDR_KNOCKBACK        0x0058E7D0 /* fld [esp+1Ch]; fld st(0) */
#define ADDR_OBJECT_PUSH      0x0042CC1E /* fld [esp+0Ch]; fld st(0) */
#define ADDR_SABER_PUSH_1     0x004A039A /* fld [ecx+18h]; add esp, 8 */
#define ADDR_SABER_PUSH_1_END 0x004A03A0
#define ADDR_SABER_PUSH_2     0x004A03B0 /* fld [edx+18h]; fmul [esp+20h] */
#define ADDR_SABER_PUSH_2_END 0x004A03B7
#define ADDR_LOAD_ARC_KICK    0x004EB408
#define ADDR_ARC_KICK         0x008002D0

static float g_arc_kick = 0.2f;

void ScalePushes(void)
{
    g_arc_kick = (float)(0.2000000029802322 * g_step_scale);
}

ASM_STUB(LoadKnockback,
    "flds 0x20(%esp)\n"
    "fmuls _g_step_scale\n"
    "fld %st(0)\n"
    "ret\n"
);

ASM_STUB(LoadObjectPush,
    "flds 0x10(%esp)\n"
    "fmuls _g_step_scale\n"
    "fld %st(0)\n"
    "ret\n"
);

ASM_STUB(LoadSaberPush1,
    "flds 0x18(%ecx)\n"
    "fmuls _g_step_scale\n"
    "addl $8, %esp\n"
    RETURN_TO(ADDR_SABER_PUSH_1_END)
);

ASM_STUB(LoadSaberPush2,
    "flds 0x18(%edx)\n"
    "fmuls _g_step_scale\n"
    "fmuls 0x20(%esp)\n"
    RETURN_TO(ADDR_SABER_PUSH_2_END)
);

static const PatchEntry k_pushes_patches[] = {
    { SITE(ADDR_KNOCKBACK), HOLDS(0xD9, 0x44, 0x24, 0x1C, 0xD9, 0xC0), CALL_OVER(LoadKnockback, 6) },
    { SITE(ADDR_OBJECT_PUSH), HOLDS(0xD9, 0x44, 0x24, 0x0C, 0xD9, 0xC0), CALL_OVER(LoadObjectPush, 6) },
    { SITE(ADDR_SABER_PUSH_1), HOLDS(0xD9, 0x41, 0x18, 0x83, 0xC4, 0x08), JUMP_OVER(LoadSaberPush1, 6) },
    { SITE(ADDR_SABER_PUSH_2), HOLDS(0xD9, 0x42, 0x18, 0xD8, 0x4C, 0x24, 0x20), JUMP_OVER(LoadSaberPush2, 7) },
    { SITE(ADDR_LOAD_ARC_KICK), READS(0xD9, 0x05, ADDR_ARC_KICK), READ_FROM(&g_arc_kick) },
};

const Feature k_pushes_feature = {
    .name = "knockback, object, saber and lightning pushes",
    .setting = &g_settings.fix_gameplay,
    PATCHES(k_pushes_patches),
};

/* ===== Damping ===== */

/* fmul qword: values the game multiplies by a constant on every call. */
#define ADDR_THREE_QUARTERS     0x00751AC0
#define ADDR_HALF               0x007516D8
#define ADDR_DAMP_STEP_UP       0x0068F5C5
#define ADDR_DAMP_SPEED_BOOST_1 0x004AB754
#define ADDR_DAMP_SPEED_BOOST_2 0x004AB5E1

#define ADDR_WALL_PUSH_STEP 0x0059BE31

/* fld1; fstp [esi+0D78h] */
#define ADDR_BOOST_RESET     0x004AEE14
#define ADDR_BOOST_RESET_END 0x004AEE1C
#define BOOST_RESET_SIZE     8

#define WALL_PUSH_STEP (2.0 / 30.0) /* per call at 60 fps */

static double g_three_quarters = 0.75;
static double g_half = 0.5;
static double g_wall_push_step = WALL_PUSH_STEP;
__attribute__((used)) static float g_boost_loss = 4.0f;

void ScaleDamping(float frame_time)
{
    g_three_quarters = pow(0.75, g_step_scale);
    g_half = pow(0.5, g_step_scale);
    g_wall_push_step = 4.0 * frame_time < WALL_PUSH_STEP ? 4.0 * frame_time : WALL_PUSH_STEP;
    g_boost_loss = 240.0f * frame_time;
}

/* The speed boost falls towards 1 where the game sets it to 1. Compared as an integer: below 1.0 sorts below. */
ASM_STUB(LoseSpeedBoost,
    "flds 0xd78(%esi)\n"
    "fsubs _g_boost_loss\n"
    "fstps 0xd78(%esi)\n"
    "cmpl $0x3f800000, 0xd78(%esi)\n"
    "jge 1f\n"
    "movl $0x3f800000, 0xd78(%esi)\n"
    "1:\n"
    RETURN_TO(ADDR_BOOST_RESET_END)
);

/* fstp st(0); fld qword [g_wall_push_step] */
static uint8_t g_wall_push_code[16];

static int MakeWallPushCode(void)
{
    uint32_t step = (uint32_t)(uintptr_t)&g_wall_push_step;

    memset(g_wall_push_code, 0x90, sizeof g_wall_push_code);
    g_wall_push_code[0] = 0xDD;
    g_wall_push_code[1] = 0xD8;
    g_wall_push_code[2] = 0xDD;
    g_wall_push_code[3] = 0x05;
    memcpy(g_wall_push_code + 4, &step, sizeof step);
    return 1;
}

static const PatchEntry k_damping_patches[] = {
    { SITE(ADDR_DAMP_STEP_UP), READS(0xDC, 0x0D, ADDR_THREE_QUARTERS), READ_FROM(&g_three_quarters) },
    { SITE(ADDR_DAMP_SPEED_BOOST_1), READS(0xDC, 0x0D, ADDR_HALF), READ_FROM(&g_half) },
    { SITE(ADDR_DAMP_SPEED_BOOST_2), READS(0xDC, 0x0D, ADDR_HALF), READ_FROM(&g_half) },
    { SITE(ADDR_WALL_PUSH_STEP), HOLDS(0xD9, 0xC0, 0xD9, 0xE8, 0xDE, 0xF1, 0xDC, 0x35, 0xC8, 0x31, 0x75, 0x00, 0xDC,
            0xC0, 0xDE, 0xC9),
      DATA(g_wall_push_code, sizeof g_wall_push_code) },
    { SITE(ADDR_BOOST_RESET), HOLDS(0xD9, 0xE8, 0xD9, 0x9E, 0x78, 0x0D, 0x00, 0x00),
      JUMP_OVER(LoseSpeedBoost, BOOST_RESET_SIZE), .setting = &g_settings.fix_gameplay },
};

const Feature k_damping_feature = {
    .name = "hero damping, wall push and speed boost",
    PATCHES(k_damping_patches),
    .prepare = MakeWallPushCode,
};

/* ===== Collision ===== */

#define ADDR_LOAD_CLOSE_DISTANCE   0x0068FAFE
#define ADDR_CLOSE_DISTANCE        0x007597A4
#define ADDR_LOAD_CLOSE_DISTANCE_2 0x0068FB10
#define ADDR_CLOSE_DISTANCE_2      0x0076E818

#define ADDR_REBUILD_VELOCITY_CALL 0x004178D6
#define ADDR_SCALE_VECTOR          0x005B3830
#define ADDR_STEP_UP_CALL          0x0068FC07
#define ADDR_STEP_UP               0x0068EE40

#define CLOSE_DISTANCE     0.005f /* a fraction of the step */
#define MAX_CLOSE_DISTANCE 0.5f

typedef struct SweepWork {
    uint8_t unknown_0[160];
    float close_distance;
} SweepWork;
CHECK_FIELD(SweepWork, close_distance, 160);

#define game_sweep_work AT(SweepWork *, 0x0292186C)

/* How far a contact pushes the hero off a surface, in world units per contact. */
enum {
    PUSH_0003, PUSH_0006, PUSH_0009, PUSH_0015, PUSH_0035, PUSH_004, PUSH_01, PUSH_001, PUSH_OFFSETS
};

static const double k_stock_push[PUSH_OFFSETS] = {
    0.0003000000142492354, 0.0006000000284984708, 0.0008999999845400453, 0.001500000013038516,
    0.0035000001080334187, 0.004000000189989805, 0.009999999776482582, 0.0010000000474974513
};

static double g_push[PUSH_OFFSETS] = {
    0.0003000000142492354, 0.0006000000284984708, 0.0008999999845400453, 0.001500000013038516,
    0.0035000001080334187, 0.004000000189989805, 0.009999999776482582, 0.0010000000474974513
};

static float g_close_distance = CLOSE_DISTANCE;
static float g_close_distance_2 = 0.000005f;

void ScaleCollision(void)
{
    int i;

    g_close_distance = g_step_scale < 0.01f ? MAX_CLOSE_DISTANCE : CLOSE_DISTANCE / g_step_scale;
    if (g_close_distance > MAX_CLOSE_DISTANCE)
        g_close_distance = MAX_CLOSE_DISTANCE;
    for (i = 0; i < PUSH_OFFSETS; i++)
        g_push[i] = k_stock_push[i] * g_step_scale;
}

#define WALK_EASING 0.19f /* fitted to 60 fps jumps; the game eases by 1/6 of the gap per 1/60 s */

/* The game's velocity = resolved movement / step loses the push into a wall every frame. On a short step a part of
 * the old velocity stays, so the push settles at its 60 fps value. */
static float *__cdecl RebuildVelocity(float *velocity, const float *movement, float per_second)
{
    float before[3];
    float share;
    int i;

    memcpy(before, velocity, sizeof before);
    for (i = 0; i < 3; i++)
        velocity[i] = movement[i] * per_second;
    share = per_second > 0.0f ? GAME_HZ / per_second : 1.0f;
    if (!g_settings.fix_contact || share >= 1.0f)
        return velocity;
    share = share * (1.0f - WALK_EASING) / (1.0f - WALK_EASING * share);
    for (i = 0; i < 3; i++)
        velocity[i] = share * velocity[i] + (1.0f - share) * before[i];
    return velocity;
}

/* This probe moves by a fixed length, not by a step: it needs the 60 fps tolerances. */
static int __cdecl ProbeStepUp(int argument, float *position)
{
    SweepWork *work = game_sweep_work;
    float close_distance = work->close_distance;
    double push[PUSH_OFFSETS];
    int result;

    memcpy(push, g_push, sizeof push);
    memcpy(g_push, k_stock_push, sizeof g_push);
    work->close_distance = CLOSE_DISTANCE;
    result = CDECL_FN(int, ADDR_STEP_UP, int, float *)(argument, position);
    work->close_distance = close_distance;
    memcpy(g_push, push, sizeof g_push);
    return result;
}

/* fadd, fmul, fld or fsubr qword [variable]. */
static const PatchEntry k_collision_patches[] = {
    { SITE(ADDR_LOAD_CLOSE_DISTANCE), READS(0xD9, 0x05, ADDR_CLOSE_DISTANCE), READ_FROM(&g_close_distance) },
    { SITE(ADDR_LOAD_CLOSE_DISTANCE_2), READS(0xD9, 0x05, ADDR_CLOSE_DISTANCE_2), READ_FROM(&g_close_distance_2) },
    { SITE(0x00677FD6), READS(0xDC, 0x05, 0x0076E190), READ_FROM(&g_push[PUSH_0003]) },
    { SITE(0x00678036), READS(0xDC, 0x05, 0x0076E190), READ_FROM(&g_push[PUSH_0003]) },
    { SITE(0x00678096), READS(0xDC, 0x05, 0x0076E190), READ_FROM(&g_push[PUSH_0003]) },
    { SITE(0x00678A5C), READS(0xDC, 0x0D, 0x0076E190), READ_FROM(&g_push[PUSH_0003]) },
    { SITE(0x00678967), READS(0xDD, 0x05, 0x0076E1A8), READ_FROM(&g_push[PUSH_0006]) },
    { SITE(0x00678998), READS(0xDD, 0x05, 0x0076E1A0), READ_FROM(&g_push[PUSH_0009]) },
    { SITE(0x006787C2), READS(0xDD, 0x05, 0x0076E1B8), READ_FROM(&g_push[PUSH_0015]) },
    { SITE(0x00678BE8), READS(0xDD, 0x05, 0x0076E198), READ_FROM(&g_push[PUSH_0035]) },
    { SITE(0x00678CA0), READS(0xDC, 0x2D, 0x0076E198), READ_FROM(&g_push[PUSH_0035]) },
    { SITE(0x00679037), READS(0xDC, 0x0D, 0x0076E1C8), READ_FROM(&g_push[PUSH_004]) },
    { SITE(0x00678CC1), READS(0xDD, 0x05, 0x007531A8), READ_FROM(&g_push[PUSH_01]) },
    { SITE(0x0068FE03), READS(0xDD, 0x05, 0x00753180), READ_FROM(&g_push[PUSH_001]) },
    { SITE(0x00679675), READS(0xDD, 0x05, 0x007531A8), READ_FROM(&g_push[PUSH_01]) },
    { SITE(0x0068CA90), READS(0xDD, 0x05, 0x007531A8), READ_FROM(&g_push[PUSH_01]) },
    { SITE(ADDR_STEP_UP_CALL), CALLS(ADDR_STEP_UP), CALL_TO(ProbeStepUp), .setting = &g_settings.fix_gameplay },
    { SITE(ADDR_REBUILD_VELOCITY_CALL), CALLS(ADDR_SCALE_VECTOR), CALL_TO(RebuildVelocity) },
};

const Feature k_collision_feature = {
    .name = "collision tolerances and contact velocity",
    PATCHES(k_collision_patches),
};
