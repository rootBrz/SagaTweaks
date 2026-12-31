/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stddef.h>

#include "game/menu.h"
#include "support/patch.h"

static inline int IsPressed(const Menu *menu) { return menu->left || menu->right || menu->select; }
static inline void PlaySelectSound(void) { game_menu_sound = game_sound_select; }

/* Rows that this mod adds or hides shift the ones after them: the game's update sees the row it knows. */
static inline int UpdateAsRow(Menu *menu, MenuUpdateFn stock_update, int stock_row)
{
    int row = menu->row;
    int result;

    SetMenuRow(menu, stock_row);
    result = stock_update(menu);
    if (menu->row == stock_row)
        SetMenuRow(menu, row);
    return result;
}

extern const Feature k_main_menu_feature;

extern const Feature k_options_page_feature;

extern const Feature k_effects_page_feature;

extern const Feature k_video_page_feature;

extern const Feature k_custom_pages_feature;
void OpenTweaksPage(void);
void OpenModsPage(void);

/* The rows of the Tweaks page. */
int TweakCount(void);
void TweakText(int row, char *text, size_t size);
void StepTweak(int row, int step);
