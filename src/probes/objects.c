/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "display/display.h"
#include "framerate/framerate.h"
#include "game/area.h"
#include "game/character.h"
#include "game/device.h"
#include "settings.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Hero ===== */

#define MAX_HERO_LINES 200000
#define FIRST_X 35.0f /* only this far into the level */

/* ProbeHero=1: player 1 in every logic frame. */
void ProbeHero(float frame_time)
{
    static double time;
    static int lines;
    const Character *hero = game_players[0];

    time += frame_time;
    if (!hero || lines >= MAX_HERO_LINES || hero->position[0] < FIRST_X)
        return;
    Log("H %.4f dt %.5f n %d p %.5f %.5f %.5f v %.4f %.4f %.4f f641 %d f508 %x in %x st %d %d t %.3f\n", time,
        frame_time, g_ticks, hero->position[0], hero->position[1], hero->position[2], hero->velocity[0],
        hero->velocity[1], hero->velocity[2], (uint8_t)hero->on_ground, hero->flags,
        hero->input ? hero->input->buttons : 0, hero->state, hero->unknown_1976, hero->wall_push_time);
    lines++;
}

/* ===== Lever ===== */

#define MAX_LEVER_LINES 6000

/* ProbeLever=1: the crank while player 1 turns it. */
void ProbeLever(float frame_time)
{
    static double time;
    static int lines;
    const Character *hero = game_players[0];
    const Crank *crank;

    time += frame_time;
    if (!hero || lines >= MAX_LEVER_LINES)
        return;
    if (game_state_cranking == -1 || hero->state != game_state_cranking)
        return;
    crank = hero->crank;
    if (!crank)
        return;
    Log("L %.4f dt %.5f n %d angle %u prev %u fl %x kind %d\n", time, frame_time, g_ticks, crank->angle,
        crank->previous_angle, crank->flags, hero->grip);
    lines++;
}

/* ===== Buttons ===== */

#define MAX_BUTTONS 64
#define MAX_BUTTONS_LINES 20000
#define NO_ANIMATION (-1)

typedef struct ButtonState {
    int triggered;
    int animation;
    int timer_out;
    uint32_t flags;
} ButtonState;

static ButtonState StateOf(const Obstacle *button)
{
    ButtonState state;

    state.triggered = button->triggered != 0;
    state.animation = button->animation ? button->animation->state : NO_ANIMATION;
    state.timer_out = button->time_left <= 0.0f;
    state.flags = button->flags & 0xFF;
    return state;
}

static int IsButton(const Obstacle *obstacle)
{
    return obstacle && (obstacle->type == OBSTACLE_BUTTON || obstacle->type == OBSTACLE_BUTTON_2);
}

static void LogButton(const Obstacle *button, const ButtonState *state, int index, double time, float frame_time)
{
    const Character *hero = game_players[0];

    Log("B %.4f dt %.5f #%d at %.2f %.2f trig %d state %d timer %.3f/%.3f fl %x obj %x | hero f641 %d f638 %d "
        "f508 %x st %d\n",
        time, frame_time, index, button->position[0], button->position[2], state->triggered, state->animation,
        button->time_left, button->hold_time, state->flags, button->target, hero ? hero->on_ground : -1,
        hero ? hero->unknown_638 : -1, hero ? hero->flags : 0, hero ? hero->state : -1);
}

/* ProbeButtons=1: a line whenever a floor button of the current group changes. */
void ProbeButtons(const Area *area, float frame_time)
{
    static ButtonState last[MAX_BUTTONS];
    static double time;
    static int lines;
    const ObstacleGroup *group;
    int i;

    time += frame_time;
    if (!area->obstacles || !*area->obstacles || lines >= MAX_BUTTONS_LINES)
        return;
    group = *area->obstacles + game_obstacle_group;
    if (!group->entries)
        return;
    for (i = 0; i < group->count && i < MAX_BUTTONS; i++) {
        const Obstacle *obstacle = group->entries[i].obstacle;
        ButtonState state;

        if (!IsButton(obstacle))
            continue;
        state = StateOf(obstacle);
        if (!memcmp(&state, &last[i], sizeof state))
            continue;
        last[i] = state;
        LogButton(obstacle, &state, i, time, frame_time);
        lines++;
    }
}

/* ===== Hatch ===== */

#define MAX_HATCH_LINES 20000

/* ProbeHatch=1: a line per crawl frame. "floor" is the last frame's floor query. */
void ProbeHatch(const Character *character, const float *from, float start_height, const float *path_point,
                float frame_time)
{
    static int lines;

    if (lines++ >= MAX_HATCH_LINES)
        return;
    Log("T dt %.5f timer %.3f/%.3f leg %d,%d from %.4f %.4f %.4f to %.4f %.4f %.4f ask %.4f floor %.4f p128 %.4f "
        "p400 %.4f p1864 %.4f off %.4f\n",
        frame_time, character->crawl_time, character->crawl_duration, character->crawl_from, character->crawl_to,
        from[0], start_height, from[2], path_point[0], path_point[1], path_point[2], character->position[1],
        character->floor_height, character->unknown_132, character->unknown_404, character->unknown_1868,
        character->height_offset * character->height_scale);
}

/* ===== Effects ===== */

/* ProbeEffects=1: every flying stud in every frame. */
void ProbeEffects(void)
{
    static unsigned frame;
    int i;

    frame++;
    for (i = 0; i < MAX_EFFECTS; i++) {
        const Effect *effect = &game_effects[i];

        if (!IsFlyingStud(effect))
            continue;
        Log("fx %u #%d flags %05X t %.3f/%.3f  end %.3f %.3f %.3f  start %.3f %.3f %.3f  cur %.3f %.3f %.3f  "
            "scale %.3f %.3f %.3f %.3f  aspect %.3f\n",
            frame, i, effect->flags, effect->progress, effect->duration, effect->end[0], effect->end[1],
            effect->end[2], effect->start[0], effect->start[1], effect->start[2], effect->current[0],
            effect->current[1], effect->current[2], effect->scales[0], effect->scales[1], effect->scales[2],
            effect->scales[3], CurrentAspect());
    }
}

/* ===== Camera ===== */

/* What the last projection was made from, and its scales. */
#define game_used_field_of_view AT(const float, 0x00973728)
#define game_used_aspect        AT(const float, 0x0097372C)
#define game_y_scale            AT(const float, 0x0097313C)
#define game_x_scale            AT(const float, 0x00966378)

#define FRAMES_PER_LINE 20

/* ProbeCamera=1 */
void ProbeCamera(void)
{
    static unsigned frame;
    const Camera *camera = game_camera;
    const Cutscene *cutscene = game_running_cutscene;

    if (++frame % FRAMES_PER_LINE || !camera)
        return;
    Log("cam %u cutscene %d inst %08X flags %08X  cam fov %.4f asp %.4f  used fov %.4f asp %.4f  yscale %.4f "
        "xscale %.4f  aspect %.4f\n",
        frame, game_cutscene_active, (unsigned)(uintptr_t)cutscene, cutscene ? cutscene->flags : 0,
        camera->field_of_view, camera->aspect, game_used_field_of_view, game_used_aspect, game_y_scale, game_x_scale,
        CurrentAspect());
}

/* ===== Animations ===== */

#define ADDR_STEP_ANIMATIONS 0x005F4B90
#define STEP_ANIMATIONS_HEAD 7
#define MAX_LISTS 8

typedef struct ListSteps {
    int list;
    int calls;
    double sum;
} ListSteps;

typedef int (__cdecl *StepAnimationsFn)(int list, float step);

static StepAnimationsFn g_step_animations;
static ListSteps g_lists[MAX_LISTS];

static void CountStep(int list, float step)
{
    int i;

    for (i = 0; i < MAX_LISTS; i++) {
        if (g_lists[i].list && g_lists[i].list != list)
            continue;
        g_lists[i].list = list;
        g_lists[i].calls++;
        g_lists[i].sum += step;
        return;
    }
}

static void LogSteps(void)
{
    int i;

    for (i = 0; i < MAX_LISTS && g_lists[i].list; i++) {
        Log("A list %x calls %d sum %.1f\n", g_lists[i].list, g_lists[i].calls, g_lists[i].sum);
        g_lists[i].calls = 0;
        g_lists[i].sum = 0.0;
    }
}

static int __cdecl ProbeStepAnimations(int list, float step)
{
    static DWORD last_report;
    DWORD now = GetTickCount();

    CountStep(list, step);
    if (!last_report)
        last_report = now;
    if (now - last_report >= 1000) {
        LogSteps();
        last_report = now;
    }
    return g_step_animations(list, step);
}

/* ProbeAnim=1: per animation list and second, its calls and the sum of its steps (60 is right at any frame rate). */
void AnimationProbeInstall(void)
{
    PatchGroup group = { .name = "animation probe" };

    if (!g_settings.probe_animations)
        return;
    if (!SITE_HOLDS(ADDR_STEP_ANIMATIONS, 0x83, 0xEC, 0x24, 0x8B, 0x4C, 0x24, 0x28)) {
        LogChangedSite(group.name);
        return;
    }
    HookFunction(&group, ADDR_STEP_ANIMATIONS, ProbeStepAnimations, STEP_ANIMATIONS_HEAD, &g_step_animations);
    FinishPatches(&group);
}

/* ===== Sweep ===== */

#define ADDR_SWEEP 0x0068F940
#define SWEEP_HEAD 9
#define MAX_SWEEP_LINES 30000
#define FLAT_GROUND 0.9f

#define game_sweep_hit    AT(int16_t, 0x0292125C)
#define game_sweep_type   AT(float, 0x02947B68)
#define game_sweep_normal ARRAY_AT(const float, 0x0292FDB8)

typedef void (__cdecl *SweepFn)(float *position, float *movement, uint8_t *flags, short, float, float, float, int, int,
                                int);

static SweepFn g_sweep;
static float g_time_since_jump = 99.0f;

void TimeJump(float frame_time)
{
    static float previous_speed;
    const Character *hero = game_players[0];
    float speed = hero ? hero->velocity[1] : 0.0f;

    g_time_since_jump += frame_time;
    if (speed >= 1.0f && previous_speed <= 0.5f)
        g_time_since_jump = 0.0f;
    previous_speed = speed;
}

static void LogContact(const Character *hero, const float *start, const float *asked, const float *position,
                       const float *movement)
{
    const float *normal = game_sweep_normal;

    Log("S tj %.4f dt %.5f in(%.4f %.4f %.4f) mv(%.5f %.5f %.5f) v(%.3f %.3f %.3f) -> hit %d type %.0f "
        "n(%.3f %.3f %.3f) out(%.5f %.5f %.5f) omv(%.5f %.5f %.5f)\n",
        g_time_since_jump, game_frame_time, start[0], start[1], start[2], asked[0], asked[1], asked[2],
        hero->velocity[0], hero->velocity[1], hero->velocity[2], game_sweep_hit, game_sweep_type, normal[0], normal[1],
        normal[2], position[0] - start[0], position[1] - start[1], position[2] - start[2], movement[0], movement[1],
        movement[2]);
}

static void __cdecl ProbeSweep(float *position, float *movement, uint8_t *flags, short argument_4, float argument_5,
                               float argument_6, float argument_7, int argument_8, int argument_9, int argument_10)
{
    static int lines;
    const Character *hero = game_players[0];
    int is_hero = hero && hero->sweep_flags == flags;
    float start[3];
    float asked[3];

    if (is_hero) {
        memcpy(start, position, sizeof start);
        memcpy(asked, movement, sizeof asked);
    }
    g_sweep(position, movement, flags, argument_4, argument_5, argument_6, argument_7, argument_8, argument_9,
            argument_10);
    if (!is_hero || lines >= MAX_SWEEP_LINES)
        return;
    if (!game_sweep_hit || fabsf(game_sweep_normal[1]) >= FLAT_GROUND)
        return;
    LogContact(hero, start, asked, position, movement);
    lines++;
}

/* ProbeSweep=1: every contact of player 1 that is not flat ground. */
void SweepProbeInstall(void)
{
    PatchGroup group = { .name = "sweep probe" };

    if (!g_settings.probe_sweep)
        return;
    if (!SITE_HOLDS(ADDR_SWEEP, 0x8B, 0x15, 0x68, 0xFC, 0x92, 0x02, 0x83, 0xEC, 0x14)) {
        LogChangedSite(group.name);
        return;
    }
    HookFunction(&group, ADDR_SWEEP, ProbeSweep, SWEEP_HEAD, &g_sweep);
    FinishPatches(&group);
}
