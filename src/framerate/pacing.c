/* SPDX-License-Identifier: GPL-3.0-only */
#include "framerate/framerate.h"

#include "game/device.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Limiter ===== */

#define ADDR_LIMIT_DOUBLE     0x0075EC30
#define ADDR_LIMIT_FLOAT      0x0075EC2C
#define ADDR_COMPARE_LIMIT_1  0x004FD222
#define ADDR_LOAD_LIMIT_1     0x004FD22F
#define ADDR_COMPARE_LIMIT_2  0x004FD275
#define ADDR_LOAD_LIMIT_2     0x004FD282

#define UNLIMITED_FPS 100000.0

static const uintptr_t k_refresh_rate_calls[] = { 0x004FD20B, 0x004FD237, 0x004FD25E, 0x004FD28A };

static double g_limit_double = UNLIMITED_FPS;
static float g_limit_float = (float)UNLIMITED_FPS;

void ApplyMaxFps(void)
{
    g_limit_double = g_settings.max_fps > 0 ? (double)g_settings.max_fps : UNLIMITED_FPS;
    g_limit_float = (float)g_limit_double;
}

/* The game's limiter aims at the higher of the refresh rate and the limit. */
static unsigned __cdecl LimiterRefreshRate(void)
{
    unsigned refresh_rate = GameRefreshRate();
    unsigned max_fps = (unsigned)g_settings.max_fps;

    return g_settings.max_fps > 0 && refresh_rate > max_fps ? max_fps : refresh_rate;
}

static LONGLONG Now(void)
{
    LARGE_INTEGER now;

    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

/* The game's limiter sleeps whole milliseconds and overshoots: this waits for the rest of the frame. */
void PaceFrame(void)
{
    static LARGE_INTEGER frequency;
    static LONGLONG next_frame;
    LONGLONG period;
    LONGLONG now;

    if (g_settings.max_fps <= 0) {
        next_frame = 0;
        return;
    }
    if (!frequency.QuadPart)
        QueryPerformanceFrequency(&frequency);
    period = frequency.QuadPart / g_settings.max_fps;
    now = Now();
    if (!next_frame || now - next_frame > period * 4) { /* first frame, or after a pause or level load */
        next_frame = now + period;
        return;
    }
    while (now < next_frame) {
        if (next_frame - now > frequency.QuadPart / 500)
            Sleep(1);
        now = Now();
    }
    next_frame += period;
    if (next_frame < now) /* late: do not try to catch up */
        next_frame = now + period;
}

int LimiterReady(void)
{
    return ReadsVariable(ADDR_COMPARE_LIMIT_1, 0xDC, 0x1D, ADDR_LIMIT_DOUBLE) &&
           ReadsVariable(ADDR_LOAD_LIMIT_1, 0xD9, 0x05, ADDR_LIMIT_FLOAT) &&
           ReadsVariable(ADDR_COMPARE_LIMIT_2, 0xDC, 0x1D, ADDR_LIMIT_DOUBLE) &&
           ReadsVariable(ADDR_LOAD_LIMIT_2, 0xD9, 0x05, ADDR_LIMIT_FLOAT) &&
           AreCallsTo(k_refresh_rate_calls, COUNT(k_refresh_rate_calls), ADDR_REFRESH_RATE);
}

void LimiterInstall(void)
{
    PatchGroup group = { .name = "frame limiter" };

    ApplyMaxFps();
    PatchVariable(&group, ADDR_COMPARE_LIMIT_1, &g_limit_double);
    PatchVariable(&group, ADDR_COMPARE_LIMIT_2, &g_limit_double);
    PatchVariable(&group, ADDR_LOAD_LIMIT_1, &g_limit_float);
    PatchVariable(&group, ADDR_LOAD_LIMIT_2, &g_limit_float);
    PatchCalls(&group, k_refresh_rate_calls, COUNT(k_refresh_rate_calls), LimiterRefreshRate);
    FinishPatches(&group);
}

/* ===== Refresh rate ===== */

/* mov eax, [eax+8]; mov [esi+168h], eax: the video mode's refresh rate goes into the present parameters. */
#define ADDR_REFRESH_COPY     0x006E3AE8
#define ADDR_REFRESH_COPY_END 0x006E3AF1
#define REFRESH_COPY_SIZE     9

__attribute__((used)) static int g_refresh_rate_override;

/* The jz that follows still needs the flags. */
ASM_STUB(CopyRefreshRate,
    "pushfl\n"
    "movl _g_refresh_rate_override, %eax\n"
    "testl %eax, %eax\n"
    "jnz 1f\n"
    "movl 0x610(%esi), %eax\n"
    "1: popfl\n"
    "movl %eax, 0x168(%esi)\n"
    "movl $" ASM_VALUE(ADDR_REFRESH_COPY_END) ", %eax\n"
    "jmp *%eax\n"
);

/* The game lists every mode at 60 Hz: Video Settings should show the real rate. */
void RefreshRateFrame(void)
{
    static int listed_rate;
    int count = game_device.mode_count;
    VideoMode *modes = game_device.modes;
    int rate = g_settings.refresh_override ? g_settings.refresh_override : game_device.desktop_refresh_rate;
    int i;

    if (!modes || count <= 0 || count > 256)
        return;
    if (rate < 24 || rate > 1000 || rate == listed_rate)
        return;
    for (i = 0; i < count; i++)
        modes[i].refresh_rate = rate;
    listed_rate = rate;
    Log("video mode refresh rates updated\n");
}

int RefreshRateReady(void)
{
    return SITE_HOLDS(ADDR_REFRESH_COPY, 0x8B, 0x40, 0x08, 0x89, 0x86, 0x68, 0x01, 0x00, 0x00);
}

void RefreshRateInstall(void)
{
    PatchGroup group = { .name = "refresh rate" };

    g_refresh_rate_override = g_settings.refresh_override;
    PatchJump(&group, ADDR_REFRESH_COPY, CopyRefreshRate, REFRESH_COPY_SIZE);
    FinishPatches(&group);
}
