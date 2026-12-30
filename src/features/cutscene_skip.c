/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include "game/controls.h"
#include "input/input.h"
#include "settings.h"
#include "support/log.h"

#define NEXT_PART_MS   3000  /* a cutscene that starts this soon after one belongs to it */
#define QUIET_MS       200   /* nothing playing or loading for this long: no part follows */
#define FORCE_PART_MS  250   /* a part that has not ended by itself */
#define LONGEST_SKIP_MS 10000
#define MAX_CUTSCENES  64

typedef enum SkipState {
    NOT_SKIPPING,
    CAPTURING, /* the picture of this frame will cover the screen */
    COVERED,
} SkipState;

static SkipState g_state;

/* --- Input --- */

static int DetectedStart(void)
{
    int context = GameInputContext();
    int type;
    int code;
    int device;

    GameSelectInputContext(0);
    device = GameDetectDevice(0, SCAN_BUTTONS_AND_KEYS, &type, &code, 0);
    GameSelectInputContext(context);
    return IsGamepad(device) && code == StartButtonOf(device);
}

static int StartHeld(void)
{
    if ((game_slot_inputs[0].held | game_slot_inputs[1].held) & game_start_mask)
        return 1;
    return DetectedStart();
}

/* --- Ending the cutscene --- */

/* A step and a half before the end: the last step but one places the actors, the last one runs the game's own ending. */
static void JumpToEnd(Animation *animation)
{
    float last = animation->data ? animation->data->length - 1.0f : 0.0f;
    float target = last - 1.5f * animation->step;

    if (last > 1.0f && target > 0.0f && animation->time < target)
        animation->time = target;
}

/* force: for one that never gets to its end, such as a loop. */
static void EndAnimation(Animation *animation, int force)
{
    JumpToEnd(animation);
    if (force)
        animation->flags |= ANIMATION_FINISHED;
}

static void EndCutscenes(const Area *area, int force)
{
    const CutsceneList *list = area->cutscenes;
    int i;

    if (list && list->cutscenes && list->count < MAX_CUTSCENES)
        for (i = 0; i < list->count; i++) {
            const Cutscene *cutscene = list->cutscenes[i];

            if (cutscene && cutscene->animation && (cutscene->animation->flags & ANIMATION_PLAYING))
                EndAnimation(cutscene->animation, force);
        }
    if (game_running_cutscene && game_running_cutscene->animation)
        EndAnimation(game_running_cutscene->animation, force);
}

/* --- The screen meanwhile: the cutscene's last picture, then the game's wipe --- */

static int g_wipe_style;

static void CoverScreen(void)
{
    GameWipeSelect(WIPE_STYLE_PICTURE);
    GameWipeIn();
    g_wipe_style = game_wipe.style_bits;
    if (!(g_wipe_style & WIPE_SIDEWAYS_MASK))
        g_wipe_style = WIPE_SIDEWAYS;
    g_state = COVERED;
}

/* The end of a cutscene clears the style. */
static void HoldPicture(void)
{
    game_wipe.rate = 0.0f;
    game_wipe.style_bits = g_wipe_style;
}

static void Uncover(void)
{
    if (g_state == COVERED)
        game_wipe.rate = WIPE_IN_RATE;
    g_state = NOT_SKIPPING;
}

static void FinishSkip(void)
{
    if (g_state == COVERED)
        GamePlaySound("WipeScreen");
    Uncover();
    GameStopStreams();
}

/* --- The skip --- */

typedef struct SkipTimes {
    DWORD started;
    DWORD last_playing;
    DWORD part_started; /* 0 = no part is playing */
    DWORD quiet_since;  /* 0 = something is going on */
} SkipTimes;

static SkipTimes g_times;

static void StartSkip(DWORD now)
{
    game_capture_wipe_picture = 1;
    g_state = CAPTURING;
    g_times.started = now;
    g_times.last_playing = now;
    Log("cutscene skipped\n");
}

static void EndPart(const Area *area, DWORD now)
{
    g_times.last_playing = now;
    g_times.quiet_since = 0;
    if (!g_times.part_started)
        g_times.part_started = now;
    EndCutscenes(area, now - g_times.part_started >= FORCE_PART_MS);
}

static int NoPartFollows(DWORD now)
{
    g_times.part_started = 0;
    if (game_level_request || game_next_level)
        g_times.quiet_since = 0;
    else if (!g_times.quiet_since)
        g_times.quiet_since = now;
    if (now - g_times.last_playing >= NEXT_PART_MS)
        return 1;
    return g_times.quiet_since && now - g_times.quiet_since >= QUIET_MS;
}

static void ContinueSkip(const Area *area, DWORD now)
{
    if (g_state == CAPTURING)
        CoverScreen();
    if (now - g_times.started >= LONGEST_SKIP_MS) {
        Log("cutscene skip gave up\n");
        FinishSkip();
        return;
    }
    HoldPicture();
    if (game_cutscene_active) {
        EndPart(area, now);
    } else if (NoPartFollows(now)) {
        FinishSkip();
        Log("cutscene skip done\n");
    }
}

void CutsceneSkipFrame(const Area *area)
{
    static int start_was_held;
    DWORD now = GetTickCount();
    int start_held;
    int pressed;

    if (!g_settings.skip_cutscenes || !InLevel(area)) {
        start_was_held = 0;
        Uncover();
        return;
    }
    start_held = StartHeld();
    pressed = start_held && !start_was_held;
    start_was_held = start_held;
    if (g_state != NOT_SKIPPING)
        ContinueSkip(area, now);
    else if (pressed && game_cutscene_active)
        StartSkip(now);
}
