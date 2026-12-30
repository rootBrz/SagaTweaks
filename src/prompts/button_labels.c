/* SPDX-License-Identifier: GPL-3.0-only */
#include "prompts/prompts.h"

#include <mmsystem.h>

#include "game/controls.h"
#include "game/device.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Button font ===== */

typedef struct Glyph {
    float x;
    float y;
    float width;
} Glyph;

typedef struct GlyphCode {
    uint16_t character;
    uint16_t glyph;
} GlyphCode;
CHECK_SIZE(GlyphCode, 4);

typedef struct FontMaterial {
    uint8_t unknown_0[116];
    int16_t texture_id; /* from 1 */
} FontMaterial;
CHECK_FIELD(FontMaterial, texture_id, 116);

typedef struct Font {
    uint8_t unknown_0[16];
    int code_count;
    uint8_t unknown_20[32];
    Glyph *glyphs;
    GlyphCode *codes; /* sorted by character */
    uint8_t unknown_60[4];
    const FontMaterial *material;
} Font;
CHECK_FIELD(Font, code_count, 0x10);
CHECK_FIELD(Font, glyphs, 0x34);
CHECK_FIELD(Font, codes, 0x38);
CHECK_FIELD(Font, material, 64);

#define game_button_font   AT(Font *, 0x00921EA4)
#define game_texture_sizes AT(ScreenSize **, 0x0097157C)

/* cmp bl, 0B1h: the lowest second byte of a button character (U+0531 is D4 B1), when drawing and when measuring. */
#define ADDR_LOWEST_BYTE_DRAW    0x0050CA02
#define ADDR_LOWEST_BYTE_MEASURE 0x0050CEFE

#define STOCK_GLYPHS 17 /* the space and U+0531..U+053F, and one spare */
#define LAST_STOCK_CODE 15
#define LAST_STOCK_CHARACTER 0x53F
#define NO_CHARACTER 0xFFFF
#define FIRST_NEW_CHARACTER 0x521

/* As in the Xbox rows: cross, circle, square, triangle, L1, R1, L2, R2. */
static const Glyph k_new_glyphs[] = {
    { 4, 0, 28 },   { 40, 0, 28 },  { 76, 0, 28 }, { 112, 0, 28 },
    { 145, 0, 51 }, { 204, 0, 51 }, { 7, 36, 30 }, { 50, 36, 29 },
};
#define NEW_GLYPHS COUNT(k_new_glyphs)

int ButtonFontLoaded(void)
{
    return game_button_font != NULL;
}

static ScreenSize *TextureSizeOf(const Font *font)
{
    int id = font->material->texture_id;

    return id > 0 && id <= 4096 ? game_texture_sizes[id - 1] : NULL;
}

static int IsKnownLayout(const Font *font, const ScreenSize *texture)
{
    if (!texture || texture->width != ATLAS_WIDTH || texture->height != STOCK_ATLAS_HEIGHT)
        return 0;
    if (!font->glyphs || !font->codes || font->code_count < 1 + LAST_STOCK_CODE + NEW_GLYPHS)
        return 0;
    return font->codes[LAST_STOCK_CODE].character == LAST_STOCK_CHARACTER &&
           font->codes[LAST_STOCK_CODE + 1].character == NO_CHARACTER &&
           font->codes[LAST_STOCK_CODE + 1].glyph == NO_CHARACTER;
}

static Glyph *CopyWithNewGlyphs(const Glyph *stock)
{
    Glyph *glyphs = calloc(STOCK_GLYPHS + NEW_GLYPHS, sizeof *glyphs);
    int i;

    if (!glyphs)
        return NULL;
    memcpy(glyphs, stock, STOCK_GLYPHS * sizeof *glyphs);
    for (i = 0; i < NEW_GLYPHS; i++) {
        glyphs[STOCK_GLYPHS + i] = k_new_glyphs[i];
        glyphs[STOCK_GLYPHS + i].y += PLAYSTATION_ROWS;
    }
    return glyphs;
}

/* In front of U+0531, behind the first entry. */
static void InsertCodes(GlyphCode *codes)
{
    int i;

    memmove(codes + 1 + NEW_GLYPHS, codes + 1, LAST_STOCK_CODE * sizeof *codes);
    for (i = 0; i < NEW_GLYPHS; i++) {
        codes[1 + i].character = (uint16_t)(FIRST_NEW_CHARACTER + i);
        codes[1 + i].glyph = (uint16_t)(STOCK_GLYPHS + i);
    }
}

int AddPlayStationGlyphs(void)
{
    static const uint8_t new_lowest_byte = 0xA1;
    PatchGroup group = { .name = "PlayStation button characters" };
    Font *font = game_button_font;
    ScreenSize *texture = TextureSizeOf(font);
    Glyph *glyphs;

    if (!IsKnownLayout(font, texture))
        return 0;
    if (!SITE_HOLDS(ADDR_LOWEST_BYTE_DRAW, 0xB1) || !SITE_HOLDS(ADDR_LOWEST_BYTE_MEASURE, 0xB1)) {
        LogChangedSite(group.name);
        return 0;
    }
    glyphs = CopyWithNewGlyphs(font->glyphs);
    if (!glyphs)
        return 0;
    InsertCodes(font->codes);
    PatchBytes(&group, ADDR_LOWEST_BYTE_DRAW, &new_lowest_byte, 1);
    PatchBytes(&group, ADDR_LOWEST_BYTE_MEASURE, &new_lowest_byte, 1);
    font->glyphs = glyphs;
    texture->height = ATLAS_HEIGHT;
    FinishPatches(&group);
    return 1;
}

/* ===== Button labels ===== */

/* Builds the label of one input of a device: sub esp, 2Ch; mov eax, [829570h] */
#define ADDR_BUILD_LABEL      0x006D87F0
#define ADDR_BUILD_LABEL_BODY 0x006D87F8
#define ADDR_BUILD_LABEL_LOAD 0x00829570
#define BUILD_LABEL_HEAD      8

#define PAD_BUTTONS 12
#define FIRST_DPAD_BUTTON 128
#define DPAD_BUTTONS 4
#define SONY_VENDOR 0x054C

#define game_button_texts ARRAY_AT(const char *, 0x008015F8)
#define game_dpad_texts   ARRAY_AT(const char *, 0x00801628)

typedef void (__cdecl *ButtonTextFn)(unsigned button, char *text);
#define ADDR_STOCK_BUTTON_TEXT 0x0050C140
#define game_button_text_callback AT(ButtonTextFn, 0x029755D8)

/* U+0521..U+0528, see button_font.c. */
static const char *const k_playstation_texts[PAD_BUTTONS] = {
    "\xD4\xA1", "\xD4\xA2", "\xD4\xA3", "\xD4\xA4", "\xD4\xA5", "\xD4\xA6", NULL, NULL, NULL, NULL,
    "\xD4\xA8", "\xD4\xA7",
};

__attribute__((used)) static int g_label_device;
static int g_is_sony[DEVICE_COUNT];

static int PlayerOf(int device)
{
    int player = 0;
    int i;

    for (i = 0; i < 2; i++)
        if (game_slots[i].assigned && game_slots[i].device == device)
            player = i;
    return player;
}

static int ShowsPlayStation(int device)
{
    int style = g_settings.prompt_style[PlayerOf(device)];

    if (style != PROMPTS_AUTO)
        return style == PROMPTS_PLAYSTATION;
    return IsGamepad(device) && g_is_sony[device];
}

static const char *TextOf(unsigned button)
{
    if (button >= FIRST_DPAD_BUTTON && button < FIRST_DPAD_BUTTON + DPAD_BUTTONS)
        return game_dpad_texts[button - FIRST_DPAD_BUTTON];
    if (button >= PAD_BUTTONS)
        return NULL;
    if (GlyphAtlasInUse() && k_playstation_texts[button] && ShowsPlayStation(g_label_device))
        return k_playstation_texts[button];
    return game_button_texts[button];
}

static void __cdecl WriteButtonText(unsigned button, char *text)
{
    const char *glyph = TextOf(button);

    strcpy(text, glyph ? glyph : "");
}

/* The callback above is not told the device. */
ASM_STUB(BuildLabelStub,
    "movl 4(%esp), %eax\n"
    "movl %eax, _g_label_device\n"
    "subl $0x2C, %esp\n"
    "movl " ASM_VALUE(ADDR_BUILD_LABEL_LOAD) ", %eax\n"
    RETURN_TO(ADDR_BUILD_LABEL_BODY)
);

typedef MMRESULT (WINAPI *JoyGetDevCapsFn)(UINT_PTR joystick, JOYCAPSA *caps, UINT size);

static JoyGetDevCapsFn LoadJoyGetDevCaps(void)
{
    HMODULE winmm = LoadLibraryA("winmm.dll");

    return winmm ? (JoyGetDevCapsFn)(void *)GetProcAddress(winmm, "joyGetDevCapsA") : NULL;
}

/* Steam Input hides a pad's real vendor. */
static int IsSonyPad(int joystick)
{
    static JoyGetDevCapsFn get_caps;
    static int loaded;
    JOYCAPSA caps;

    if (!loaded)
        get_caps = LoadJoyGetDevCaps();
    loaded = 1;
    memset(&caps, 0, sizeof caps);
    return get_caps && get_caps((UINT_PTR)joystick, &caps, sizeof caps) == JOYERR_NOERROR && caps.wMid == SONY_VENDOR;
}

static void WatchPads(void)
{
    static int was_connected[DEVICE_COUNT];
    int i;

    for (i = 0; i < DEVICE_COUNT; i++) {
        int connected = game_device_records[i].connected != 0;

        if (!connected)
            g_is_sony[i] = 0;
        else if (!was_connected[i])
            g_is_sony[i] = IsSonyPad(i);
        was_connected[i] = connected;
    }
}

static void AddGlyphs(void)
{
    if (!BuildGlyphAtlas(game_device.device) || !AddPlayStationGlyphs()) {
        Log("button atlas not patched\n");
        return;
    }
    UseGlyphAtlas();
    if ((uintptr_t)game_button_text_callback == ADDR_STOCK_BUTTON_TEXT)
        game_button_text_callback = WriteButtonText;
}

void ButtonLabelsFrame(void)
{
    static int tried;

    WatchPads();
    if (tried || !g_settings.prompt_glyphs)
        return;
    if (!game_device.device || !HaveButtonTexture() || !ButtonFontLoaded())
        return;
    tried = 1;
    AddGlyphs();
}

int ButtonLabelsReady(void)
{
    return SITE_HOLDS(ADDR_BUILD_LABEL, 0x83, 0xEC, 0x2C, 0xA1, 0x70, 0x95, 0x82, 0x00);
}

void ButtonLabelsInstall(void)
{
    PatchGroup group = { .name = "button labels" };

    PatchJump(&group, ADDR_BUILD_LABEL, BuildLabelStub, BUILD_LABEL_HEAD);
    FinishPatches(&group);
}
