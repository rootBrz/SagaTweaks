/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include "game/menu.h"
#include "settings.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_SHOW_LOGOS_BRANCH 0x004CA5E2 /* jz ADDR_AFTER_LOGOS */
#define ADDR_AFTER_LOGOS       0x004CAD3A
#define SHOW_LOGOS_BRANCH_SIZE 6

#define game_title_menu_flag  AT(const int, 0x00924810)
#define game_player1_pressed  AT(uint8_t, 0x0093D516) /* the menu draws its options only then */
#define game_title_time       AT(float, 0x0092505C)

#define TITLE_ANIMATION_END 4.0f
#define FRAMES_TO_SETTLE 2

int StartupReady(void)
{
    return SITE_HOLDS(ADDR_SHOW_LOGOS_BRANCH, 0x0F, 0x84, 0x52, 0x07, 0x00, 0x00);
}

void StartupInstall(void)
{
    PatchGroup group = { .name = "logo skip" };

    if (!g_settings.skip_logos)
        return;
    PatchJump(&group, ADDR_SHOW_LOGOS_BRANCH, (const void *)ADDR_AFTER_LOGOS, SHOW_LOGOS_BRANCH_SIZE);
    FinishPatches(&group);
}

/* What the title screen does on a button press, without its animation. */
static void OpenMainMenu(void)
{
    GameMenuOpenWith(MENU_MAIN, game_title_menu_flag != 0);
    game_player1_pressed = 1;
    if (game_title_time < TITLE_ANIMATION_END)
        game_title_time = TITLE_ANIMATION_END;
    Log("press-any-button screen reached, opened main menu\n");
}

void StartupFrame(const Area *area)
{
    static int frames_on_title;

    if (!g_settings.skip_title || !InTitles(area)) {
        frames_on_title = 0;
        return;
    }
    if (game_menu_depth != 1 || ++frames_on_title < FRAMES_TO_SETTLE)
        return;
    frames_on_title = 0;
    OpenMainMenu();
}
