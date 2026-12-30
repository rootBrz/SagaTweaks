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

int PushesReady(void)
{
    return SITE_HOLDS(ADDR_KNOCKBACK, 0xD9, 0x44, 0x24, 0x1C, 0xD9, 0xC0) &&
           SITE_HOLDS(ADDR_OBJECT_PUSH, 0xD9, 0x44, 0x24, 0x0C, 0xD9, 0xC0) &&
           SITE_HOLDS(ADDR_SABER_PUSH_1, 0xD9, 0x41, 0x18, 0x83, 0xC4, 0x08) &&
           SITE_HOLDS(ADDR_SABER_PUSH_2, 0xD9, 0x42, 0x18, 0xD8, 0x4C, 0x24, 0x20) &&
           ReadsVariable(ADDR_LOAD_ARC_KICK, 0xD9, 0x05, ADDR_ARC_KICK);
}

void PushesInstall(void)
{
    PatchGroup group = { .name = "knockback, object, saber and lightning pushes" };

    if (!g_settings.fix_gameplay)
        return;
    PatchCallPadded(&group, ADDR_KNOCKBACK, LoadKnockback, 6);
    PatchCallPadded(&group, ADDR_OBJECT_PUSH, LoadObjectPush, 6);
    PatchJump(&group, ADDR_SABER_PUSH_1, LoadSaberPush1, 6);
    PatchJump(&group, ADDR_SABER_PUSH_2, LoadSaberPush2, 7);
    PatchVariable(&group, ADDR_LOAD_ARC_KICK, &g_arc_kick);
    FinishPatches(&group);
}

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
static void PatchWallPushStep(PatchGroup *group)
{
    uint8_t code[16];
    uint32_t step = (uint32_t)(uintptr_t)&g_wall_push_step;

    memset(code, 0x90, sizeof code);
    code[0] = 0xDD;
    code[1] = 0xD8;
    code[2] = 0xDD;
    code[3] = 0x05;
    memcpy(code + 4, &step, sizeof step);
    PatchBytes(group, ADDR_WALL_PUSH_STEP, code, sizeof code);
}

int DampingReady(void)
{
    return ReadsVariable(ADDR_DAMP_STEP_UP, 0xDC, 0x0D, ADDR_THREE_QUARTERS) &&
           ReadsVariable(ADDR_DAMP_SPEED_BOOST_1, 0xDC, 0x0D, ADDR_HALF) &&
           ReadsVariable(ADDR_DAMP_SPEED_BOOST_2, 0xDC, 0x0D, ADDR_HALF) &&
           SITE_HOLDS(ADDR_WALL_PUSH_STEP, 0xD9, 0xC0, 0xD9, 0xE8, 0xDE, 0xF1, 0xDC, 0x35, 0xC8, 0x31, 0x75, 0x00,
                      0xDC, 0xC0, 0xDE, 0xC9) &&
           SITE_HOLDS(ADDR_BOOST_RESET, 0xD9, 0xE8, 0xD9, 0x9E, 0x78, 0x0D, 0x00, 0x00);
}

void DampingInstall(void)
{
    PatchGroup group = { .name = "hero damping, wall push and speed boost" };

    PatchVariable(&group, ADDR_DAMP_STEP_UP, &g_three_quarters);
    PatchVariable(&group, ADDR_DAMP_SPEED_BOOST_1, &g_half);
    PatchVariable(&group, ADDR_DAMP_SPEED_BOOST_2, &g_half);
    PatchWallPushStep(&group);
    if (g_settings.fix_gameplay)
        PatchJump(&group, ADDR_BOOST_RESET, LoseSpeedBoost, BOOST_RESET_SIZE);
    FinishPatches(&group);
}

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

typedef struct PushLoad {
    uintptr_t site;
    uintptr_t variable;
    int push;
} PushLoad;

static const PushLoad k_push_loads[] = {
    { 0x00677FD6, 0x0076E190, PUSH_0003 },
    { 0x00678036, 0x0076E190, PUSH_0003 },
    { 0x00678096, 0x0076E190, PUSH_0003 },
    { 0x00678A5C, 0x0076E190, PUSH_0003 },
    { 0x00678967, 0x0076E1A8, PUSH_0006 },
    { 0x00678998, 0x0076E1A0, PUSH_0009 },
    { 0x006787C2, 0x0076E1B8, PUSH_0015 },
    { 0x00678BE8, 0x0076E198, PUSH_0035 },
    { 0x00678CA0, 0x0076E198, PUSH_0035 },
    { 0x00679037, 0x0076E1C8, PUSH_004 },
    { 0x00678CC1, 0x007531A8, PUSH_01 },
    { 0x0068FE03, 0x00753180, PUSH_001 },
    { 0x00679675, 0x007531A8, PUSH_01 },
    { 0x0068CA90, 0x007531A8, PUSH_01 },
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
static int IsPushLoad(const PushLoad *load)
{
    const uint8_t *code = (const uint8_t *)load->site;
    int reads_double = (code[0] == 0xDC || code[0] == 0xDD) && (code[1] & 0xC7) == 0x05;

    return ReadsVariable(load->site, reads_double ? code[0] : 0xDC, reads_double ? code[1] : 0x05, load->variable);
}

int CollisionReady(void)
{
    int i;

    for (i = 0; i < COUNT(k_push_loads); i++)
        if (!IsPushLoad(&k_push_loads[i]))
            return 0;
    return ReadsVariable(ADDR_LOAD_CLOSE_DISTANCE, 0xD9, 0x05, ADDR_CLOSE_DISTANCE) &&
           ReadsVariable(ADDR_LOAD_CLOSE_DISTANCE_2, 0xD9, 0x05, ADDR_CLOSE_DISTANCE_2) &&
           IsCallTo(ADDR_REBUILD_VELOCITY_CALL, ADDR_SCALE_VECTOR) && IsCallTo(ADDR_STEP_UP_CALL, ADDR_STEP_UP);
}

void CollisionInstall(void)
{
    PatchGroup group = { .name = "collision tolerances and contact velocity" };
    int i;

    PatchVariable(&group, ADDR_LOAD_CLOSE_DISTANCE, &g_close_distance);
    PatchVariable(&group, ADDR_LOAD_CLOSE_DISTANCE_2, &g_close_distance_2);
    for (i = 0; i < COUNT(k_push_loads); i++)
        PatchVariable(&group, k_push_loads[i].site, &g_push[k_push_loads[i].push]);
    if (g_settings.fix_gameplay)
        PatchCall(&group, ADDR_STEP_UP_CALL, ProbeStepUp);
    PatchCall(&group, ADDR_REBUILD_VELOCITY_CALL, RebuildVelocity);
    FinishPatches(&group);
}
