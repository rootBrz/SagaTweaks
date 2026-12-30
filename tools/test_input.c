/* SPDX-License-Identifier: GPL-3.0-only */
/* Includes the implementation: tests its static functions without game code. */
#undef NDEBUG
#include <assert.h>

#include "input/players.c"
#include "input/join.c"
#undef MAX_LOG_LINES
#include "input/hot_switch.c"

#define PAD   FIRST_DINPUT_DEVICE
#define PAD_BIT (1u << PAD)
#define REST  3 /* resting trigger of a DualShock */

static unsigned Use(unsigned buttons, int pad_axis)
{
    InputScan scan = { .pressed = buttons };
    int i;

    for (i = 0; i < DEVICE_COUNT; i++)
        scan.axis[i] = i >= FIRST_KEYBOARD_DEVICE ? NO_AXIS : NO_PAD;
    scan.axis[PAD] = pad_axis;
    return NewlyUsed(&scan);
}

static void TestNewlyUsed(void)
{
    assert(Use(0, REST) == 0); /* there from the start: resting triggers are no input */
    assert(Use(KEYBOARD_BIT, REST) == KEYBOARD_BIT);
    assert(Use(KEYBOARD_BIT, REST) == 0); /* a held key counts once */
    assert(Use(PAD_BIT, REST) == PAD_BIT); /* a button gets through although the triggers read as pressed */
    assert(Use(0, REST) == 0);
    assert(Use(0, 0) == PAD_BIT); /* so does the stick */
    assert(Use(0, 0) == 0);
    assert(Use(0, REST) == 0); /* letting go of it is no input */
    assert(Use(0, NO_PAD) == 0);
    assert(Use(0, REST) == 0); /* plugged in again */
    assert(Use(0, NO_AXIS) == 0);
    assert(Use(0, 6) == PAD_BIT); /* an XInput trigger, 0 at rest */
}

static void TestStartButton(void)
{
    static InputState state;
    Binding *start = &state.devices[PAD].bindings[BINDING_START];
    void *page = (void *)((uintptr_t)&game_input_state & ~(uintptr_t)0xFFFF);

    g_settings.start_button = 7;
    assert(VirtualAlloc(page, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    assert(StartButtonOf(PAD) == 7); /* before the game has set up its input */
    game_input_state = &state;
    assert(StartButtonOf(PAD) == 7); /* no layout */
    start->type = BINDING_BUTTON;
    start->code = 9;
    assert(StartButtonOf(PAD) == 9);
    assert(StartButtonOf(0) == 7);
    start->type = 2; /* bound to an axis */
    assert(StartButtonOf(PAD) == 7);
}

static const PadLayout *g_known_layout;

static const PadLayout *THISCALL FindKnownLayout(const InputState *state, int sources, int device, int variant)
{
    (void)state;
    (void)sources;
    (void)device;
    (void)variant;
    return g_known_layout;
}

static void TestLayout(void)
{
    static InputState state;
    static PadLayout own_layout;
    DeviceSetup *pad = &state.devices[PAD];
    const PadLayout *guess = &game_layout_rumblepad2;

    g_find_layout = FindKnownLayout;
    assert(!FindLayout(&state, 7, PAD, -1)); /* nothing known about the pad */
    pad->button_count = 14; /* a DualShock 4 */
    pad->axis_count = 6;
    pad->dpad_count = 1;
    assert(FindLayout(&state, 7, PAD, -1) == guess);
    assert(FindLayout(&state, 3, PAD, 0) == guess);
    assert(!FindLayout(&state, 6, PAD, -1)); /* only the player's own layouts asked for */
    assert(!FindLayout(&state, 7, PAD, 1));
    assert(!FindLayout(&state, 7, -1, -1));
    assert(!FindLayout(&state, 7, 0, -1)); /* XInput */
    pad->dpad_count = 0;
    assert(!FindLayout(&state, 7, PAD, -1));
    pad->dpad_count = 1;
    pad->button_count = 8;
    assert(!FindLayout(&state, 7, PAD, -1)); /* too few buttons to have a Start */
    g_known_layout = &own_layout;
    assert(FindLayout(&state, 7, PAD, -1) == &own_layout);
}

static void TestJoin(void)
{
    assert(ConfirmJoin(PAD, 0, 1000) == NO_DEVICE); /* waits for player 1's pad to report it too */
    assert(ConfirmJoin(PAD, 0, 1050) == NO_DEVICE);
    assert(ConfirmJoin(NO_DEVICE, 0, 1090) == NO_DEVICE);
    assert(ConfirmJoin(NO_DEVICE, 0, 1100) == PAD); /* a short tap joins as well */
    assert(ConfirmJoin(NO_DEVICE, 0, 1110) == NO_DEVICE); /* once */
    assert(ConfirmJoin(PAD, 0, 2000) == NO_DEVICE);
    assert(ConfirmJoin(PAD, 1, 2040) == NO_DEVICE); /* same controller, the other copy came second */
    assert(ConfirmJoin(PAD, 0, 2100) == NO_DEVICE);
    assert(ConfirmJoin(PAD, 0, 2190) == NO_DEVICE); /* and is let go first */
    assert(ConfirmJoin(NO_DEVICE, 0, 2200) == NO_DEVICE);
    assert(ConfirmJoin(PAD, 0, 2210) == NO_DEVICE); /* the next press is a new one */
    assert(ConfirmJoin(PAD, 0, 2310) == PAD);
    assert(ConfirmJoin(PAD, 0, 3000) == NO_DEVICE);
    assert(ConfirmJoin(NO_DEVICE, 0, 9000) == NO_DEVICE); /* a press before a pause does not join after it */
}

int main(void)
{
    TestLayout();
    TestJoin();
    TestStartButton();
    TestNewlyUsed();
    puts("input tests passed");
    return 0;
}
