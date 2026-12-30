/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

typedef struct Menu {
    uint8_t unknown_0[10];
    int16_t row;
    uint8_t unknown_12[6];
    int16_t last_row;
    uint8_t unknown_20[32];
    int row_copy;
    uint8_t unknown_56[36];
    int left;
    int right;
    int select;
    int back;
    uint8_t unknown_108[32];
    int rows_drawn;
    float scale;
    uint8_t unknown_148[4];
    float scroll;
} Menu;
CHECK_FIELD(Menu, row, 10);
CHECK_FIELD(Menu, last_row, 18);
CHECK_FIELD(Menu, row_copy, 52);
CHECK_FIELD(Menu, left, 0x5C);
CHECK_FIELD(Menu, right, 0x60);
CHECK_FIELD(Menu, select, 0x64);
CHECK_FIELD(Menu, back, 0x68);
CHECK_FIELD(Menu, rows_drawn, 140);
CHECK_FIELD(Menu, scale, 144);
CHECK_FIELD(Menu, scroll, 152);

typedef int (__cdecl *MenuUpdateFn)(Menu *menu);

#define MENU_NONE           (-1)
#define MENU_MAIN           1
#define MENU_CONTROL_SETUP  21
#define MENU_FIRST_SETUP    22
#define MENU_VIDEO          0x401
#define MENU_EFFECTS        0x402
#define MENU_SPARE          0x406 /* a placeholder with empty callbacks */

#define game_menu_depth        AT(int, 0x00800944)
#define game_menu_sound        AT(int, 0x00800940) /* played at the end of the frame */
#define game_sound_select      AT(int, 0x00800950)
#define game_sound_cancel      AT(int, 0x00800958)
#define game_sound_error       AT(int, 0x0080095C)
#define game_menu_row_pitch    AT(float, 0x00800994)
#define game_menu_text_scale   AT(float, 0x008009A8)
#define game_menu_fade_from    AT(float, 0x007FACD0)
#define game_menu_fade_to      AT(float, 0x007FACD4)
#define game_menu_alpha        AT(int, 0x00921D60)
#define game_texts_loaded      AT(int, 0x0297AE1C)
#define game_text_back         AT(const char *, 0x0297ADA8)

#define ADDR_MENU_CLOSE 0x00509AB0

static inline void GameMenuOpenWith(int menu, int flag)
{
    CDECL_FN(void, 0x00509830, int, int, int)(menu, flag, -1);
}

static inline void GameMenuOpen(int menu) { GameMenuOpenWith(menu, 0); }
static inline void GameMenuClose(void) { CDECL_FN(void, ADDR_MENU_CLOSE, void)(); }
static inline int GameMenuPage(void) { return CDECL_FN(int, 0x00574E20, void)(); }
static inline void GameLoadTexts(void) { CDECL_FN(void, 0x006DED20, void)(); }

/* Both draw a row and count it. */
#define ADDR_MENU_ROW 0x0050F740
static inline int GameMenuRow(Menu *menu, const char *text, int alpha)
{
    return CDECL_FN(int, ADDR_MENU_ROW, Menu *, const char *, int)(menu, text, alpha);
}

#define ADDR_PAUSE_ROW 0x00574DE0
static inline int GamePauseRow(Menu *menu, const char *text)
{
    return CDECL_FN(int, ADDR_PAUSE_ROW, Menu *, const char *)(menu, text);
}

static inline void SetMenuRow(Menu *menu, int row)
{
    menu->row = (int16_t)row;
    menu->row_copy = row;
}

/* +1, -1 or 0. */
static inline int MenuStep(const Menu *menu)
{
    if (menu->right || menu->select)
        return 1;
    return menu->left ? -1 : 0;
}

#define EXTRA_WORDS 2

typedef struct Extra {
    uint8_t unknown_0[8];
    uint8_t is_on;
    uint8_t unknown_9[23];
} Extra;
CHECK_FIELD(Extra, is_on, 8);
CHECK_SIZE(Extra, 32);

typedef struct ExtraList {
    Extra *extras;
    int count;
    uint32_t active_flags;
} ExtraList;
CHECK_FIELD(ExtraList, count, 4);
CHECK_FIELD(ExtraList, active_flags, 8);

#define game_extras        AT(const ExtraList *, 0x008032C4)
#define game_bought_extras ((const uint32_t *)0x0086E4C8) /* one bit per extra, part of the save game */

#define ADDR_SET_EXTRA 0x0056E130
static inline void GameSetExtra(int extra, int on) { CDECL_FN(void, ADDR_SET_EXTRA, int, int)(extra, on); }

/* One bit per extra that is on. */
static inline void GameReadExtras(uint32_t *bits) { CDECL_FN(void, 0x0056E1D0, uint32_t *, int)(bits, game_extras->count); }
static inline void GameWriteExtras(const uint32_t *bits)
{
    CDECL_FN(void, 0x0056E240, const uint32_t *, int)(bits, game_extras->count);
    CDECL_FN(void, 0x0056E080, void)(); /* derives active_flags */
}
