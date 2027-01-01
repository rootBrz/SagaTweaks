/* SPDX-License-Identifier: GPL-3.0-only */
/* Yoda's hops. Includes the implementation; stand-ins are at the addresses of the game's functions and variables. */
#undef NDEBUG
#include <assert.h>

#include "features/cut_content.c"

#define YODA_ID     5
#define STOCK_SCALE 1.2f
#define JUMP_FLAGS  27 /* the game's for Jedi */

static Character g_yoda;
static CharacterData g_data;
static CharacterType g_type = { .data = &g_data };
static PadInput g_pad;
static Area g_area;
static int g_flags, g_random, g_started;

static void __cdecl Jump(Character *character, int pressed, int held, int flags, int attack, int a, int b)
{
    (void)held, (void)attack, (void)a, (void)b;
    g_flags = flags;
    if (pressed && character->state == STATE_NONE && character->on_ground) {
        character->state = STATE_JUMPING;
        character->air_animation = ANIMATION_JUMP;
        character->on_ground = 0;
    }
}

/* As during the fall, which is marked gun_off. */
static void __cdecl PutSaberAway(Character *character) { character->saber_move = SABER_PUTTING_AWAY; }

static int __cdecl Random(void) { return g_random; }

static void *__cdecl StartAnimation(void *state, int animation)
{
    assert(state == (uint8_t *)&g_yoda + 8);
    g_started = animation;
    return state;
}

static void PutJump(uintptr_t address, const void *function)
{
    *(uint8_t *)address = 0xE9;
    *(int32_t *)(address + 1) = (int32_t)((uintptr_t)function - address - 5);
}

/* Part of the exe, so that nothing else can be at the game's addresses: the exe is loaded first, at 0x400000. */
#define GAME_START 0x00500000
#define GAME_END   0x02980000
static uint8_t g_game[GAME_END - 0x00400000];

static void MakeRoom(void)
{
    DWORD old;

    assert((uintptr_t)g_game <= GAME_START && (uintptr_t)g_game + sizeof g_game >= GAME_END);
    assert(VirtualProtect((void *)GAME_START, 0x200000, PAGE_EXECUTE_READWRITE, &old)); /* the functions */
}

static void Land(void)
{
    g_yoda.state = STATE_NONE;
    g_yoda.on_ground = 1;
    g_yoda.air_animation = -1;
}

static void Tick(int pressed, int attack) { JumpJedi(&g_yoda, pressed, 0, JUMP_FLAGS, attack, 0, 0); }

static void Click(uint32_t button)
{
    g_pad.buttons = button;
    Tick(0, 0);
    Tick(0, 0); /* holding it does nothing more */
    g_pad.buttons = 0;
    Tick(0, 0);
    Land();
}

int main(void)
{
    static const int randoms[] = { 0, 21845, 21846, 65535 }, spins[] = { 3, 3, 23, 29 };
    int i;

    MakeRoom();
    PutJump(ADDR_JUMP, Jump);
    PutJump(ADDR_RANDOM, Random);
    PutJump(ADDR_FOLLOW_GUN_MARKS, PutSaberAway);
    PutJump(0x0062E650, StartAnimation);
    *(int16_t *)0x007F18C8 = YODA_ID;
    game_players[0] = &g_yoda;
    game_slots[0].device = 0;
    game_current_area = &g_area;
    for (i = 0; i < DAGOBAH_LEVELS; i++)
        ((int *)0x0087B238)[i] = 100 + i;
    g_area.level = 7;
    g_yoda.id = YODA_ID;
    g_yoda.flags = CHARACTER_PLAYED;
    g_yoda.type = &g_type;
    g_yoda.input = &g_pad;
    g_data.jump_move_scale = STOCK_SCALE;
    g_pad.stick = 1;
    Land();

    Tick(0, 0);
    assert(g_yoda.state == STATE_NONE && g_flags == JUMP_FLAGS); /* he walks */

    Click(BUTTON_LEFT_STICK);
    Tick(0, 0);
    assert(g_hops && g_yoda.state == STATE_NONE && g_data.jump_move_scale == STOCK_SCALE); /* no lightsaber */
    g_yoda.saber_flags = SABER_OUT;
    g_yoda.saber_move = SABER_PUTTING_AWAY;
    Tick(0, 0);
    assert(g_yoda.state == STATE_NONE);
    g_yoda.saber_move = 0;
    for (i = 0; i < COUNT(randoms); i++) {
        g_random = randoms[i];
        Tick(0, 0);
        assert(Spins(&g_yoda) && g_yoda.air_animation == spins[i] && g_started == spins[i]);
        assert(!(g_flags & JUMP_CAN_BACKFLIP));
        Land();
    }
    assert(fabsf(g_data.jump_move_scale * 1.2f - 1.66f) < 0.0001f);

    Tick(0, 0);
    FollowGunMarks(&g_yoda);
    Land();
    FollowGunMarks(&g_yoda);
    assert(g_yoda.saber_move == 0); /* a fall between hops */
    g_yoda.state = STATE_JUMPING + 1;
    FollowGunMarks(&g_yoda);
    assert(g_yoda.saber_move == SABER_PUTTING_AWAY); /* anything else, such as riding */
    g_yoda.saber_move = 0;
    Land();

    Tick(1, 0); /* the player's own jump stays as it is */
    assert(g_yoda.air_animation == ANIMATION_JUMP && g_flags == JUMP_FLAGS);
    Land();
    g_pad.stick = 0;
    Tick(0, 0);
    assert(g_yoda.state == STATE_NONE);
    g_pad.stick = 1;

    Tick(0, 0);
    Tick(0, 1);
    assert(g_yoda.state == STATE_NONE && g_yoda.on_ground); /* ready to strike */
    Land();

    g_area.level = 103; /* Dagobah in Story: he walks, and the switch does nothing */
    Click(BUTTON_LEFT_STICK);
    Tick(0, 0);
    assert(g_hops && g_yoda.state == STATE_NONE && g_data.jump_move_scale == STOCK_SCALE);
    *(int *)0x0093B2A4 = 1; /* Free Play */
    Tick(0, 0);
    assert(Spins(&g_yoda));
    Land();

    Click(BUTTON_LEFT_STICK);
    Tick(0, 0);
    assert(!g_hops && g_yoda.state == STATE_NONE && g_data.jump_move_scale == STOCK_SCALE);
    FollowGunMarks(&g_yoda);
    assert(g_yoda.saber_move == SABER_PUTTING_AWAY); /* as in the game when he walks */
    g_yoda.saber_move = 0;

    g_hops = 1;
    g_yoda.flags = 0; /* nobody plays him */
    Tick(0, 0);
    assert(g_yoda.state == STATE_NONE);
    puts("yoda: ok");
    return 0;
}
