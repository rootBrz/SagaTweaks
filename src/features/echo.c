/* SPDX-License-Identifier: GPL-3.0-only */
/* The echo of LEGO Star Wars II on the PlayStation 2 in three levels, such as the cave on Dagobah. The game still
 * decides when it is on, but has no code that makes it. */
#include "features/features.h"

#define COBJMACROS
#include <dsound.h>

#include "settings.h"
#include "support/log.h"
#include "support/patch.h"

#define ECHO_RATE 24000 /* what the console's reverb runs at */

/* ===== Reverb ===== */

/* The console's reverb unit with the preset HALL. Its places are in units of 4 samples in a ring that moves on by
 * one sample per step: what is written at one place is read at a lower one later. */
#define LINE_SIZE 32768 /* a power of two above the highest place */
#define DEPTH     0.5f  /* of the console's volume range, set by the game */
#define VOLUME(value) ((float)(int16_t)(value) / 32768.0f)

/* The first echo comes 41 ms after the sound. Reading it this much earlier makes up for LEAD_FRAMES. */
#define ADVANCE_FRAMES 960

typedef struct ReverbSide {
    int same, same_source;           /* reflection to the same side */
    int crossed, crossed_source;     /* and to the other one */
    int comb[4];
    int all_pass[2];
} ReverbSide;

static const ReverbSide k_sides[2] = {
    { 0x15BA, 0x11C0, 0x0DC0, 0x05C1, { 0x14C2, 0x11BC, 0x0BC4, 0x0A00 }, { 0x05C0, 0x0274 } },
    { 0x11BB, 0x0DC3, 0x09C1, 0x09C2, { 0x10BD, 0x0DC1, 0x07C1, 0x06CD }, { 0x041A, 0x013A } },
};
static const int k_all_pass_delay[2] = { 0x01A5, 0x0139 };

typedef struct Reverb {
    float line[LINE_SIZE];
    unsigned int step;
} Reverb;

static float *Place(Reverb *reverb, int units, int samples)
{
    return &reverb->line[(reverb->step + (unsigned int)(units * 4 + samples)) % LINE_SIZE];
}

static float Clamp(float value)
{
    return value > 1.0f ? 1.0f : value < -1.0f ? -1.0f : value;
}

/* Numbers too small to hear are slow to calculate with. */
static float DropTiny(float value)
{
    return fabsf(value) < 1e-12f ? 0.0f : value;
}

static void Reflect(Reverb *reverb, int to, int from, float input)
{
    const float reflection = VOLUME(0x6000), wall = VOLUME(0xC000);
    float last = *Place(reverb, to, -1);

    *Place(reverb, to, 0) = DropTiny((*Place(reverb, from, 0) * wall - input - last) * reflection + last);
}

static float ReverbOutput(Reverb *reverb, const ReverbSide *side)
{
    static const float comb_volume[4] = { VOLUME(0x5000), VOLUME(0x4C00), VOLUME(0xB800), VOLUME(0xBC00) };
    static const float all_pass_volume[2] = { VOLUME(0x6000), VOLUME(0x5C00) };
    float output = 0;
    int i;

    for (i = 0; i < 4; i++)
        output += *Place(reverb, side->comb[i], ADVANCE_FRAMES) * comb_volume[i];
    for (i = 0; i < 2; i++) {
        float delayed = *Place(reverb, side->all_pass[i] - k_all_pass_delay[i], 0);

        output = DropTiny(output - delayed * all_pass_volume[i]);
        *Place(reverb, side->all_pass[i], 0) = output;
        output = output * all_pass_volume[i] + delayed;
    }
    return -output * DEPTH;
}

/* The same input goes to both sides, whose outputs differ. */
static void ReverbStep(Reverb *reverb, float input, float output[2])
{
    int i;

    input = Clamp(input);
    for (i = 0; i < 2; i++)
        Reflect(reverb, k_sides[i].same, k_sides[i].same_source, input);
    for (i = 0; i < 2; i++)
        Reflect(reverb, k_sides[i].crossed, k_sides[i].crossed_source, input);
    for (i = 0; i < 2; i++)
        output[i] = ReverbOutput(reverb, &k_sides[i]);
    reverb->step++;
}

/* ===== Sounds that are playing ===== */

#define BLOCK_FRAMES 240 /* 10 ms */
#define MAX_VOICES   64  /* as many as the game has */

/* shortcut: every sound echoes from the middle, not from its own side; pan the input if that is ever noticed. */
typedef struct EchoVoice {
    IDirectSoundBuffer *buffer; /* the game's own, which says how loud and high it plays and when it stops */
    WAVEFORMATEX format;
    double frame;
} EchoVoice;

static float FrameAt(const uint8_t *data, const WAVEFORMATEX *format, DWORD frame)
{
    const uint8_t *samples = data + frame * format->nBlockAlign;
    float sum = 0;
    int i;

    for (i = 0; i < format->nChannels; i++)
        sum += format->wBitsPerSample == 16 ? (float)((const int16_t *)samples)[i] / 32768.0f
                                            : (float)(samples[i] - 128) / 128.0f;
    return sum / format->nChannels;
}

/* Returns 0 when the sound has ended. */
static int AddSamples(EchoVoice *voice, const uint8_t *data, DWORD frames, float volume, double pace, int looping,
                      float mix[BLOCK_FRAMES])
{
    int i;

    for (i = 0; i < BLOCK_FRAMES; i++) {
        DWORD now, half_later;

        if (voice->frame >= frames) {
            if (!looping)
                return 0;
            voice->frame = fmod(voice->frame, frames);
        }
        /* Two readings per step take the edge off what is too high for ECHO_RATE. */
        now = (DWORD)voice->frame;
        half_later = (DWORD)(voice->frame + pace / 2) % frames;
        mix[i] += (FrameAt(data, &voice->format, now) + FrameAt(data, &voice->format, half_later)) * 0.5f * volume;
        voice->frame += pace;
    }
    return 1;
}

static int MixVoice(EchoVoice *voice, float mix[BLOCK_FRAMES])
{
    DWORD status, rate, size;
    LONG volume;
    void *data;
    int playing = 1;

    if (FAILED(IDirectSoundBuffer_GetStatus(voice->buffer, &status)) || !(status & DSBSTATUS_PLAYING))
        return 0;
    if (FAILED(IDirectSoundBuffer_GetVolume(voice->buffer, &volume)) ||
        FAILED(IDirectSoundBuffer_GetFrequency(voice->buffer, &rate)) ||
        FAILED(IDirectSoundBuffer_Lock(voice->buffer, 0, 0, &data, &size, NULL, NULL, DSBLOCK_ENTIREBUFFER)))
        return 0;
    if (size >= voice->format.nBlockAlign)
        playing = AddSamples(voice, data, size / voice->format.nBlockAlign, powf(10.0f, (float)volume / 2000.0f),
                             (double)rate / ECHO_RATE, (status & DSBSTATUS_LOOPING) != 0, mix);
    IDirectSoundBuffer_Unlock(voice->buffer, data, 0, NULL, 0);
    return playing;
}

/* ===== Output ===== */

#define FRAME_SIZE    4 /* stereo, 16 bits */
#define OUTPUT_FRAMES 4800
#define LEAD_FRAMES   ADVANCE_FRAMES /* how far the echo is written ahead of what is heard */
#define QUIET_BLOCKS  100
#define QUIET_LEVEL   (1.0f / 32768.0f)

static struct {
    CRITICAL_SECTION lock; /* for the voices */
    EchoVoice voices[MAX_VOICES];
    int voice_count;
    HANDLE wake;
    IDirectSoundBuffer *output;
    DWORD written; /* the frame after the last one written */
    int quiet_blocks;
    Reverb reverb;
} g_echo;

static void MixVoices(float mix[BLOCK_FRAMES])
{
    int i = 0;

    EnterCriticalSection(&g_echo.lock);
    if (g_echo.voice_count)
        g_echo.quiet_blocks = 0;
    while (i < g_echo.voice_count) {
        if (MixVoice(&g_echo.voices[i], mix)) {
            i++;
        } else {
            IDirectSoundBuffer_Release(g_echo.voices[i].buffer);
            g_echo.voices[i] = g_echo.voices[--g_echo.voice_count];
        }
    }
    LeaveCriticalSection(&g_echo.lock);
}

static void RenderBlock(int16_t block[BLOCK_FRAMES][2])
{
    float mix[BLOCK_FRAMES] = { 0 };
    float peak = 0;
    int i, side;

    MixVoices(mix);
    for (i = 0; i < BLOCK_FRAMES; i++) {
        float output[2];

        ReverbStep(&g_echo.reverb, mix[i], output);
        for (side = 0; side < 2; side++) {
            peak = fmaxf(peak, fabsf(output[side]));
            block[i][side] = (int16_t)(Clamp(output[side]) * 32767.0f);
        }
    }
    g_echo.quiet_blocks = peak < QUIET_LEVEL ? g_echo.quiet_blocks + 1 : 0;
}

static int WriteBlock(void)
{
    int16_t block[BLOCK_FRAMES][2];
    void *first, *second;
    DWORD first_size, second_size;
    HRESULT result = IDirectSoundBuffer_Lock(g_echo.output, g_echo.written * FRAME_SIZE, sizeof block, &first,
                                             &first_size, &second, &second_size, 0);

    if (result == DSERR_BUFFERLOST)
        IDirectSoundBuffer_Restore(g_echo.output);
    if (FAILED(result))
        return 0;
    RenderBlock(block);
    memcpy(first, block, first_size);
    if (second)
        memcpy(second, (const uint8_t *)block + first_size, second_size);
    IDirectSoundBuffer_Unlock(g_echo.output, first, first_size, second, second_size);
    g_echo.written = (g_echo.written + BLOCK_FRAMES) % OUTPUT_FRAMES;
    return 1;
}

static DWORD FramesBetween(DWORD from, DWORD to)
{
    return (to + OUTPUT_FRAMES - from) % OUTPUT_FRAMES;
}

/* Keeps the output buffer filled a little ahead of what is heard. */
static void FillOutput(void)
{
    DWORD play, write, reserved, ahead, wanted;

    if (FAILED(IDirectSoundBuffer_GetCurrentPosition(g_echo.output, &play, &write)))
        return;
    play /= FRAME_SIZE;
    write /= FRAME_SIZE;
    reserved = FramesBetween(play, write); /* no longer ours to write */
    ahead = FramesBetween(play, g_echo.written);
    if (ahead < reserved || ahead > OUTPUT_FRAMES / 2) { /* just started, or this thread came too late */
        g_echo.written = write;
        ahead = reserved;
    }
    wanted = reserved + 2 * BLOCK_FRAMES > LEAD_FRAMES ? reserved + 2 * BLOCK_FRAMES : LEAD_FRAMES;
    for (; ahead < wanted; ahead += BLOCK_FRAMES)
        if (!WriteBlock())
            return;
}

static void SilenceOutput(void)
{
    void *data;
    DWORD size;

    if (FAILED(IDirectSoundBuffer_Lock(g_echo.output, 0, 0, &data, &size, NULL, NULL, DSBLOCK_ENTIREBUFFER)))
        return;
    memset(data, 0, size);
    IDirectSoundBuffer_Unlock(g_echo.output, data, size, NULL, 0);
}

static DWORD WINAPI EchoThread(LPVOID unused)
{
    (void)unused;
    for (;;) {
        WaitForSingleObject(g_echo.wake, INFINITE);
        g_echo.quiet_blocks = 0;
        memset(&g_echo.reverb, 0, sizeof g_echo.reverb);
        SilenceOutput();
        IDirectSoundBuffer_Play(g_echo.output, 0, 0, DSBPLAY_LOOPING);
        while (g_echo.quiet_blocks < QUIET_BLOCKS) {
            FillOutput();
            Sleep(5);
        }
        IDirectSoundBuffer_Stop(g_echo.output);
    }
    return 0;
}

static int StartEcho(IDirectSound *device)
{
    WAVEFORMATEX format = { WAVE_FORMAT_PCM, 2, ECHO_RATE, ECHO_RATE * FRAME_SIZE, FRAME_SIZE, 16, 0 };
    DSBUFFERDESC description = { .dwSize = sizeof description,
                                 .dwFlags = DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_LOCSOFTWARE,
                                 .dwBufferBytes = OUTPUT_FRAMES * FRAME_SIZE,
                                 .lpwfxFormat = &format };
    HRESULT result = IDirectSound_CreateSoundBuffer(device, &description, &g_echo.output, NULL);
    HANDLE thread;

    if (FAILED(result)) {
        Log("echo: no sound buffer (%08lX)\n", (unsigned long)result);
        return 0;
    }
    InitializeCriticalSection(&g_echo.lock);
    g_echo.wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    thread = CreateThread(NULL, 0, EchoThread, NULL, 0, NULL);
    if (!g_echo.wake || !thread) {
        Log("echo: no thread\n");
        return 0;
    }
    SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL);
    CloseHandle(thread);
    Log("echo: started\n");
    return 1;
}

static void AddVoice(IDirectSoundBuffer *buffer)
{
    EchoVoice voice = { .buffer = buffer };

    if (FAILED(IDirectSoundBuffer_GetFormat(buffer, &voice.format, sizeof voice.format, NULL)) ||
        !voice.format.nBlockAlign || !voice.format.nChannels ||
        (voice.format.wBitsPerSample != 8 && voice.format.wBitsPerSample != 16))
        return;
    EnterCriticalSection(&g_echo.lock);
    if (g_echo.voice_count < MAX_VOICES) {
        IDirectSoundBuffer_AddRef(buffer);
        g_echo.voices[g_echo.voice_count++] = voice;
    }
    LeaveCriticalSection(&g_echo.lock);
    SetEvent(g_echo.wake);
}

/* ===== Hook ===== */

#define ADDR_START_VOICE 0x00697580

/* Set in the three levels where the original echoes; nothing in the game reads it. */
#define game_echo_wanted AT(const uint8_t, 0x0297395C)

typedef struct GameVoice {
    IDirectSoundBuffer *buffer;
    uint8_t unknown_4[48];
} GameVoice;
CHECK_SIZE(GameVoice, 52);

typedef struct SoundPlayer {
    uint8_t unknown_0[12];
    GameVoice voices[MAX_VOICES];
    uint8_t unknown_3340[12];
    IDirectSound *device;
} SoundPlayer;
CHECK_FIELD(SoundPlayer, device, 3352);

static int THISCALL StartVoice(SoundPlayer *player, int voice, int looping, float volume, int pitch)
{
    static enum { NOT_STARTED, STARTED, FAILED_TO_START } state;
    int result = THISCALL_FN(int, ADDR_START_VOICE, SoundPlayer *, int, int, float, int)(player, voice, looping,
                                                                                         volume, pitch);

    if (!game_echo_wanted || !player->device || !player->voices[voice].buffer)
        return result;
    if (state == NOT_STARTED)
        state = StartEcho(player->device) ? STARTED : FAILED_TO_START;
    if (state == STARTED)
        AddVoice(player->voices[voice].buffer);
    return result;
}

static const uintptr_t k_start_voice_calls[] = { 0x006980AF, 0x006981F2, 0x006983AF };

static const PatchEntry k_echo_patches[] = {
    { SITES(k_start_voice_calls), CALLS(ADDR_START_VOICE), CALL_TO(StartVoice) },
};

const Feature k_echo_feature = {
    .name = "echo",
    .setting = &g_settings.echo,
    PATCHES(k_echo_patches),
};
