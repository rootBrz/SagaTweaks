/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/area.h"
#include "game/controls.h"
#include "game/device.h"
#include "probes/probes.h"
#include "settings.h"
#include "support/patch.h"

/* ===== Ticks ===== */

int g_ticks = 1;
float g_step_scale = 1.0f;

int TakeTicks(float *accumulator, float frame_time)
{
    int ticks;

    *accumulator += frame_time * GAME_HZ;
    ticks = (int)(*accumulator + 0.05f); /* tolerance: exactly 60 fps never skips or doubles a tick */
    if (ticks < 0)
        ticks = 0;
    *accumulator -= (float)ticks;
    return ticks;
}

void MeasureStep(float frame_time)
{
    static float accumulator;

    g_ticks = g_settings.fix_counters ? TakeTicks(&accumulator, frame_time) : 1;
    g_step_scale = frame_time * GAME_HZ;
    if (g_step_scale > 1.0f)
        g_step_scale = 1.0f;
}

/* ===== Clocks ===== */

#define ADDR_CLOCK_UPDATE     0x00548FE0
#define CLOCK_UPDATE_HEAD     6
#define ADDR_SCRIPT_TICK_CALL 0x004922AD
#define ADDR_SCRIPT_TICK      0x00686950

#define MAX_CLOCKS 64
#define CLOCK_STOPPED (-1)

typedef struct Clock {
    float time;
    float previous_time;
    float second; /* 0..1 */
    int frames;
} Clock;
CHECK_FIELD(Clock, frames, 12);

typedef struct ClockTicks {
    const Clock *clock;
    float accumulator;
} ClockTicks;

static ClockTicks g_clocks[MAX_CLOCKS];

static float *AccumulatorOf(const Clock *clock)
{
    int i;

    for (i = 0; i < MAX_CLOCKS && g_clocks[i].clock; i++)
        if (g_clocks[i].clock == clock)
            return &g_clocks[i].accumulator;
    if (i == MAX_CLOCKS)
        return NULL;
    g_clocks[i].clock = clock;
    return &g_clocks[i].accumulator;
}

/* The game's own update, but the frame counter runs at 60 per second. */
static int __cdecl UpdateClock(Clock *clock)
{
    float frame_time = game_frame_time;
    float *accumulator;

    clock->previous_time = clock->time;
    clock->time += frame_time;
    clock->second += frame_time;
    while (clock->second >= 1.0f)
        clock->second -= 1.0f;
    if (clock->frames == CLOCK_STOPPED)
        return CLOCK_STOPPED;
    accumulator = g_settings.fix_counters ? AccumulatorOf(clock) : NULL;
    clock->frames += accumulator ? TakeTicks(accumulator, frame_time) : 1;
    return clock->frames;
}

static void __cdecl TickScripts(float ticks)
{
    if (g_ticks < 1)
        return;
    CDECL_FN(void, ADDR_SCRIPT_TICK, float)((float)g_ticks * ticks);
}

int ClocksReady(void)
{
    return SITE_HOLDS(ADDR_CLOCK_UPDATE, 0x8B, 0x4C, 0x24, 0x04, 0xD9, 0x01) &&
           IsCallTo(ADDR_SCRIPT_TICK_CALL, ADDR_SCRIPT_TICK);
}

void ClocksInstall(void)
{
    PatchGroup group = { .name = "frame counters and effect scripts at 60 Hz" };

    PatchJump(&group, ADDR_CLOCK_UPDATE, UpdateClock, CLOCK_UPDATE_HEAD);
    PatchCall(&group, ADDR_SCRIPT_TICK_CALL, TickScripts);
    FinishPatches(&group);
}

/* ===== Logic ===== */

static volatile int g_key_event;
static WNDPROC g_game_window_proc;

static LRESULT CALLBACK WatchKeys(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP)
        g_key_event = 1;
    return CallWindowProcA(g_game_window_proc, window, message, wparam, lparam);
}

/* Presses and releases last one frame: a frame that carries one must run the logic. */
static int InputChanged(void)
{
    int changed = g_key_event;
    int device;

    if (game_window && !g_game_window_proc)
        g_game_window_proc = (WNDPROC)SetWindowLongA(game_window, GWL_WNDPROC, (LONG)WatchKeys);
    g_key_event = 0;
    for (device = 0; device < DEVICE_COUNT; device++)
        if (game_device_records[device].pressed || game_device_records[device].released)
            changed = 1;
    return changed;
}

static void ScaleConstants(float frame_time)
{
    MeasureStep(frame_time);
    ScaleCollision();
    ScaleDamping(frame_time);
    ScaleRotations();
    ScalePushes();
    ScaleCounters();
    ScaleParticles();
}

static void RunUpdate(Area *area, int *out)
{
    LONGLONG started = ProfileStart();

    GameFrame(area, out);
    ProfileStop(PROFILE_GAME_UPDATE, started);
}

static void RunProbes(const Area *area, float frame_time)
{
    if (g_settings.probe_buttons)
        ProbeButtons(area, frame_time);
    if (g_settings.probe_lever)
        ProbeLever(frame_time);
    if (g_settings.probe_hero)
        ProbeHero(frame_time);
}

void RunLogicFrame(Area *area, int *out)
{
    static float waiting_time;
    float frame_time = game_frame_time;

    if (g_settings.logic_hz > 0) {
        int input_changed = InputChanged();

        waiting_time += frame_time;
        if (waiting_time < 0.95f / (float)g_settings.logic_hz && !input_changed) {
            *out = 0;
            g_ticks = 0;
            return;
        }
        game_frame_time = waiting_time;
        waiting_time = 0.0f;
    }
    ScaleConstants(game_frame_time);
    TimeJump(game_frame_time);
    if (g_settings.fix_physics)
        FixJumps(game_frame_time);
    RunUpdate(area, out);
    RunProbes(area, game_frame_time);
    game_frame_time = frame_time;
}
