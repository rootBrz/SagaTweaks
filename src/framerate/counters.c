/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/area.h"
#include "game/character.h"
#include "probes/probes.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Counters ===== */

/* Character byte 4231 counts down by one per call: test al, al; je zero; sub al, 1; fstp st(0) */
#define ADDR_COUNT_DOWN      0x004803B5
#define ADDR_COUNT_DOWN_END  0x004803BD
#define ADDR_COUNT_DOWN_ZERO 0x004803DB

/* Character byte 1972 moves by a fixed amount per call. */
#define ADDR_MOVE_MINUS_10 0x0054F355 /* mov ecx, -10 */
#define ADDR_MOVE_MINUS_20 0x0054F3DD /* mov ecx, -20 */
#define ADDR_MOVE_PLUS_10  0x0054F40A /* add byte [edi+7B4h], 10 */

/* fldz; fcomp [esi+40h]: has the hold time of a floor button run out? */
#define ADDR_BUTTON_RELEASE 0x00557FEC

/* The overlay timer loses this many milliseconds per call. */
#define ADDR_LOAD_OVERLAY_STEP 0x00631774
#define ADDR_OVERLAY_STEP      0x0076B1F0
#define OVERLAY_STEP           33.333335876464844

static double g_overlay_step = OVERLAY_STEP;
__attribute__((used)) static float g_button_release_time;

/* At 60 fps a button stays down two frames longer than its hold time, and levels are built on that. */
void ScaleCounters(void)
{
    g_overlay_step = OVERLAY_STEP * g_step_scale;
    g_button_release_time = (float)(-(2.0 / 60.0) * (1.0 - g_step_scale));
}

ASM_STUB(CountDown,
    "testb %al, %al\n"
    "jz 1f\n"
    "pushl %ecx\n"
    "movb _g_ticks, %cl\n"
    "cmpb %al, %cl\n"
    "jb 2f\n"
    "xorb %al, %al\n"
    "jmp 3f\n"
    "2: subb %cl, %al\n"
    "3: popl %ecx\n"
    "fstp %st(0)\n"
    RETURN_TO(ADDR_COUNT_DOWN_END)
    "1:\n"
    RETURN_TO(ADDR_COUNT_DOWN_ZERO)
);

ASM_STUB(MoveMinus10,
    "imull $-10, _g_ticks, %ecx\n"
    "ret\n"
);

ASM_STUB(MoveMinus20,
    "imull $-20, _g_ticks, %ecx\n"
    "ret\n"
);

ASM_STUB(MovePlus10,
    "pushl %eax\n"
    "imull $10, _g_ticks, %eax\n"
    "addb %al, 0x7b4(%edi)\n"
    "popl %eax\n"
    "ret\n"
);

/* Only for buttons in mode 2 (ecx), the ones with a hold time. */
ASM_STUB(CompareReleaseTime,
    "flds _g_button_release_time\n"
    "cmpl $2, %ecx\n"
    "je 1f\n"
    "fstp %st(0)\n"
    "fldz\n"
    "1: fcomps 0x40(%esi)\n"
    "ret\n"
);

int CountersReady(void)
{
    return SITE_HOLDS(ADDR_COUNT_DOWN, 0x84, 0xC0, 0x74, 0x22, 0x2C, 0x01, 0xDD, 0xD8) &&
           SITE_HOLDS(ADDR_MOVE_MINUS_10, 0xB9, 0xF6, 0xFF, 0xFF, 0xFF) &&
           SITE_HOLDS(ADDR_MOVE_MINUS_20, 0xB9, 0xEC, 0xFF, 0xFF, 0xFF) &&
           SITE_HOLDS(ADDR_MOVE_PLUS_10, 0x80, 0x87, 0xB4, 0x07, 0x00, 0x00, 0x0A) &&
           SITE_HOLDS(ADDR_BUTTON_RELEASE, 0xD9, 0xEE, 0xD8, 0x5E, 0x40) &&
           ReadsVariable(ADDR_LOAD_OVERLAY_STEP, 0xDC, 0x25, ADDR_OVERLAY_STEP);
}

void CountersInstall(void)
{
    PatchGroup group = { .name = "per-call counters and floor button timing" };

    if (!g_settings.fix_gameplay)
        return;
    PatchJump(&group, ADDR_COUNT_DOWN, CountDown, 8);
    PatchCallPadded(&group, ADDR_MOVE_MINUS_10, MoveMinus10, 5);
    PatchCallPadded(&group, ADDR_MOVE_MINUS_20, MoveMinus20, 5);
    PatchCallPadded(&group, ADDR_MOVE_PLUS_10, MovePlus10, 7);
    PatchCallPadded(&group, ADDR_BUTTON_RELEASE, CompareReleaseTime, 5);
    PatchVariable(&group, ADDR_LOAD_OVERLAY_STEP, &g_overlay_step);
    FinishPatches(&group);
}

/* ===== Hatch ===== */

/* A small character crawls through a hatch: every frame it is pulled towards a path point, then put on the floor. */
#define ADDR_CRAWL_PULL_CALL  0x004CEC76
#define ADDR_APPROACH_POINT   0x0054FB80
#define ADDR_CRAWL_FLOOR_CALL 0x004CECA7
#define ADDR_FLOOR_HEIGHT     0x005506F0

#define NO_FLOOR 2000000.0f
#define MAX_FLOOR_RISE 0.1f /* a crawl climbs a few thousandths per frame; more is the top of the tunnel */

static float g_path_height;

/* A short frame's pull is too weak to stay under the floor, and the floor query then finds the next surface up. */
static float *__cdecl PullToPath(float *position, float *from, float *path_point, float rate)
{
    float start_height = from[1];
    float frame_time = game_frame_time;
    float pull = rate / 60.0f;
    float *result = CDECL_FN(float *, ADDR_APPROACH_POINT, float *, float *, float *, float)(position, from,
                                                                                             path_point, rate);

    g_path_height = path_point[1];
    if (frame_time < GAME_FRAME)
        position[1] = start_height + (path_point[1] - start_height) * (pull < 1.0f ? pull : 1.0f);
    if (g_settings.probe_hatch)
        ProbeHatch(CharacterAt(position), from, start_height, path_point, frame_time);
    return result;
}

static float __cdecl CrawlFloor(int object, float *position, float range, int mask)
{
    float last_floor = CharacterAt(position)->floor_height;
    float floor = (float)CDECL_FN(double, ADDR_FLOOR_HEIGHT, int, float *, float, int)(object, position, range, mask);

    if (floor == NO_FLOOR || last_floor == NO_FLOOR)
        return floor;
    if (floor > last_floor + MAX_FLOOR_RISE && floor > g_path_height + MAX_FLOOR_RISE)
        return last_floor;
    return floor;
}

int HatchReady(void)
{
    return IsCallTo(ADDR_CRAWL_PULL_CALL, ADDR_APPROACH_POINT) && IsCallTo(ADDR_CRAWL_FLOOR_CALL, ADDR_FLOOR_HEIGHT);
}

void HatchInstall(void)
{
    PatchGroup group = { .name = "hatch crawl" };

    if (!g_settings.fix_gameplay)
        return;
    PatchCall(&group, ADDR_CRAWL_PULL_CALL, PullToPath);
    PatchCall(&group, ADDR_CRAWL_FLOOR_CALL, CrawlFloor);
    FinishPatches(&group);
}

/* ===== Rolls ===== */

/* "random < chance" on every call; a failed roll does nothing. */
static const uintptr_t k_random_calls[] = {
    0x00591F2B, /* loose building pieces twitch */
    0x00556A95, /* crank sparks */
    0x0049069A, /* levers wobble */
    0x004734A9, /* hat machines wobble */
    0x0059C85A, /* puffs of a blocked crank */
    0x004EA11C, /* Force Lightning shakes the screen */
    0x004EA43A, /* Force Lightning rumbles */
    0x00547D80, /* ambient sound */
};

#define NEVER_BELOW_A_CHANCE 0x7FFFFFFF

static int __cdecl RandomOnTick(void)
{
    return g_ticks > 0 ? GameRandom() : NEVER_BELOW_A_CHANCE;
}

#define ADDR_MOVE_ANIMATED 0x005A1480
static const uintptr_t k_shake_calls[] = { 0x00468CC7, 0x00468FFE, 0x004690CD };

static void *__cdecl ShakeOnTicks(int animated, float *offset)
{
    void *result = NULL;
    int i;

    for (i = 0; i < g_ticks; i++)
        result = CDECL_FN(void *, ADDR_MOVE_ANIMATED, int, float *)(animated, offset);
    return result;
}

int RollsReady(void)
{
    return AreCallsTo(k_random_calls, COUNT(k_random_calls), ADDR_RANDOM) &&
           AreCallsTo(k_shake_calls, COUNT(k_shake_calls), ADDR_MOVE_ANIMATED);
}

void RollsInstall(void)
{
    PatchGroup group = { .name = "random events and shaking at 60 Hz" };

    if (!g_settings.fix_gameplay)
        return;
    PatchCalls(&group, k_random_calls, COUNT(k_random_calls), RandomOnTick);
    PatchCalls(&group, k_shake_calls, COUNT(k_shake_calls), ShakeOnTicks);
    FinishPatches(&group);
}
