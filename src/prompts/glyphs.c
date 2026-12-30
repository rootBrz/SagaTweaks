/* SPDX-License-Identifier: GPL-3.0-only */
#include "prompts/prompts.h"

#include "settings.h"
#include "support/image.h"
#include "support/log.h"

/* ===== Playstation glyphs ===== */

#define COPIED_ROWS 72 /* the face, shoulder and trigger buttons */
#define SAMPLES 3      /* per pixel and direction */

typedef enum Symbol { CROSS, CIRCLE, SQUARE, TRIANGLE } Symbol;

typedef struct Box {
    int x;
    int y;
    int width;
    int height;
} Box;

static uint8_t *PixelAt(uint8_t *atlas, int x, int y)
{
    return atlas + ((size_t)y * ATLAS_WIDTH + x) * 4;
}

/* --- Face buttons: a dark glossy disc with a colored symbol, in -1..1 --- */

static float DistanceToLine(float x, float y, float from_x, float from_y, float to_x, float to_y)
{
    float line_x = to_x - from_x;
    float line_y = to_y - from_y;
    float along = ((x - from_x) * line_x + (y - from_y) * line_y) / (line_x * line_x + line_y * line_y);
    float gap_x;
    float gap_y;

    if (along < 0)
        along = 0;
    else if (along > 1)
        along = 1;
    gap_x = from_x + along * line_x - x;
    gap_y = from_y + along * line_y - y;
    return sqrtf(gap_x * gap_x + gap_y * gap_y);
}

static int IsOnCross(float x, float y)
{
    float falling = DistanceToLine(x, y, -0.42f, -0.42f, 0.42f, 0.42f);
    float rising = DistanceToLine(x, y, -0.42f, 0.42f, 0.42f, -0.42f);

    return fminf(falling, rising) < 0.09f;
}

static int IsOnTriangle(float x, float y)
{
    float right = DistanceToLine(x, y, 0, -0.5f, 0.47f, 0.34f);
    float bottom = DistanceToLine(x, y, 0.47f, 0.34f, -0.47f, 0.34f);
    float left = DistanceToLine(x, y, -0.47f, 0.34f, 0, -0.5f);

    return fminf(fminf(right, bottom), left) < 0.085f;
}

static int IsOnSymbol(Symbol symbol, float x, float y)
{
    switch (symbol) {
    case CROSS:
        return IsOnCross(x, y);
    case CIRCLE:
        return fabsf(sqrtf(x * x + y * y) - 0.46f) < 0.085f;
    case SQUARE:
        return fabsf(fmaxf(fabsf(x), fabsf(y)) - 0.40f) < 0.085f;
    default:
        return IsOnTriangle(x, y);
    }
}

/* Adds one sample to the sums of red, green, blue and alpha. */
static void AddDiscSample(float sums[4], Symbol symbol, float x, float y)
{
    static const uint8_t symbol_colors[4][3] = {
        [CROSS] = { 120, 160, 235 },
        [CIRCLE] = { 240, 105, 105 },
        [SQUARE] = { 235, 160, 215 },
        [TRIANGLE] = { 90, 210, 175 },
    };
    float radius = sqrtf(x * x + y * y);
    float alpha = radius > 0.92f ? (0.97f - radius) / 0.05f : 1.0f;
    float light = 0.5f - y * 0.5f;
    float gray = 28 + 40 * light + (radius > 0.85f ? 40 : 0);
    int on_symbol;
    int channel;

    if (radius > 0.97f)
        return;
    on_symbol = IsOnSymbol(symbol, x, y);
    for (channel = 0; channel < 3; channel++)
        sums[channel] += (on_symbol ? symbol_colors[symbol][channel] : gray) * alpha;
    sums[3] += alpha;
}

static float SamplePlace(int pixel, int sample, int size)
{
    return ((pixel + (sample + 0.5f) / SAMPLES) / size) * 2 - 1;
}

static void DrawFacePixel(uint8_t *pixel, Symbol symbol, int x, int y, int size)
{
    float sums[4] = { 0, 0, 0, 0 };
    int sample_x;
    int sample_y;

    for (sample_y = 0; sample_y < SAMPLES; sample_y++)
        for (sample_x = 0; sample_x < SAMPLES; sample_x++)
            AddDiscSample(sums, symbol, SamplePlace(x, sample_x, size), SamplePlace(y, sample_y, size));
    if (sums[3] > 0.01f) {
        pixel[0] = (uint8_t)(sums[0] / sums[3]);
        pixel[1] = (uint8_t)(sums[1] / sums[3]);
        pixel[2] = (uint8_t)(sums[2] / sums[3]);
    }
    pixel[3] = (uint8_t)(sums[3] / (SAMPLES * SAMPLES) * 255.0f);
}

static void DrawFaceButton(uint8_t *atlas, int left, int top, Symbol symbol)
{
    int size = 28;
    int x;
    int y;

    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++)
            DrawFacePixel(PixelAt(atlas, left + x, top + y), symbol, x, y, size);
}

/* --- Shoulder buttons: the Xbox shape with another label --- */

enum { LETTER_COLUMNS = 5, LETTER_ROWS = 7, LETTER_WIDTH = 8, LETTER_HEIGHT = 11 };

static const char *const k_letter_l[LETTER_ROWS] = { "10000", "10000", "10000", "10000", "10000", "10000", "11111" };
static const char *const k_letter_r[LETTER_ROWS] = { "11110", "10001", "10001", "11110", "10100", "10010", "10001" };
static const char *const k_digit_1[LETTER_ROWS] = { "00100", "01100", "00100", "00100", "00100", "00100", "01110" };
static const char *const k_digit_2[LETTER_ROWS] = { "01110", "10001", "00001", "00010", "00100", "01000", "11111" };

/* Leaves pixels outside the button's shape alone. */
static void PaintGray(uint8_t *pixel, uint8_t gray)
{
    if (pixel[3] > 128)
        memset(pixel, gray, 3);
}

static void DrawLetter(uint8_t *atlas, int left, int top, const char *const letter[LETTER_ROWS])
{
    int x;
    int y;

    for (y = 0; y < LETTER_HEIGHT; y++)
        for (x = 0; x < LETTER_WIDTH; x++)
            if (letter[y * LETTER_ROWS / LETTER_HEIGHT][x * LETTER_COLUMNS / LETTER_WIDTH] == '1')
                PaintGray(PixelAt(atlas, left + x, top + y), 55);
}

static void Relabel(uint8_t *atlas, Box old_label, int middle_x, int middle_y, const char *const first[LETTER_ROWS],
                    const char *const second[LETTER_ROWS])
{
    int left = middle_x - LETTER_WIDTH;
    int top = middle_y - LETTER_HEIGHT / 2;
    int x;
    int y;

    for (y = 0; y < old_label.height; y++)
        for (x = 0; x < old_label.width; x++)
            PaintGray(PixelAt(atlas, old_label.x + x, old_label.y + y), 228);
    DrawLetter(atlas, left, top, first);
    DrawLetter(atlas, left + LETTER_WIDTH + 1, top, second);
}

void DrawPlayStationGlyphs(uint8_t *atlas)
{
    int top = PLAYSTATION_ROWS;

    memcpy(PixelAt(atlas, 0, top), atlas, (size_t)COPIED_ROWS * ATLAS_WIDTH * 4);
    DrawFaceButton(atlas, 4, top + 4, CROSS);
    DrawFaceButton(atlas, 40, top + 4, CIRCLE);
    DrawFaceButton(atlas, 76, top + 4, SQUARE);
    DrawFaceButton(atlas, 112, top + 4, TRIANGLE);
    Relabel(atlas, (Box){ 163, top + 7, 26, 16 }, 175, top + 14, k_letter_l, k_digit_1);
    Relabel(atlas, (Box){ 212, top + 7, 26, 16 }, 224, top + 14, k_letter_r, k_digit_1);
    Relabel(atlas, (Box){ 11, top + 53, 24, 16 }, 21, top + 61, k_letter_l, k_digit_2);
    Relabel(atlas, (Box){ 56, top + 54, 20, 14 }, 64, top + 62, k_letter_r, k_digit_2);
}

/* ===== Glyph atlas ===== */

static IDirect3DTexture9 *g_button_texture;
static IDirect3DTexture9 *g_atlas;
static int g_in_use;

void NoticeButtonTexture(IDirect3DTexture9 *texture, UINT width, UINT height, D3DFORMAT format)
{
    if (!g_button_texture && width == ATLAS_WIDTH && height == STOCK_ATLAS_HEIGHT && format == D3DFMT_DXT5)
        g_button_texture = texture;
}

int HaveButtonTexture(void)
{
    return g_button_texture != NULL;
}

void UseGlyphAtlas(void)
{
    g_in_use = 1;
}

int GlyphAtlasInUse(void)
{
    return g_in_use;
}

IDirect3DBaseTexture9 *ButtonTextureFor(IDirect3DBaseTexture9 *texture)
{
    if (g_in_use && texture && texture == (IDirect3DBaseTexture9 *)g_button_texture)
        return (IDirect3DBaseTexture9 *)g_atlas;
    return texture;
}

static int ReadStockGlyphs(uint8_t *rgba)
{
    D3DLOCKED_RECT locked;

    if (FAILED(IDirect3DTexture9_LockRect(g_button_texture, 0, &locked, NULL, D3DLOCK_READONLY)))
        return 0;
    DecodeDxt(locked.pBits, locked.Pitch, DXT5, ATLAS_WIDTH, STOCK_ATLAS_HEIGHT, rgba);
    IDirect3DTexture9_UnlockRect(g_button_texture, 0);
    return 1;
}

static IDirect3DTexture9 *CreateAtlasTexture(IDirect3DDevice9 *device, const uint8_t *rgba)
{
    IDirect3DTexture9 *texture = NULL;
    D3DLOCKED_RECT locked;
    int y;

    if (FAILED(IDirect3DDevice9_CreateTexture(device, ATLAS_WIDTH, ATLAS_HEIGHT, 1, 0, D3DFMT_A8R8G8B8,
                                              D3DPOOL_MANAGED, &texture, NULL)))
        return NULL;
    if (FAILED(IDirect3DTexture9_LockRect(texture, 0, &locked, NULL, 0))) {
        IDirect3DTexture9_Release(texture);
        return NULL;
    }
    for (y = 0; y < ATLAS_HEIGHT; y++)
        SwapRedAndBlue(rgba + (size_t)y * ATLAS_WIDTH * 4, (uint8_t *)locked.pBits + y * locked.Pitch, ATLAS_WIDTH);
    IDirect3DTexture9_UnlockRect(texture, 0);
    return texture;
}

int BuildGlyphAtlas(IDirect3DDevice9 *device)
{
    uint8_t *rgba = calloc((size_t)ATLAS_WIDTH * ATLAS_HEIGHT, 4);

    if (!rgba)
        return 0;
    if (ReadStockGlyphs(rgba)) {
        DrawPlayStationGlyphs(rgba);
        g_atlas = CreateAtlasTexture(device, rgba);
    }
    if (g_atlas) {
        Log("combined button atlas built\n");
        if (g_settings.dump_textures)
            WriteTga("ps_buttons.tga", ATLAS_WIDTH, ATLAS_HEIGHT, rgba);
    }
    free(rgba);
    return g_atlas != NULL;
}
