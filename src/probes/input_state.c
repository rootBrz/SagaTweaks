/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "game/character.h"
#include "game/controls.h"
#include "game/menu.h"
#include "support/log.h"

#define MAX_LINES 300
#define NO_PLAYER (-1)

typedef struct SlotState {
    int device;
    int assigned;
    int connected;
    int active;
} SlotState;

typedef struct InputSummary {
    SlotState slots[2];
    int menu_depth;
    int pads_connected[2];
} InputSummary;

static SlotState StateOf(int slot)
{
    SlotState state;

    state.device = game_slots[slot].device;
    state.assigned = game_slots[slot].assigned;
    state.connected = DeviceConnected(state.device);
    state.active = game_players[slot] ? IsPlayed(game_players[slot]) : NO_PLAYER;
    return state;
}

/* LogInput=1: a line whenever the devices or players change. */
void ProbeInputState(void)
{
    static InputSummary last;
    static int lines;
    InputSummary now;
    const SlotState *first = &now.slots[0];
    const SlotState *second = &now.slots[1];

    now.slots[0] = StateOf(0);
    now.slots[1] = StateOf(1);
    now.menu_depth = game_menu_depth;
    now.pads_connected[0] = DeviceConnected(0);
    now.pads_connected[1] = DeviceConnected(1);
    if (!memcmp(&now, &last, sizeof now) || lines >= MAX_LINES)
        return;
    last = now;
    lines++;
    Log("input state: slot0 dev %d set %d conn %d | slot1 dev %d set %d conn %d | p1 active %d p2 active %d | "
        "menu depth %d | pad0 conn %d pad1 conn %d\n",
        first->device, first->assigned, first->connected, second->device, second->assigned, second->connected,
        first->active, second->active, now.menu_depth, now.pads_connected[0], now.pads_connected[1]);
}
