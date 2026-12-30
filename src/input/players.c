/* SPDX-License-Identifier: GPL-3.0-only */
#include "input/input.h"

#include "game/character.h"
#include "game/controls.h"
#include "game/menu.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Players ===== */

#define ADDR_RESEAT_CALL 0x006DAEAB
#define ADDR_RESEAT      0x006DA970

#define DROP_DELAY_MS 1000

static int g_drop_player2;

int HandleDroppedPlayer1(void)
{
    static DWORD inactive_since;
    static int released;

    if (!game_players[0] || IsPlayed(game_players[0])) {
        inactive_since = 0;
        released = 0;
        return 0;
    }
    if (!inactive_since) {
        inactive_since = TimerStart();
        Log("player 1 became inactive: slot 0 device %d (assigned %d), slot 1 device %d, controller status %d/%d\n",
            game_slots[0].device, game_slots[0].assigned, game_slots[1].device, GameControllerStatus(0),
            GameControllerStatus(1));
    }
    if (released || GetTickCount() - inactive_since < DROP_DELAY_MS)
        return 1;
    released = 1;
    if (game_slots[0].assigned) { /* the join code skips assigned devices */
        GameReleaseSlot(0);
        Log("player 1 dropped, device unassigned so they can rejoin\n");
    }
    return 1;
}

static int Player2PadGone(void)
{
    if (!game_slots[1].assigned || game_records_by_slot)
        return 0;
    return IsGamepad(game_slots[1].device) && !DeviceConnected(game_slots[1].device);
}

void HandleDisconnectedPlayer2(void)
{
    static DWORD gone_since;
    static int released;

    if (!Player2PadGone()) {
        gone_since = 0;
        released = 0;
        return;
    }
    if (!gone_since)
        gone_since = TimerStart();
    if (released || GetTickCount() - gone_since < DROP_DELAY_MS)
        return;
    released = 1;
    Log("player 2 device %d disconnected, slot 1 released\n", game_slots[1].device);
    GameReleaseSlot(1);
}

static int GotKeyboardForLostPad(const PlayerSlot *before)
{
    return IsGamepad(before->device) && !DeviceConnected(before->device) &&
           game_slots[1].device >= FIRST_KEYBOARD_DEVICE;
}

/* When a pad goes away the game gives its player a keyboard layout. Player 2 drops out instead. */
static void THISCALL ReseatPlayers(void *settings, int slots)
{
    PlayerSlot before = game_slots[1];

    THISCALL_FN(void, ADDR_RESEAT, void *, int)(settings, slots);
    if (!game_slots[1].assigned)
        return;
    if (before.assigned && !GotKeyboardForLostPad(&before))
        return;
    GameReleaseSlot(1);
    if (before.assigned)
        g_drop_player2 = 1;
    Log("device refresh: player 2 not given a keyboard\n");
}

static void WatchPlayer2Pad(void)
{
    static int pad = NO_DEVICE;
    int device = game_slots[1].device;

    if (game_slots[1].assigned && IsGamepad(device) && DeviceConnected(device)) {
        pad = device;
        return;
    }
    if (pad == NO_DEVICE || DeviceConnected(pad))
        return;
    if (game_slots[1].assigned)
        GameReleaseSlot(1);
    pad = NO_DEVICE;
    g_drop_player2 = 1;
    Log("player 2 gamepad lost, slot 1 released\n");
}

static void DropPlayer2(void)
{
    g_drop_player2 = 0;
    if (!IsPlayed(game_players[1]))
        return;
    GameDropPlayer(1);
    Log("player 2 dropped out\n");
}

/* The pause menu listens to the slot that paused, which may have no pad any more. */
static void HandPauseMenuToPlayer1(void)
{
    if (!game_paused_by_1 && !game_paused_by_2)
        return;
    if (game_pause_owner != 1 || game_slots[1].assigned || !game_slots[0].assigned)
        return;
    game_pause_owner = 0;
    Log("pause menu handed to player 1\n");
}

void HandleLostPlayer2Pad(void)
{
    WatchPlayer2Pad();
    if (g_drop_player2)
        DropPlayer2();
    HandPauseMenuToPlayer1();
}

/* Start in the main menu gives a pad slot 1, and in the level the join code would then skip that pad. */
void ReleaseMenuPlayer2(void)
{
    static int came_from_menu;

    if (GameMenuPage() == MENU_MAIN) {
        came_from_menu = 1;
        return;
    }
    if (!came_from_menu || !game_players[1])
        return;
    came_from_menu = 0;
    if (!game_slots[1].assigned || IsPlayed(game_players[1]))
        return;
    GameReleaseSlot(1);
    Log("player 2 slot taken in the main menu released\n");
}

int PlayersReady(void)
{
    return IsCall(ADDR_RESEAT_CALL);
}

void PlayersInstall(void)
{
    PatchGroup group = { .name = "device refresh" };

    PatchCall(&group, ADDR_RESEAT_CALL, ReseatPlayers);
    FinishPatches(&group);
}

/* ===== Pad layout ===== */

#define ADDR_FIND_LAYOUT 0x006D43E0
#define FIND_LAYOUT_HEAD 5

typedef const PadLayout *(THISCALL *FindLayoutFn)(const InputState *state, int sources, int device, int variant);

static FindLayoutFn g_find_layout;

int StartButtonOf(int device)
{
    const Binding *start;

    if (!game_input_state || !IsGamepad(device))
        return g_settings.start_button;
    start = &game_input_state->devices[device].bindings[BINDING_START];
    return start->type == BINDING_BUTTON ? start->code : g_settings.start_button;
}

static int LooksLikeGamepad(const InputState *state, int device)
{
    const DeviceSetup *pad;

    if (device < FIRST_DINPUT_DEVICE || device >= FIRST_KEYBOARD_DEVICE)
        return 0;
    pad = &state->devices[device];
    return pad->button_count >= 10 && pad->axis_count >= 4 && pad->dpad_count >= 1;
}

/* Pads newer than the game (DualShock 4, DualSense) are not in its table, and most are numbered like a RumblePad 2. */
static const PadLayout *THISCALL FindLayout(const InputState *state, int sources, int device, int variant)
{
    const PadLayout *layout = g_find_layout(state, sources, device, variant);

    if (layout)
        return layout;
    if ((sources & LAYOUT_BUILT_IN) && variant <= 0 && LooksLikeGamepad(state, device))
        return &game_layout_rumblepad2;
    return NULL;
}

int LayoutKnown(int device)
{
    if (!g_find_layout || !game_input_state)
        return 1;
    return g_find_layout(game_input_state, ALL_LAYOUTS, device, -1) != NULL;
}

int LayoutMissing(int device)
{
    return !LayoutKnown(device) && !FindLayout(game_input_state, ALL_LAYOUTS, device, -1);
}

int PadLayoutReady(void)
{
    static const uint32_t rumblepad2_id = RUMBLEPAD2_ID;

    return SITE_HOLDS(ADDR_FIND_LAYOUT, 0x56, 0x8B, 0x74, 0x24, 0x0C) &&
           SiteHolds(ADDR_LAYOUT_RUMBLEPAD2 + offsetof(PadLayout, product_id), &rumblepad2_id, sizeof rumblepad2_id);
}

void PadLayoutInstall(void)
{
    PatchGroup group = { .name = "layout for unknown gamepads" };

    HookFunction(&group, ADDR_FIND_LAYOUT, FindLayout, FIND_LAYOUT_HEAD, &g_find_layout);
    FinishPatches(&group);
}
