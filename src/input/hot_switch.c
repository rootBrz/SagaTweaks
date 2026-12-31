/* SPDX-License-Identifier: GPL-3.0-only */
#include "input/input.h"

#include "game/character.h"
#include "game/controls.h"
#include "game/menu.h"
#include "probes/probes.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

#define KEYBOARD_DEVICES 0x3C00u /* all four layouts report the same keys */
#define KEYBOARD_BIT (1u << FIRST_KEYBOARD_DEVICE)
#define KEY_F1 59
#define KEY_F2 60

#define NO_AXIS 32    /* no axis past half way; axis numbers are 0..31 */
#define NO_PAD (-1)

#define SETUP_DELAY_MS 250
#define MAX_LOG_LINES 40

/* One bit per device. */
typedef struct InputScan {
    unsigned pressed;
    unsigned join_keys; /* Start, F1 or F2 is down */
    int axis[DEVICE_COUNT]; /* the lowest axis past half way */
} InputScan;

typedef struct Seats {
    int player1_set;
    int player1_device;
    int player2_set;
    int player2_device;
    int player2_exists;
    int player2_plays;
} Seats;

static DWORD g_switched_at; /* player 1 got another device; 0 once its layout has been looked at */

static unsigned DeviceBit(int device)
{
    return device >= FIRST_KEYBOARD_DEVICE ? KEYBOARD_BIT : 1u << device;
}

static void AssignDevice(int slot, int device)
{
    GameAssignDevice(slot, device);
    GameEnableDevice(device);
}

static Seats CurrentSeats(void)
{
    Seats seats;

    seats.player1_set = game_slots[0].assigned;
    seats.player1_device = game_slots[0].device;
    seats.player2_set = game_slots[1].assigned;
    seats.player2_device = game_slots[1].device;
    seats.player2_exists = game_players[1] != NULL;
    seats.player2_plays = IsPlayed(game_players[1]);
    return seats;
}

/* --- What was used in this frame --- */

static int IsJoinKey(int device, int code)
{
    if (device >= FIRST_KEYBOARD_DEVICE)
        return code == KEY_F1 || code == KEY_F2;
    return code == StartButtonOf(device);
}

static unsigned MergeKeyboards(unsigned devices)
{
    return devices & KEYBOARD_DEVICES ? (devices & ~KEYBOARD_DEVICES) | KEYBOARD_BIT : devices;
}

static void ScanButtons(InputScan *scan)
{
    int tries;

    scan->pressed = 0;
    scan->join_keys = 0;
    for (tries = 0; tries < DEVICE_COUNT; tries++) {
        int type;
        int code;
        int device = GameDetectDevice((int)scan->pressed, SCAN_BUTTONS_AND_KEYS, &type, &code, 0);

        if (device < 0)
            break;
        scan->pressed |= 1u << device;
        if (IsJoinKey(device, code))
            scan->join_keys |= 1u << device;
    }
    scan->pressed = MergeKeyboards(scan->pressed);
    scan->join_keys = MergeKeyboards(scan->join_keys);
}

static void ScanAxes(InputScan *scan)
{
    unsigned seen = 0;
    int i;

    for (i = 0; i < DEVICE_COUNT; i++)
        scan->axis[i] = DeviceConnected(i) ? NO_AXIS : NO_PAD;
    for (i = 0; i < DEVICE_COUNT; i++) {
        int type;
        int code;
        int device = GameDetectDevice((int)seen, SCAN_AXES, &type, &code, 0);

        if (device < 0)
            break;
        seen |= 1u << device;
        if (scan->axis[device] != NO_PAD)
            scan->axis[device] = code;
    }
}

static void ScanDevices(InputScan *scan)
{
    int context = GameInputContext();

    GameSelectInputContext(0);
    ScanButtons(scan);
    ScanAxes(scan);
    GameSelectInputContext(context);
}

/* Devices used now but not in the last frame. The triggers of a DirectInput pad rest at the end of their axis, so only
 * a lower axis than before counts: a stick (0..2) comes before those triggers, and letting go of it is no input. */
static unsigned NewlyUsed(const InputScan *scan)
{
    static unsigned last_pressed;
    static int last_axis[DEVICE_COUNT];
    unsigned used = scan->pressed & ~last_pressed;
    int i;

    for (i = 0; i < DEVICE_COUNT; i++) {
        if (scan->axis[i] != NO_PAD && scan->axis[i] < last_axis[i])
            used |= 1u << i;
        last_axis[i] = scan->axis[i];
    }
    last_pressed = scan->pressed;
    return used;
}

/* --- Switching --- */

static unsigned DevicesInUse(const Seats *seats)
{
    unsigned in_use = 0;

    if (seats->player1_set)
        in_use |= DeviceBit(seats->player1_device);
    if (seats->player2_plays && seats->player2_set)
        in_use |= DeviceBit(seats->player2_device);
    return in_use;
}

/* While a second player can join, Start, F1 and F2 are left to the game's join code. */
static int Player2CanJoin(const Seats *seats)
{
    if (!seats->player1_set || !seats->player2_exists || seats->player2_plays)
        return 0;
    return !game_joining_disabled && GameMenuPage() == MENU_NONE;
}

/* Player 1's pad has no known layout and the other one does: the same controller seen twice, if both are down. */
static int IsBetterCopy(int current, int other, unsigned pressed)
{
    if (LayoutKnown(current) || !LayoutKnown(other))
        return 0;
    return (pressed & DeviceBit(current)) || LayoutMissing(current);
}

/* Another gamepad belongs to a second player. */
static int IsSecondPlayer(const Seats *seats, int device, unsigned pressed)
{
    if (!seats->player1_set || seats->player1_device >= FIRST_KEYBOARD_DEVICE || device >= FIRST_KEYBOARD_DEVICE)
        return 0;
    return !IsBetterCopy(seats->player1_device, device, pressed);
}

static void LogDetected(int scanned, int device, const Seats *seats)
{
    static int lines;

    if (lines++ < MAX_LOG_LINES)
        Log("input detected: raw %d device %d (slot 0 uses %d, slot 1 uses %d)\n", scanned, device,
            seats->player1_device, seats->player2_device);
}

static void SwitchPlayer1(const Seats *seats)
{
    InputScan scan;
    unsigned used;
    int scanned;
    int device;

    ScanDevices(&scan);
    used = NewlyUsed(&scan) & ~DevicesInUse(seats);
    if (Player2CanJoin(seats))
        used &= ~scan.join_keys;
    if (!used)
        return;
    scanned = __builtin_ctz(used);
    device = GameMapDevice(scanned);
    if (!DeviceConnected(device))
        return;
    LogDetected(scanned, device, seats);
    if (IsSecondPlayer(seats, device, scan.pressed))
        return;
    if (game_slots[0].assigned && seats->player1_device == device)
        return;
    AssignDevice(0, device);
    Log("player 1 input device switched\n");
    g_switched_at = TimerStart();
}

/* The title screen opens the button setup for a pad without a layout, but SkipTitle passes it by. The delay lets the
 * same controller take over as an Xbox pad first. */
static void SetUpUnknownPad(void)
{
    int device = game_slots[0].device;

    if (!g_switched_at || GetTickCount() - g_switched_at < SETUP_DELAY_MS)
        return;
    g_switched_at = 0;
    if (!game_slots[0].assigned || !IsGamepad(device) || !LayoutMissing(device) || GameMenuPage() != MENU_MAIN)
        return;
    GameMenuClose();
    AssignDevice(0, device); /* the title screen, open again for a moment, has released every device */
    GameMenuOpen(MENU_FIRST_SETUP);
    Log("gamepad without a button layout, opened button setup\n");
}

void HotSwitchFrame(void)
{
    Seats seats = CurrentSeats(); /* as the frame began: the steps below free slots */

    if (g_settings.log_input)
        ProbeInputState();
    SetUpUnknownPad();
    ReleaseMenuPlayer2();
    HandleLostPlayer2Pad();
    HandleDisconnectedPlayer2();
    if (HandleDroppedPlayer1()) /* the next press is for the game's join code */
        return;
    if (!DeviceConnected(seats.player1_device))
        seats.player1_set = 0;
    SwitchPlayer1(&seats);
}

static const PatchEntry k_hot_switch_patches[] = {
    { SITE(ADDR_MENU_CLOSE), HOLDS(0x53, 0x57, 0x8B, 0x3D) },
};

const Feature k_hot_switch_feature = {
    .name = "input hot-switch",
    PATCHES(k_hot_switch_patches),
};
