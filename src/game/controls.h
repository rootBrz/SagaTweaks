/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

#define DEVICE_COUNT          14
#define FIRST_DINPUT_DEVICE   4  /* 0..3 are XInput pads */
#define FIRST_KEYBOARD_DEVICE 10 /* 10..13 are the four layouts of the one keyboard */
#define NO_DEVICE             (-1)

typedef struct DeviceRecord {
    uint8_t connected;
    uint8_t unknown_1[19];
    uint32_t pressed;  /* one-frame pulses */
    uint32_t released;
    uint8_t unknown_28[104];
} DeviceRecord;
CHECK_FIELD(DeviceRecord, pressed, 20);
CHECK_FIELD(DeviceRecord, released, 24);
CHECK_SIZE(DeviceRecord, 132);

typedef struct PlayerSlot {
    int device;
    int assigned;
    int unknown_8;
} PlayerSlot;
CHECK_SIZE(PlayerSlot, 12);

typedef struct SlotInput {
    uint8_t unknown_0[4];
    uint32_t held;
    uint8_t unknown_8[88];
} SlotInput;
CHECK_FIELD(SlotInput, held, 4);
CHECK_SIZE(SlotInput, 96);

#define BUTTON_START 0x800

typedef struct Binding {
    uint8_t type;
    uint8_t unknown_1;
    int16_t code; /* raw button number */
} Binding;
CHECK_SIZE(Binding, 4);

#define BINDING_BUTTON 1
#define BINDING_START  23

/* What a connected DirectInput device has, and what its inputs are bound to. */
typedef struct DeviceSetup {
    int16_t button_count;
    int8_t axis_count;
    int8_t dpad_count;
    uint8_t unknown_4[82];
    Binding bindings[32];
    uint8_t unknown_214[166];
} DeviceSetup;
CHECK_FIELD(DeviceSetup, axis_count, 2);
CHECK_FIELD(DeviceSetup, dpad_count, 3);
CHECK_FIELD(DeviceSetup, bindings, 86);
CHECK_SIZE(DeviceSetup, 380);

typedef struct InputState {
    uint8_t unknown_0[20044];
    DeviceSetup devices[DEVICE_COUNT];
} InputState;
CHECK_FIELD(InputState, devices, 20044);

typedef struct PadLayout {
    uint8_t unknown_0[64];
    uint32_t product_id; /* product << 16 | vendor */
} PadLayout;
CHECK_FIELD(PadLayout, product_id, 64);

#define LAYOUT_BUILT_IN 1
#define ALL_LAYOUTS     7 /* the built-in ones and the player's own */

#define ADDR_LAYOUT_RUMBLEPAD2 0x00825980
#define RUMBLEPAD2_ID          0xC218046D

#define game_layout_rumblepad2  AT(const PadLayout, ADDR_LAYOUT_RUMBLEPAD2)
#define ADDR_INPUT_STATE        0x02975144
#define game_input_state        AT(InputState *, ADDR_INPUT_STATE)
#define game_device_records     ARRAY_AT(DeviceRecord, 0x00917000)
#define game_records_by_slot    AT(int, 0x0091EF2C)
#define game_slots              ARRAY_AT(PlayerSlot, 0x0297E044)
#define game_slot_inputs        ARRAY_AT(SlotInput, 0x009253B0)
#define game_start_mask         AT(uint32_t, 0x00802274)
#define game_joining_disabled   AT(int, 0x0087B738)
#define game_pause_owner        AT(int, 0x00802AF8) /* the slot that drives the pause menu */
#define game_paused_by_1        AT(int, 0x0093B328)
#define game_paused_by_2        AT(int, 0x0093B32C)

static inline int IsGamepad(int device) { return device >= 0 && device < FIRST_KEYBOARD_DEVICE; }

/* The keyboard always counts as connected. */
static inline int DeviceConnected(int device) { return !IsGamepad(device) || game_device_records[device].connected; }

/* Which inputs a scan looks at. */
#define SCAN_BUTTONS_AND_KEYS 0x1A
#define SCAN_AXES             0x01

/* The device with a pressed input, leaving out the ones in skip_devices, or NO_DEVICE. */
#define ADDR_DETECT_DEVICE 0x006D9120
static inline int GameDetectDevice(int skip_devices, int kinds, int *type, int *code, int skip_assigned)
{
    return CDECL_FN(int, ADDR_DETECT_DEVICE, int, int, int *, int *, int)(skip_devices, kinds, type, code,
                                                                          skip_assigned);
}

/* The id the slots use for a device a scan has found. */
static inline int GameMapDevice(int scanned) { return CDECL_FN(int, 0x006D9510, int, int)(scanned, 0); }
static inline void GameAssignDevice(int slot, int device) { CDECL_FN(void, 0x004F47F0, int, int)(slot, device); }
static inline void GameReleaseSlot(int slot) { GameAssignDevice(slot, NO_DEVICE); }
static inline void GameEnableDevice(int device) { CDECL_FN(void, 0x004F4340, int, int)(device, 1); }
static inline int GameInputContext(void) { return CDECL_FN(int, 0x006D6350, void)(); }
static inline void GameSelectInputContext(int context) { CDECL_FN(void, 0x006D6340, int)(context); }
static inline int GameControllerStatus(int slot) { return CDECL_FN(int, 0x0054AE40, int)(slot); }

static inline void GameRequestDeviceRescans(float seconds_between, int count)
{
    THISCALL_FN(int, 0x006D5950, void *, float, int)((void *)0x02976580, seconds_between, count);
}
