/* SPDX-License-Identifier: GPL-3.0-only */
#include "menus/menus.h"

#include "display/display.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_UPDATE          0x0050EF80
#define UPDATE_HEAD          8
#define ADDR_BEFORE_BACK_ROW 0x005120E6 /* mov ecx, ADDR_DEVICE */
#define ADDR_DEVICE          0x029765C8
#define ADDR_ASPECT_ROW_CALL 0x00512033

#define game_toggle            AT(int, 0x00921D14)
#define game_toggle_changeable AT(uint8_t, 0x008264C9)

#define TOGGLE_ROW_WITHOUT_ASPECT 2
#define STOCK_BACK_ROW 4

/* Counted from the first of them. */
enum { RENDER_SCALE_ROW, WINDOW_MODE_ROW, VSYNC_ROW, EFFECTS_QUALITY_ROW, BACK_ROW };

static const double k_scales[] = { 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 3.0 };

static MenuUpdateFn g_stock_update;

/* The Aspect row is hidden while the layout follows the screen: there is nothing left to choose. */
static int __cdecl DrawAspectRow(Menu *menu, const char *text, int alpha)
{
    return g_settings.fix_aspect ? 0 : GameMenuRow(menu, text, alpha);
}

static int FirstAddedRow(void)
{
    return g_settings.fix_aspect ? 3 : 4;
}

void __cdecl DrawAddedRows(Menu *menu)
{
    char text[48];

    snprintf(text, sizeof text, "Render Scale: %d%%", (int)(g_settings.render_scale * 100.0 + 0.5));
    GameMenuRow(menu, text, game_menu_alpha);
    snprintf(text, sizeof text, "Window Mode: %s", WindowModeName(g_settings.window_mode));
    GameMenuRow(menu, text, game_menu_alpha);
    snprintf(text, sizeof text, "VSync: %s", g_settings.vsync ? "On" : "Off");
    GameMenuRow(menu, text, game_menu_alpha);
    snprintf(text, sizeof text, "Effects Quality (restart): %dx", g_settings.effects_quality);
    GameMenuRow(menu, text, game_menu_alpha);
}

ASM_STUB(DrawAddedRowsStub,
    "pushl %edi\n"
    "call _DrawAddedRows\n"
    "addl $4, %esp\n"
    "movl $" ASM_VALUE(ADDR_DEVICE) ", %ecx\n"
    "ret\n"
);

static int NearestScale(void)
{
    int nearest = 0;
    int i;

    for (i = 1; i < COUNT(k_scales); i++)
        if (fabs(k_scales[i] - g_settings.render_scale) < fabs(k_scales[nearest] - g_settings.render_scale))
            nearest = i;
    return nearest;
}

static void StepRenderScale(int step)
{
    double scale = k_scales[(NearestScale() + step + COUNT(k_scales)) % COUNT(k_scales)];
    char text[16];

    snprintf(text, sizeof text, "%.2f", scale);
    SaveSettingText("RenderScale", text);
    SetRenderScale(scale);
    Log("render scale changed from the menu\n");
}

static void StepWindowMode(int step)
{
    g_settings.window_mode = NextWindowMode(g_settings.window_mode, step);
    SaveSetting("WindowMode", g_settings.window_mode);
    ApplyWindowMode();
}

static void ToggleVsync(void)
{
    g_settings.vsync = !g_settings.vsync;
    SaveSetting("VSync", g_settings.vsync);
    ApplyWindowMode();
}

/* 1, 2, 4 */
static void StepEffectsQuality(int step)
{
    int quality = g_settings.effects_quality;

    if (step > 0)
        quality = quality == 4 ? 1 : quality * 2;
    else
        quality = quality == 1 ? 4 : quality / 2;
    g_settings.effects_quality = quality;
    SaveSetting("EffectsQuality", quality);
}

static void StepAddedRow(int row, int step)
{
    if (row == RENDER_SCALE_ROW)
        StepRenderScale(step);
    else if (row == WINDOW_MODE_ROW)
        StepWindowMode(step);
    else if (row == VSYNC_ROW)
        ToggleVsync();
    else
        StepEffectsQuality(step);
    PlaySelectSound();
}

/* What the game does for this row at its own place. */
static void UpdateToggle(const Menu *menu)
{
    if (!IsPressed(menu))
        return;
    if (!game_toggle_changeable) {
        game_menu_sound = game_sound_error;
        return;
    }
    PlaySelectSound();
    game_toggle = 1 - game_toggle;
}

static int UpdateBackRow(Menu *menu)
{
    int16_t row = menu->row;
    int result;

    menu->row = STOCK_BACK_ROW;
    result = g_stock_update(menu);
    if (menu->row == STOCK_BACK_ROW)
        menu->row = row;
    return result;
}

static int __cdecl UpdateVideoPage(Menu *menu)
{
    int added_row = menu->row - FirstAddedRow();
    int step = MenuStep(menu);

    if (menu->back)
        return g_stock_update(menu);
    if (g_settings.fix_aspect && menu->row == TOGGLE_ROW_WITHOUT_ASPECT) {
        UpdateToggle(menu);
        return 0;
    }
    if (added_row == BACK_ROW)
        return UpdateBackRow(menu);
    if (added_row < 0 || added_row > BACK_ROW)
        return g_stock_update(menu);
    if (step)
        StepAddedRow(added_row, step);
    return 0;
}

int VideoPageReady(void)
{
    return IsCall(ADDR_ASPECT_ROW_CALL) && SITE_HOLDS(ADDR_BEFORE_BACK_ROW, 0xB9, 0xC8, 0x65, 0x97, 0x02) &&
           SITE_HOLDS(ADDR_UPDATE, 0x8B, 0x44, 0x24, 0x04, 0x83, 0x78, 0x68, 0x00);
}

void VideoPageInstall(void)
{
    PatchGroup group = { .name = "Video Settings page" };

    PatchCall(&group, ADDR_BEFORE_BACK_ROW, DrawAddedRowsStub);
    HookFunction(&group, ADDR_UPDATE, UpdateVideoPage, UPDATE_HEAD, &g_stock_update);
    PatchCall(&group, ADDR_ASPECT_ROW_CALL, DrawAspectRow);
    FinishPatches(&group);
}
