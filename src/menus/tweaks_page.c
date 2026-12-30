/* SPDX-License-Identifier: GPL-3.0-only */
#include "menus/menus.h"

#include "framerate/framerate.h"
#include "mods/mods.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Tweaks ===== */

typedef struct Tweak {
    const char *label;
    const char *key;
    int *setting;
    const char *const *choices; /* NULL = On and Off */
} Tweak;

static const char *const k_prompt_styles[PROMPT_STYLES] = { "Auto", "Xbox", "PlayStation" };

static const Tweak k_tweaks[] = {
    { "Skip Logos (restart)", "SkipLogos", &g_settings.skip_logos, NULL },
    { "Skip Title Screen", "SkipTitle", &g_settings.skip_title, NULL },
    { "Skip Cutscenes (Start)", "SkipCutscenes", &g_settings.skip_cutscenes, NULL },
    { "Remember Extras", "SaveExtras", &g_settings.save_extras, NULL },
    { "Input Hot-Switch", "HotSwitchInput", &g_settings.hot_switch, NULL },
    { "Player 1 Button Prompts", "ButtonPromptsP1", &g_settings.prompt_style[0], k_prompt_styles },
    { "Player 2 Button Prompts", "ButtonPromptsP2", &g_settings.prompt_style[1], k_prompt_styles },
    { "Aspect Ratio Fix", "FixAspect", &g_settings.fix_aspect, NULL },
    { "Ultrawide Cutscene FOV", "CutsceneFOV", &g_settings.cutscene_fov, NULL },
    { "Ultrawide HUD", "HudWide", &g_settings.hud_wide, NULL },
};

#define FPS_LIMIT_ROW COUNT(k_tweaks)

static const int k_fps_limits[] = { 0, 30, 60, 90, 120, 144, 165, 240 };

int TweakCount(void)
{
    return COUNT(k_tweaks) + 1;
}

static void FpsLimitText(char *text, size_t size)
{
    if (g_settings.max_fps)
        snprintf(text, size, "FPS Limit: %d FPS", g_settings.max_fps);
    else
        snprintf(text, size, "FPS Limit: Unlimited");
}

void TweakText(int row, char *text, size_t size)
{
    const Tweak *tweak = &k_tweaks[row];
    const char *value;

    if (row == FPS_LIMIT_ROW) {
        FpsLimitText(text, size);
        return;
    }
    if (tweak->choices)
        value = tweak->choices[*tweak->setting];
    else
        value = *tweak->setting ? "On" : "Off";
    snprintf(text, size, "%s: %s", tweak->label, value);
}

static void StepFpsLimit(int step)
{
    int count = COUNT(k_fps_limits);
    int current = 0; /* also for a limit from the ini that is not in the list */
    int i;

    for (i = 0; i < count; i++)
        if (k_fps_limits[i] == g_settings.max_fps)
            current = i;
    g_settings.max_fps = k_fps_limits[(current + step + count) % count];
    ApplyMaxFps();
    SaveSetting("MaxFPS", g_settings.max_fps);
}

void StepTweak(int row, int step)
{
    const Tweak *tweak = &k_tweaks[row];

    if (row == FPS_LIMIT_ROW) {
        StepFpsLimit(step);
        return;
    }
    if (tweak->choices)
        *tweak->setting = (*tweak->setting + step + PROMPT_STYLES) % PROMPT_STYLES;
    else
        *tweak->setting = !*tweak->setting;
    SaveSetting(tweak->key, *tweak->setting);
}

/* ===== Custom page ===== */

/* The empty callbacks of MENU_SPARE. */
#define ADDR_DRAW   0x00509480
#define ADDR_UPDATE 0x00509490
#define CALLBACK_SIZE 5

static int g_shows_mods; /* else the tweaks */

static void Open(int shows_mods)
{
    g_shows_mods = shows_mods;
    PlaySelectSound();
    GameMenuOpen(MENU_SPARE);
}

void OpenTweaksPage(void)
{
    Open(0);
}

void OpenModsPage(void)
{
    Open(1);
}

static const char *BackText(void)
{
    if (!game_texts_loaded)
        GameLoadTexts();
    return game_text_back;
}

static void DrawTweaks(Menu *menu)
{
    char text[64];
    int i;

    for (i = 0; i < TweakCount(); i++) {
        TweakText(i, text, sizeof text);
        GameMenuRow(menu, text, game_menu_alpha);
    }
    GameMenuRow(menu, BackText(), game_menu_alpha);
}

/* Rows fade out away from the middle, as on the game's Extras page. */
static int ScrolledRowAlpha(const Menu *menu)
{
    float distance = fabsf(menu->scroll);
    float fade_from = game_menu_fade_from;
    float fade_to = game_menu_fade_to;
    float alpha = 1.0f;

    if (distance > fade_from) {
        if (distance >= fade_to)
            return 0;
        alpha = 1.0f - (distance - fade_from) / (fade_to - fade_from);
    }
    game_menu_text_scale = menu->scale;
    return (int)(game_menu_alpha * alpha);
}

static void DrawMods(Menu *menu)
{
    char text[64];
    int i;

    menu->scroll = -(float)menu->row * game_menu_row_pitch * menu->scale;
    for (i = 0; i < ModCount(); i++) {
        snprintf(text, sizeof text, "%d: %.40s", i + 1, ModName(i));
        GameMenuRow(menu, text, ScrolledRowAlpha(menu));
    }
    GameMenuRow(menu, BackText(), ScrolledRowAlpha(menu));
}

static int __cdecl DrawPage(Menu *menu)
{
    if (g_shows_mods)
        DrawMods(menu);
    else
        DrawTweaks(menu);
    return 0;
}

static void StepMod(Menu *menu, int step)
{
    int row = MoveMod(menu->row, step);

    if (row == menu->row)
        return;
    SetMenuRow(menu, row);
    PlaySelectSound();
}

static int __cdecl UpdatePage(Menu *menu)
{
    int back_row = g_shows_mods ? ModCount() : TweakCount();
    int step = MenuStep(menu);

    if (menu->back) {
        game_menu_sound = game_sound_cancel;
        GameMenuClose();
    } else if (menu->row == back_row && menu->select) {
        PlaySelectSound();
        GameMenuClose();
    } else if (menu->row < 0 || menu->row >= back_row || !step) {
        return 0;
    } else if (g_shows_mods) {
        StepMod(menu, step);
    } else {
        StepTweak(menu->row, step);
        PlaySelectSound();
    }
    return 0;
}

int CustomPageReady(void)
{
    return SITE_HOLDS(ADDR_DRAW, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC) && SITE_HOLDS(ADDR_UPDATE, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC);
}

void CustomPageInstall(void)
{
    PatchGroup group = { .name = "Tweaks and Mods pages" };

    PatchJump(&group, ADDR_DRAW, DrawPage, CALLBACK_SIZE);
    PatchJump(&group, ADDR_UPDATE, UpdatePage, CALLBACK_SIZE);
    FinishPatches(&group);
}
