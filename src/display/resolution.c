/* SPDX-License-Identifier: GPL-3.0-only */
#include "display/display.h"

#include "game/device.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Render scale ===== */

/* Copies the video mode's width and height (eax) into the present parameters. */
#define ADDR_SIZE_COPY     0x006E3AD7
#define ADDR_SIZE_COPY_END 0x006E3AE8
#define SIZE_COPY_SIZE     17

#define ADDR_FIND_MODE_CALL   0x006E3FC7
#define ADDR_SAVE_WIDTH_CALL  0x006E409A
#define ADDR_SAVE_HEIGHT_CALL 0x006E40AB

/* The size before and after scaling; 0 = not scaled. */
static ScreenSize g_plain;
static ScreenSize g_scaled;

static int ScaledSide(int side, double scale)
{
    return (int)(side * scale + 0.5) & ~1;
}

/* The game does not survive a failed device reset: stay within what the GPU supports. */
void __cdecl ScaleBackbuffer(const GraphicsDevice *device, ScreenSize *size)
{
    double scale = g_settings.render_scale;
    D3DCAPS9 limits;

    g_scaled.width = 0;
    g_scaled.height = 0;
    if (scale == 1.0 || !device->windowed)
        return;
    if (FAILED(IDirect3D9_GetDeviceCaps(game_device.d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &limits)))
        return;
    g_plain = *size;
    if (size->width * scale > limits.MaxTextureWidth)
        scale = (double)limits.MaxTextureWidth / size->width;
    if (size->height * scale > limits.MaxTextureHeight)
        scale = (double)limits.MaxTextureHeight / size->height;
    size->width = ScaledSide(size->width, scale);
    size->height = ScaledSide(size->height, scale);
    g_scaled = *size;
}

/* The jz that follows still needs the flags. */
ASM_STUB(CopyBackbufferSize,
    "pushfl\n"
    "movl (%eax), %ecx\n"
    "movl 4(%eax), %edx\n"
    "pushl %eax\n"
    "pushl %edx\n"
    "pushl %ecx\n"
    "pushl %esp\n"
    "pushl %esi\n"
    "call _ScaleBackbuffer\n"
    "addl $8, %esp\n"
    "popl %ecx\n"
    "popl %edx\n"
    "popl %eax\n"
    "movl %ecx, 0x138(%esi)\n"
    "movl %edx, 0x13C(%esi)\n"
    "popfl\n"
    RETURN_TO(ADDR_SIZE_COPY_END)
);

/* The game takes the backbuffer's size for the window's: it looks up the video mode for it and saves it. */
static int PlainWidth(int width)
{
    return g_scaled.width && width == g_scaled.width ? g_plain.width : width;
}

static int PlainHeight(int height)
{
    return g_scaled.height && height == g_scaled.height ? g_plain.height : height;
}

static int THISCALL FindMode(GraphicsDevice *device, int width, int height, int refresh_rate)
{
    return GameFindMode(device, PlainWidth(width), PlainHeight(height), refresh_rate);
}

static void THISCALL SaveWidth(void *settings, int width)
{
    GameSaveWidth(settings, PlainWidth(width));
}

static void THISCALL SaveHeight(void *settings, int height)
{
    GameSaveHeight(settings, PlainHeight(height));
}

void SetRenderScale(double scale)
{
    g_settings.render_scale = scale;
    if (!FullscreenAllowed() && g_settings.window_mode == WINDOW_FULLSCREEN) {
        g_settings.window_mode = WINDOW_BORDERLESS;
        SaveSetting("WindowMode", g_settings.window_mode);
    }
    ApplyWindowMode();
}

static const PatchEntry k_render_scale_patches[] = {
    { SITE(ADDR_SIZE_COPY), HOLDS(0x8B, 0x08, 0x89, 0x8E, 0x38, 0x01, 0x00, 0x00, 0x8B, 0x50, 0x04, 0x89, 0x96, 0x3C,
            0x01, 0x00, 0x00),
      JUMP_OVER(CopyBackbufferSize, SIZE_COPY_SIZE) },
    { SITE(ADDR_FIND_MODE_CALL), CALLS(ADDR_FIND_MODE), CALL_TO(FindMode) },
    { SITE(ADDR_SAVE_WIDTH_CALL), CALLS(ADDR_SAVE_WIDTH), CALL_TO(SaveWidth) },
    { SITE(ADDR_SAVE_HEIGHT_CALL), CALLS(ADDR_SAVE_HEIGHT), CALL_TO(SaveHeight) },
};

const Feature k_render_scale_feature = {
    .name = "render scale",
    PATCHES(k_render_scale_patches),
};

/* ===== Effects quality ===== */

/* The screen copy that refraction and shadows use is never larger than this, whatever the resolution. */
#define SCREEN_COPY_LIMIT 0x200
static const uintptr_t k_screen_copy_limits[] = {
    0x00605EF8, 0x00605F0A, 0x00605F14, 0x00605F26, 0x00605F43, 0x00605F4C, 0x00605F62, 0x00605F6B,
    0x005FB456, 0x005FB461, 0x005FB46B, 0x005FB47A, 0x005FB4A2, 0x005FB4AB, 0x005FB4C2, 0x005FB4CB,
};

#define ADDR_SHADOW_MAP_WIDTH  0x005C8FCF
#define ADDR_SHADOW_MAP_HEIGHT 0x005C8FCA
#define SHADOW_MAP_WIDTH  0x280
#define SHADOW_MAP_HEIGHT 0x800

/* mov eax, [edx+5110h]; fld [eax+20h] */
#define ADDR_LOAD_SHADOW_DISTANCE 0x00596E67
#define LOAD_SHADOW_DISTANCE_SIZE 9

__attribute__((used)) static float g_shadow_distance_scale = 2.0f;

ASM_STUB(LoadShadowDistance,
    "movl 0x5110(%edx), %eax\n"
    "flds 0x20(%eax)\n"
    "fmuls _g_shadow_distance_scale\n"
    "ret\n"
);

static uint32_t g_screen_copy_limit;
static uint32_t g_shadow_map_width;
static uint32_t g_shadow_map_height;

static int ScaleEffects(void)
{
    uint32_t quality = (uint32_t)g_settings.effects_quality;

    g_screen_copy_limit = SCREEN_COPY_LIMIT * quality;
    g_shadow_map_width = SHADOW_MAP_WIDTH * quality;
    g_shadow_map_height = SHADOW_MAP_HEIGHT * quality;
    return quality != 1;
}

static const PatchEntry k_effects_quality_patches[] = {
    { SITES(k_screen_copy_limits), HOLDS_VALUE(SCREEN_COPY_LIMIT),
      DATA(&g_screen_copy_limit, sizeof g_screen_copy_limit) },
    { SITE(ADDR_SHADOW_MAP_WIDTH), HOLDS_VALUE(SHADOW_MAP_WIDTH),
      DATA(&g_shadow_map_width, sizeof g_shadow_map_width) },
    { SITE(ADDR_SHADOW_MAP_HEIGHT), HOLDS_VALUE(SHADOW_MAP_HEIGHT),
      DATA(&g_shadow_map_height, sizeof g_shadow_map_height) },
    { SITE(ADDR_LOAD_SHADOW_DISTANCE), HOLDS(0x8B, 0x82, 0x10, 0x51, 0x00, 0x00, 0xD9, 0x40, 0x20),
      CALL_OVER(LoadShadowDistance, LOAD_SHADOW_DISTANCE_SIZE) },
};

const Feature k_effects_quality_feature = {
    .name = "effects quality",
    PATCHES(k_effects_quality_patches),
    .prepare = ScaleEffects,
};
