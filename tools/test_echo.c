/* SPDX-License-Identifier: GPL-3.0-only */
/* The reverb and the reading of sounds. Includes the implementation: tests its static functions. */
#undef NDEBUG
#include <assert.h>

#include "features/echo.c"
#include "settings.h"

Settings g_settings;

static Reverb g_reverb;

enum { FRAMES = ECHO_RATE * 6 };
static float g_output[FRAMES][2];

static double Energy(int from, int to, int side)
{
    double energy = 0;

    for (; from < to; from++)
        energy += g_output[from][side] * g_output[from][side];
    return energy;
}

/* A click on one side: silence, an echo on that side when the preset says, later one on the other, then a tail that
 * dies away. */
static void TestClick(int side)
{
    static const int first[2] = { (0x15BA - 0x14C2) * 4, (0x11BB - 0x10BD) * 4 };
    const int due = (first[side] - ADVANCE_SAMPLES) * 2;
    int i;

    memset(&g_reverb, 0, sizeof g_reverb);
    for (i = 0; i < FRAMES; i++) {
        float input[2] = { 0, 0 };

        input[side] = i == 0;
        ReverbStep(&g_reverb, input, g_output[i]);
    }
    for (i = 0; g_output[i][side] == 0.0f; i++)
        ;
    printf("side %d: starts at %d, due from %d; energy %.5f in the first second, %.2e in the last\n", side, i, due,
           Energy(0, ECHO_RATE, side), Energy(FRAMES - ECHO_RATE, FRAMES, side));
    assert(i >= due && i <= due + FILTER_TAPS / 2); /* the filter may let only its middle tap through at first */
    assert(Energy(0, ECHO_RATE / 25, side) > 0 && Energy(0, ECHO_RATE / 25, !side) == 0);
    assert(Energy(0, ECHO_RATE, !side) > 0);
    for (i = 0; i < 2; i++)
        assert(Energy(FRAMES - ECHO_RATE, FRAMES, i) < Energy(0, ECHO_RATE, i) * 1e-6);
}

/* Full volume for a while must not grow without end. */
static void TestLoud(void)
{
    float output[2], peak = 0;
    int i;

    for (i = 0; i < ECHO_RATE * 20; i++) {
        const float level = (i / 80) % 2 ? 5.0f : -5.0f;

        ReverbStep(&g_reverb, (const float[]){ level, level }, output);
        peak = fmaxf(peak, fmaxf(fabsf(output[0]), fabsf(output[1])));
    }
    printf("loudest %.3f\n", peak);
    assert(peak <= DEPTH);
}

static void TestSides(void)
{
    static const struct {
        D3DVECTOR place;
        float left, right;
    } expected[] = {
        { { .x = 0 }, 1.0f, 1.0f },
        { { .z = 5 }, 0.70711f, 0.70711f },
        { { .x = 3, .y = 1 }, 0.0f, 1.0f },
        { { .x = -3 }, 1.0f, 0.0f },
        { { .x = 0.57735f, .z = 1 }, 0.5f, 0.86603f },
        { { .x = 0.57735f, .z = -1 }, 0.5f, 0.86603f },
    };
    int i;

    for (i = 0; i < COUNT(expected); i++) {
        float volume[2];

        VolumeOfSides(&expected[i].place, volume);
        assert(fabsf(volume[0] - expected[i].left) < 0.0001f && fabsf(volume[1] - expected[i].right) < 0.0001f);
    }
}

static void TestSamples(void)
{
    static const int16_t data[4] = { 16384, 16384, -16384, -16384 };
    static const uint8_t bytes[2] = { 192, 64 };
    static const float half_left[2] = { 0.5f, 1.0f };
    float mix[BLOCK_FRAMES][2] = { { 0 } };
    EchoVoice voice = { .format = { WAVE_FORMAT_PCM, 1, 0, 0, 2, 16, 0 } };
    EchoVoice small = { .format = { WAVE_FORMAT_PCM, 1, 0, 0, 1, 8, 0 } };

    assert(!AddSamples(&voice, (const uint8_t *)data, 4, half_left, FRAMES(1), 0, mix));
    assert(mix[1][0] == 0.25f && mix[1][1] == 0.5f && mix[3][0] == -0.25f && mix[4][0] == 0.0f);
    memset(mix, 0, sizeof mix);
    voice.position = 0;
    assert(AddSamples(&voice, (const uint8_t *)data, 4, half_left, FRAMES(1), 1, mix));
    assert(mix[4][1] == 0.5f && mix[BLOCK_FRAMES - 1][1] == -0.5f);
    memset(mix, 0, sizeof mix);
    assert(!AddSamples(&small, bytes, 2, half_left, FRAMES(1) / 2, 0, mix));
    assert(mix[0][1] == 0.5f && mix[1][1] == 0.0f && mix[2][1] == -0.5f && mix[3][1] == -0.5f && mix[4][1] == 0.0f);
}

static void TestSpeed(void)
{
    double start = SecondsNow();
    float output[2];
    int i;

    for (i = 0; i < ECHO_RATE * 10; i++)
        ReverbStep(&g_reverb, (const float[]){ 0, 0 }, output);
    printf("10 s of echo take %.1f ms\n", (SecondsNow() - start) * 1000);
}

int main(void)
{
    TestClick(0);
    TestClick(1);
    TestLoud();
    TestSides();
    TestSamples();
    TestSpeed();
    puts("echo tests passed");
    return 0;
}
