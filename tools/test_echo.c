/* SPDX-License-Identifier: GPL-3.0-only */
/* The reverb and the reading of sounds. Includes the implementation: tests its static functions. */
#undef NDEBUG
#include <assert.h>

#include "features/echo.c"
#include "settings.h"

Settings g_settings;

static Reverb g_reverb;

static double Energy(int from, int to, const float (*output)[2], int side)
{
    double energy = 0;

    for (; from < to; from++)
        energy += output[from][side] * output[from][side];
    return energy;
}

/* One click: silence, the first echo when the preset says, then a tail that dies away. */
static void TestClick(void)
{
    enum { FRAMES = ECHO_RATE * 8 };
    static float output[FRAMES][2];
    const int first[2] = { (0x15BA - 0x14C2) * 4 - ADVANCE_FRAMES, (0x11BB - 0x10BD) * 4 - ADVANCE_FRAMES };
    int i, side;

    for (i = 0; i < FRAMES; i++)
        ReverbStep(&g_reverb, i == 0, output[i]);
    for (side = 0; side < 2; side++) {
        double start = Energy(0, ECHO_RATE, output, side);
        double end = Energy(FRAMES - ECHO_RATE, FRAMES, output, side);

        for (i = 0; output[i][side] == 0.0f; i++)
            assert(i < first[side]);
        assert(i == first[side]);
        /* input -1, reflection 0.75, comb 0.625, both all-passes 0.75 * 0.71875, output -1, depth 0.5 */
        assert(fabs(output[i][side] - 0.75 * 0.625 * 0.75 * 0.71875 * 0.5) < 1e-6);
        printf("side %d: energy %.5f in the first second, %.2e in the last\n", side, start, end);
        assert(start > 0.001 && end < start * 1e-6);
    }
    assert(Energy(0, ECHO_RATE, output, 0) != Energy(0, ECHO_RATE, output, 1));
}

/* Full volume for a while must not grow without end. */
static void TestLoud(void)
{
    float output[2], peak = 0;
    int i;

    for (i = 0; i < ECHO_RATE * 20; i++) {
        ReverbStep(&g_reverb, (i / 40) % 2 ? 5.0f : -5.0f, output);
        peak = fmaxf(peak, fmaxf(fabsf(output[0]), fabsf(output[1])));
    }
    printf("loudest %.3f\n", peak);
    assert(peak < 4.0f);
}

static void TestSamples(void)
{
    static const int16_t data[4] = { 16384, 16384, -16384, -16384 };
    static const uint8_t bytes[2] = { 192, 64 };
    float mix[BLOCK_FRAMES] = { 0 };
    EchoVoice voice = { .format = { WAVE_FORMAT_PCM, 1, ECHO_RATE, 0, 2, 16, 0 } };
    EchoVoice small = { .format = { WAVE_FORMAT_PCM, 1, ECHO_RATE, 0, 1, 8, 0 } };

    assert(!AddSamples(&voice, (const uint8_t *)data, 4, 0.5f, 1.0, 0, mix));
    assert(mix[0] == 0.25f && mix[1] == 0.25f && mix[2] == -0.25f && mix[3] == -0.25f && mix[4] == 0.0f);
    memset(mix, 0, sizeof mix);
    voice.frame = 0;
    assert(AddSamples(&voice, (const uint8_t *)data, 4, 1.0f, 1.0, 1, mix));
    assert(mix[4] == 0.5f && mix[BLOCK_FRAMES - 1] == -0.5f);
    memset(mix, 0, sizeof mix);
    assert(!AddSamples(&small, bytes, 2, 1.0f, 0.5, 0, mix));
    assert(mix[0] == 0.5f && mix[3] == -0.5f && mix[4] == 0.0f);
}

static void TestSpeed(void)
{
    double start = SecondsNow();
    float output[2];
    int i;

    for (i = 0; i < ECHO_RATE * 10; i++)
        ReverbStep(&g_reverb, 0.0f, output);
    printf("10 s of echo take %.1f ms\n", (SecondsNow() - start) * 1000);
}

int main(void)
{
    TestClick();
    TestLoud();
    TestSamples();
    TestSpeed();
    puts("echo tests passed");
    return 0;
}
