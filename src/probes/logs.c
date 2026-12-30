/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "framerate/framerate.h"
#include "settings.h"
#include "support/log.h"

/* ===== Fps log ===== */

#define MAX_LINES 120

int g_jump_fixes;
LONGLONG g_present_ticks;

/* LogFPS=1: a line per second. */
void LogFps(void)
{
    static LARGE_INTEGER frequency;
    static LONGLONG last_frame;
    static LONGLONG second_start;
    static double worst_ms;
    static int frames;
    static int lines;
    LARGE_INTEGER now;
    double frame_ms;
    double seconds;
    double present_ms;

    QueryPerformanceCounter(&now);
    if (!frequency.QuadPart) {
        QueryPerformanceFrequency(&frequency);
        last_frame = now.QuadPart;
        second_start = now.QuadPart;
        return;
    }
    frame_ms = (double)(now.QuadPart - last_frame) * 1000.0 / (double)frequency.QuadPart;
    last_frame = now.QuadPart;
    frames++;
    if (frame_ms > worst_ms)
        worst_ms = frame_ms;
    seconds = (double)(now.QuadPart - second_start) / (double)frequency.QuadPart;
    if (seconds < 1.0 || lines >= MAX_LINES)
        return;
    present_ms = (double)g_present_ticks * 1000.0 / (double)frequency.QuadPart / frames;
    Log("fps %.1f, worst frame %.1f ms, in Present %.1f ms/frame, jump fixes %d\n", frames / seconds, worst_ms,
        present_ms, g_jump_fixes);
    g_jump_fixes = 0;
    g_present_ticks = 0;
    lines++;
    frames = 0;
    worst_ms = 0.0;
    second_start = now.QuadPart;
}

/* ===== Live ini ===== */

#define FRAMES_BETWEEN_READS 60

static void Reload(const char *key, int *setting, int fallback)
{
    int value = ReadSetting(key, fallback);

    if (value == *setting)
        return;
    Log("live ini: %s %d -> %d\n", key, *setting, value);
    *setting = value;
}

/* LiveIni=1: these settings follow the ini while the game runs. */
void PollLiveIni(void)
{
    static int frames;

    if (++frames < FRAMES_BETWEEN_READS)
        return;
    frames = 0;
    Reload("FixJumpPhysics", &g_settings.fix_physics, 1);
    Reload("FixFrameCounters", &g_settings.fix_counters, 1);
    Reload("LogicHz", &g_settings.logic_hz, 0);
    Reload("FixContactVelocity", &g_settings.fix_contact, 1);
    Reload("MaxFPS", &g_settings.max_fps, 0);
    ApplyMaxFps();
}
