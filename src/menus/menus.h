/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stddef.h>

#include "game/menu.h"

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

int MainMenuReady(void);
void MainMenuInstall(void);

int OptionsPageReady(void);
void OptionsPageInstall(void);

int EffectsPageReady(void);
void EffectsPageInstall(void);

int VideoPageReady(void);
void VideoPageInstall(void);

int CustomPageReady(void);
void CustomPageInstall(void);
void OpenTweaksPage(void);
void OpenModsPage(void);

/* The rows of the Tweaks page. */
int TweakCount(void);
void TweakText(int row, char *text, size_t size);
void StepTweak(int row, int step);
