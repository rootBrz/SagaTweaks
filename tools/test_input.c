/* SPDX-License-Identifier: GPL-3.0-only */
/* Include the implementation to exercise the hot-switch edge detection without game code. */
#undef NDEBUG
#include <assert.h>
#include "../src/input.c"

FILE *g_log;

void Log(const char *msg) { (void)msg; }
DWORD TickNonZero(void) { return 1; }
int FreezeTakeRescan(void) { return 0; }
int Matches(uintptr_t addr, const void *bytes, size_t len) { (void)addr; (void)bytes; (void)len; return 1; }
int PatchJmp(uintptr_t addr, const void *target, size_t len) { (void)addr; (void)target; (void)len; return 0; }
void *MakeTrampoline(const void *displaced, size_t len, uintptr_t resume) { (void)displaced; (void)len; (void)resume; return NULL; }
int PatchCall(uintptr_t addr, const void *target) { (void)addr; (void)target; return 0; }

#define PAD   4                     /* first DirectInput pad */
#define KEYS  (1u << KEYBOARD_RAW)
#define REST  3                     /* resting trigger of a DualShock */

static unsigned Step(unsigned buttons, int pad_axis)
{
    int axis[DEVICE_COUNT], i;

    for (i = 0; i < DEVICE_COUNT; i++)
        axis[i] = i >= FIRST_KEYBOARD_DEVICE ? NO_AXIS : AXIS_GONE;
    axis[PAD] = pad_axis;
    return FreshDevices(buttons, axis);
}

static void TestStartButton(void)
{
    static uint8_t state[BINDINGS_OFS + BINDINGS_STRIDE * DEVICE_COUNT];
    uint8_t *binding = state + 20130 + 380 * PAD + 4 * 23;

    assert(VirtualAlloc((void *)(ADDR_INPUT_STATE & ~0xFFFFu), 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    assert(StartButtonOf(PAD) == 7);                 /* before the game has set up its input */
    *(uint8_t **)ADDR_INPUT_STATE = state;
    assert(StartButtonOf(PAD) == 7);                 /* no layout */
    binding[0] = 1;
    binding[2] = 9;
    assert(StartButtonOf(PAD) == 9);
    assert(StartButtonOf(0) == 7);
    binding[0] = 2;                                  /* bound to an axis */
    assert(StartButtonOf(PAD) == 7);
}

static const char *g_found;

static const char *__attribute__((thiscall)) FakeFind(const char *state, int sources, int device, int variant)
{
    (void)state; (void)sources; (void)device; (void)variant;
    return g_found;
}

static void TestLayout(void)
{
    static char state[POVS_OFS + BINDINGS_STRIDE * DEVICE_COUNT];
    char *pad = state + 380 * PAD;
    const char *pad2 = (const char *)ADDR_RUMBLEPAD2;

    g_find_layout = FakeFind;
    assert(!FindLayout(state, 7, PAD, -1));          /* nothing known about the pad */
    *(int16_t *)(pad + 20044) = 14;                  /* a DualShock 4 */
    pad[20046] = 6;
    pad[20047] = 1;
    assert(FindLayout(state, 7, PAD, -1) == pad2);
    assert(FindLayout(state, 3, PAD, 0) == pad2);
    assert(!FindLayout(state, 6, PAD, -1));          /* only the player's own layouts asked for */
    assert(!FindLayout(state, 7, PAD, 1));
    assert(!FindLayout(state, 7, -1, -1));
    assert(!FindLayout(state, 7, 0, -1));            /* XInput */
    pad[20047] = 0;
    assert(!FindLayout(state, 7, PAD, -1));          /* no D-pad */
    pad[20047] = 1;
    *(int16_t *)(pad + 20044) = 8;
    assert(!FindLayout(state, 7, PAD, -1));          /* too few buttons to have a Start */
    g_found = "own";
    assert(FindLayout(state, 7, PAD, -1) == g_found);
}

static void TestJoin(void)
{
    assert(JoinReady(PAD, 0, 1000) == -1);           /* waits for player 1's pad to report it too */
    assert(JoinReady(PAD, 0, 1050) == -1);
    assert(JoinReady(-1, 0, 1090) == -1);
    assert(JoinReady(-1, 0, 1100) == PAD);           /* a short tap joins as well */
    assert(JoinReady(-1, 0, 1110) == -1);            /* once */
    assert(JoinReady(PAD, 0, 2000) == -1);
    assert(JoinReady(PAD, 1, 2040) == -1);           /* same controller, the other copy came second */
    assert(JoinReady(PAD, 0, 2100) == -1);
    assert(JoinReady(PAD, 0, 2190) == -1);           /* and is let go first */
    assert(JoinReady(-1, 0, 2200) == -1);
    assert(JoinReady(PAD, 0, 2210) == -1);           /* the next press is a new one */
    assert(JoinReady(PAD, 0, 2310) == PAD);
    assert(JoinReady(PAD, 0, 3000) == -1);
    assert(JoinReady(-1, 0, 9000) == -1);            /* a press before a pause does not join after it */
}

int main(void)
{
    TestLayout();
    TestJoin();
    TestStartButton();
    assert(Step(0, REST) == 0);                      /* there from the start: resting triggers are no input */
    assert(Step(KEYS, REST) == KEYS);
    assert(Step(KEYS, REST) == 0);                   /* a held key counts once */
    assert(Step(1u << PAD, REST) == 1u << PAD);      /* a button gets through although the triggers read as pressed */
    assert(Step(0, REST) == 0);
    assert(Step(0, 0) == 1u << PAD);                 /* so does the stick */
    assert(Step(0, 0) == 0);
    assert(Step(0, REST) == 0);                      /* letting go of it is no input */
    assert(Step(0, AXIS_GONE) == 0);
    assert(Step(0, REST) == 0);                      /* plugged in again */
    assert(Step(0, NO_AXIS) == 0);
    assert(Step(0, 6) == 1u << PAD);                 /* an XInput trigger, 0 at rest */
    puts("input tests passed");
    return 0;
}
