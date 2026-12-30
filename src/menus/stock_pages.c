/* SPDX-License-Identifier: GPL-3.0-only */
#include "menus/menus.h"

#include "mods/mods.h"
#include "settings.h"
#include "support/patch.h"

/* ===== Main menu ===== */

#define ADDR_MAIN_UPDATE     0x00494E20
#define MAIN_UPDATE_HEAD     6
#define ADDR_MAIN_QUIT_CALL  0x00495274
#define ADDR_PAUSE_UPDATE    0x00495900
#define PAUSE_UPDATE_HEAD    5
static const uintptr_t k_pause_quit_calls[] = { 0x00495CD3, 0x00495CF3, 0x00495D13 };

#define MAIN_STOCK_QUIT_ROW 6

/* options_page.c hides three rows of the pause menu after this many. */
#define PAUSE_ROWS_BEFORE_HIDDEN 2
#define PAUSE_HIDDEN_ROWS 3

static MenuUpdateFn g_stock_main_update;
static MenuUpdateFn g_stock_pause_update;

/* Taken while drawing: the pause menu's Drop Out row comes and goes with the second player. */
static int g_tweaks_row = -1;

static int ModsRow(void)
{
    return g_tweaks_row + 1;
}

static int QuitRow(void)
{
    return ModCount() > 0 ? g_tweaks_row + 2 : g_tweaks_row + 1;
}

/* Quit has just been drawn: it is the last row. */
static void FitCursorRange(Menu *menu)
{
    int last = menu->rows_drawn - 1;

    menu->last_row = (int16_t)last;
    if (menu->row > last)
        SetMenuRow(menu, last);
}

static int __cdecl DrawMainQuitRow(Menu *menu, const char *quit_text, int alpha)
{
    int result;

    g_tweaks_row = menu->rows_drawn;
    GameMenuRow(menu, "Tweaks", alpha);
    if (ModCount() > 0)
        GameMenuRow(menu, "Mods", alpha);
    result = GameMenuRow(menu, quit_text, alpha);
    FitCursorRange(menu);
    return result;
}

static int __cdecl DrawPauseQuitRow(Menu *menu, const char *quit_text)
{
    int result;

    g_tweaks_row = menu->rows_drawn;
    GamePauseRow(menu, "Tweaks");
    if (ModCount() > 0)
        GamePauseRow(menu, "Mods");
    result = GamePauseRow(menu, quit_text);
    FitCursorRange(menu);
    return result;
}

static int OpenAddedRow(const Menu *menu)
{
    if (g_tweaks_row <= 0 || !menu->select || menu->back)
        return 0;
    if (menu->row == g_tweaks_row) {
        OpenTweaksPage();
        return 1;
    }
    if (ModCount() > 0 && menu->row == ModsRow()) {
        OpenModsPage();
        return 1;
    }
    return 0;
}

static int IsOnQuit(const Menu *menu)
{
    return g_tweaks_row > 0 && menu->row == QuitRow();
}

static int __cdecl UpdateMainMenu(Menu *menu)
{
    if (OpenAddedRow(menu))
        return 0;
    if (IsOnQuit(menu))
        return UpdateAsRow(menu, g_stock_main_update, MAIN_STOCK_QUIT_ROW);
    return g_stock_main_update(menu);
}

static int __cdecl UpdatePauseMenu(Menu *menu)
{
    if (OpenAddedRow(menu))
        return 0;
    if (menu->row >= PAUSE_ROWS_BEFORE_HIDDEN && menu->row < g_tweaks_row)
        return UpdateAsRow(menu, g_stock_pause_update, menu->row + PAUSE_HIDDEN_ROWS);
    if (IsOnQuit(menu))
        return UpdateAsRow(menu, g_stock_pause_update, g_tweaks_row + PAUSE_HIDDEN_ROWS);
    return g_stock_pause_update(menu);
}

int MainMenuReady(void)
{
    int i;

    for (i = 0; i < COUNT(k_pause_quit_calls); i++)
        if (!IsCall(k_pause_quit_calls[i]))
            return 0;
    return IsCall(ADDR_MAIN_QUIT_CALL) && SITE_HOLDS(ADDR_MAIN_UPDATE, 0x51, 0xA1, 0x94, 0x64, 0x82, 0x00) &&
           SITE_HOLDS(ADDR_PAUSE_UPDATE, 0xA1, 0x94, 0x64, 0x82, 0x00);
}

void MainMenuInstall(void)
{
    PatchGroup group = { .name = "Tweaks and Mods rows" };

    HookFunction(&group, ADDR_MAIN_UPDATE, UpdateMainMenu, MAIN_UPDATE_HEAD, &g_stock_main_update);
    HookFunction(&group, ADDR_PAUSE_UPDATE, UpdatePauseMenu, PAUSE_UPDATE_HEAD, &g_stock_pause_update);
    PatchCall(&group, ADDR_MAIN_QUIT_CALL, DrawMainQuitRow);
    PatchCalls(&group, k_pause_quit_calls, COUNT(k_pause_quit_calls), DrawPauseQuitRow);
    FinishPatches(&group);
}

/* ===== Options page ===== */

#define ADDR_OPTIONS_UPDATE        0x00494300
#define OPTIONS_UPDATE_HEAD        6
#define ADDR_BACK_ROW_CALL 0x004947A0

/* Control Setup, Video Settings and Effects Settings, which move here. */
static const uintptr_t k_main_menu_row_calls[] = { 0x00495218, 0x00495236, 0x00495255 };
static const uintptr_t k_pause_menu_row_calls[] = { 0x00495BC0, 0x00495BDD, 0x00495BFB };

enum { CONTROL_ROW = 2, VIDEO_ROW, EFFECTS_ROW, BACK_ROW };
#define STOCK_BACK_ROW 2

static MenuUpdateFn g_stock_options_update;

static int __cdecl HideMainMenuRow(Menu *menu, const char *text, int alpha)
{
    (void)menu;
    (void)text;
    (void)alpha;
    return 0;
}

static int __cdecl HidePauseMenuRow(Menu *menu, const char *text)
{
    (void)menu;
    (void)text;
    return 0;
}

static int __cdecl DrawAddedAndBackRow(Menu *menu, const char *back_text)
{
    GamePauseRow(menu, "Control Setup");
    GamePauseRow(menu, "Video Settings");
    GamePauseRow(menu, "Effects Settings");
    return GamePauseRow(menu, back_text);
}

static void OpenSettings(int row)
{
    PlaySelectSound();
    if (row == CONTROL_ROW)
        GameMenuOpen(MENU_CONTROL_SETUP);
    else if (row == VIDEO_ROW)
        GameMenuOpen(MENU_VIDEO);
    else
        GameMenuOpen(MENU_EFFECTS);
}

static int __cdecl UpdateOptionsPage(Menu *menu)
{
    if (menu->back || menu->row < CONTROL_ROW || menu->row > BACK_ROW)
        return g_stock_options_update(menu);
    if (menu->row == BACK_ROW)
        return UpdateAsRow(menu, g_stock_options_update, STOCK_BACK_ROW);
    if (menu->select)
        OpenSettings(menu->row);
    return 0;
}

int OptionsPageReady(void)
{
    int i;

    for (i = 0; i < COUNT(k_main_menu_row_calls); i++)
        if (!IsCall(k_main_menu_row_calls[i]) || !IsCall(k_pause_menu_row_calls[i]))
            return 0;
    return IsCall(ADDR_BACK_ROW_CALL) && SITE_HOLDS(ADDR_OPTIONS_UPDATE, 0x51, 0x68, 0x6C, 0x65, 0x87, 0x00);
}

void OptionsPageInstall(void)
{
    PatchGroup group = { .name = "Options page" };

    HookFunction(&group, ADDR_OPTIONS_UPDATE, UpdateOptionsPage, OPTIONS_UPDATE_HEAD, &g_stock_options_update);
    PatchCall(&group, ADDR_BACK_ROW_CALL, DrawAddedAndBackRow);
    PatchCalls(&group, k_main_menu_row_calls, COUNT(k_main_menu_row_calls), HideMainMenuRow);
    PatchCalls(&group, k_pause_menu_row_calls, COUNT(k_pause_menu_row_calls), HidePauseMenuRow);
    FinishPatches(&group);
}

/* ===== Effects page ===== */

#define ADDR_FSAA_ROW_CALL 0x0051242C
#define ADDR_EFFECTS_UPDATE        0x0050F0D0
#define EFFECTS_UPDATE_HEAD        5
#define OCCLUSION_ROW 0

static MenuUpdateFn g_stock_effects_update;

/* In place of FSAA: render scale smooths the whole picture, and the game's own FSAA breaks its shadows and bloom. */
static int __cdecl DrawOcclusionRow(Menu *menu, const char *fsaa_text, int fsaa_alpha)
{
    (void)fsaa_text;
    (void)fsaa_alpha;
    return GameMenuRow(menu, g_settings.ambient_occlusion ? "Ambient Occlusion: On" : "Ambient Occlusion: Off",
                       game_menu_alpha);
}

static int __cdecl UpdateEffectsPage(Menu *menu)
{
    if (menu->back || menu->row != OCCLUSION_ROW)
        return g_stock_effects_update(menu);
    if (!IsPressed(menu))
        return 0;
    g_settings.ambient_occlusion = !g_settings.ambient_occlusion;
    SaveSetting("AmbientOcclusion", g_settings.ambient_occlusion);
    PlaySelectSound();
    return 0;
}

int EffectsPageReady(void)
{
    return IsCall(ADDR_FSAA_ROW_CALL) && SITE_HOLDS(ADDR_EFFECTS_UPDATE, 0x57, 0x8B, 0x7C, 0x24, 0x08);
}

void EffectsPageInstall(void)
{
    PatchGroup group = { .name = "Effects Settings page" };

    PatchCall(&group, ADDR_FSAA_ROW_CALL, DrawOcclusionRow);
    HookFunction(&group, ADDR_EFFECTS_UPDATE, UpdateEffectsPage, EFFECTS_UPDATE_HEAD, &g_stock_effects_update);
    FinishPatches(&group);
}
