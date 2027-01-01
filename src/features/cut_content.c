/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include <math.h>

#include "features/seat_motion.h"
#include "game/character.h"
#include "game/controls.h"
#include "game/device.h"
#include "game/text_file.h"
#include "support/patch.h"

/* What the first LEGO Star Wars had and The Complete Saga still has the files of. */

#define NO_TYPE  (-1)
#define NO_SOUND (-1)

#define game_yoda_id       AT(const int16_t, 0x007F18C8)
#define game_yoda_ghost_id AT(const int16_t, 0x007F18CC)

static int16_t g_seat_id = NO_TYPE;

/* ===== Text added to the game's files, also to the ones of mods ===== */

static const char *const k_seat_entry[] = { "char_start", "dir \"saucer\"", "file \"saucer\"", "char_end" };

static int __cdecl ReadCharacterList(TextFile *file)
{
    static int next;
    int length = GameReadLine(file);

    if (length)
        return length;
    if (next == COUNT(k_seat_entry)) {
        next = 0;
        return 0;
    }
    file->column = 0;
    strcpy(file->line, k_seat_entry[next++]);
    return (int)strlen(file->line);
}

/* The game plays the "extra" animations while SitsOrHasNoSabers says so. */
static const char k_yoda_text[] =
    "\n"
    "sfx_misc \"Yoda_IntoHover\"\n"
    "sfx_misc \"Yoda_OutHover\"\n"
    "sfx_misc \"Yoda_HoverLp\"\n"
    "anim_start \"hover\"\n action \"extra_idle\"\n anim_end\n"
    "anim_start \"hover\"\n action \"extra_fall\"\n anim_end\n"
    "anim_start \"hoverforward\"\n action \"extra_tiptoe\"\n anim_end\n"
    "anim_start \"hover\"\n action \"extra_jump\"\n anim_end\n"
    "anim_start \"hover\"\n action \"extra_jump2\"\n anim_end\n"
    "anim_start \"hoverland\"\n action \"extra_land\"\n cycle off\n anim_end\n"
    "anim_start \"hoverland\"\n action \"extra_land2\"\n cycle off\n anim_end\n"
    "anim_start \"hoveruseforce\"\n action \"extra_run\"\n no_headturn\n anim_end\n"
    "anim_start \"hoverin\"\n action \"hoverup\"\n no_headturn\n cycle off\n blend_in 0\n anim_end\n"
    "anim_start \"hoverout\"\n action \"hoverdown\"\n no_headturn\n cycle off\n blend_in 0\n anim_end\n";

#define ADDR_OPEN_TEXT      0x004FC900
#define ADDR_OPEN_CHARACTER 0x005896C3
#define CHARACTER_TEXT_SIZE 0x4000

#define game_parsed_id   AT(const int16_t, 0x0095441C)
#define game_parsed_data AT(CharacterData *, 0x00954404)
#define game_second_text AT(const int, 0x009553D0) /* the character's own file, after the one it refers to */
#define game_types       AT(const CharacterType *, 0x0093B274)

static int GameFindType(const char *name) { return CDECL_FN(int, 0x0055B1C0, const char *)(name); }

static int IsYodaId(int id) { return id != NO_TYPE && (id == game_yoda_id || id == game_yoda_ghost_id); }

/* A character's text is in memory by now. What it says itself still wins over the sound set here. */
static TextFile *__cdecl OpenCharacterText(const char *title, char *text, int size)
{
    const char *name = game_types[game_parsed_id].name;

    g_seat_id = (int16_t)GameFindType("saucer");
    if (IsYodaId(game_parsed_id) && !game_second_text && strlen(text) + sizeof k_yoda_text <= CHARACTER_TEXT_SIZE)
        strcat(text, k_yoda_text);
    if (!_strnicmp(name, "battledroid", strlen("battledroid")) && game_parsed_data->shoot_sound == NO_SOUND)
        game_parsed_data->shoot_sound = (int16_t)GameFindSample("BDBlast");
    return CDECL_FN(TextFile *, ADDR_OPEN_TEXT, const char *, char *, int)(title, text, size);
}

/* ===== Loading the seat with Yoda ===== */

/* The game's own list of what to load with a character, such as Indiana Jones's whip. */
static const int16_t *const k_attachments[][2] = {
    { (const int16_t *)0x007F17B8, (const int16_t *)0x007F17BC },
    { (const int16_t *)0x007F17C0, (const int16_t *)0x007F17C4 },
    { (const int16_t *)0x007F17C8, (const int16_t *)0x007F17CC },
    { (const int16_t *)0x007F17D0, (const int16_t *)0x007F17C4 },
    { (const int16_t *)0x007F17D4, (const int16_t *)0x007F17C4 },
    { &game_yoda_id, &g_seat_id },
    { &game_yoda_ghost_id, &g_seat_id },
    { NULL, NULL },
};

static int IsLoaded(int id) { return CDECL_FN(void *, 0x0062DF80, int)(id) != NULL; }

/* In the Cantina, where characters come and go, one owner and attachment are written into the code. */
#define ADDR_LOAD_VISITOR 0x00419FB0
#define game_whip_owner_id AT(int16_t, 0x007F17D4)
#define game_whip_id       AT(int16_t, 0x007F17C4)

static void __cdecl LoadVisitor(void)
{
    int16_t owner = game_whip_owner_id;
    int16_t whip = game_whip_id;
    int yoda = IsLoaded(game_yoda_id) ? game_yoda_id : game_yoda_ghost_id;

    if (g_seat_id != NO_TYPE && IsLoaded(yoda) && !IsLoaded(g_seat_id)) {
        game_whip_owner_id = (int16_t)yoda;
        game_whip_id = g_seat_id;
    }
    CDECL_FN(void, ADDR_LOAD_VISITOR, void)();
    game_whip_owner_id = owner;
    game_whip_id = whip;
}

/* Models that may appear in the Cantina or make room for others; -1 = not this one. */
#define ADDR_LIST_VISITORS 0x00491620
static const uintptr_t k_visitor_lists[] = { 0x00491817, 0x0049195F };

static void THISCALL ListVisitors(int16_t *models)
{
    THISCALL_FN(void, ADDR_LIST_VISITORS, int16_t *)(models);
    if (g_seat_id != NO_TYPE)
        models[g_seat_id] = -1;
}

/* ===== Sitting ===== */

#define PLAYERS            2
#define BUTTON_LEFT_STICK  0x200
#define BUTTON_RIGHT_STICK 0x400

#define ANIMATION_TIPTOE       4 /* Yoda's walk */
#define ANIMATION_SIT_DOWN     72
#define ANIMATION_STAND_UP     73
#define ANIMATION_SEAT_FORWARD 113
#define ANIMATION_SEAT_FORCE   115
#define ANIMATION_SEAT_FALL    116
#define ANIMATION_SEAT_IDLE    117
#define ANIMATION_SEAT_JUMP    120
#define ANIMATION_SEAT_JUMP2   121
#define ANIMATION_JUMPED_OFF   122
#define ANIMATION_SEAT_LAND2   123
#define ANIMATION_JUMP         6
#define ANIMATION_LAND         7
#define ANIMATION_LAND2        10
#define ANIMATION_FORCE        11

static int g_sits; /* all Yodas: the switch is remembered from level to level */
static const Character *g_switching;
static float g_switch_time;
static const Character *g_jumping_off;

static int IsYoda(const Character *character) { return IsYodaId(character->id); }

static void PlayAt(const char *name, const float *position)
{
    int sound = GameFindSample(name);

    if (sound != NO_SOUND)
        GamePlaySampleAt(sound, position);
}

static float GameAnimationLength(int id, int animation)
{
    return (float)CDECL_FN(double, 0x0062E040, int, int, float, float, int)(id, animation, 0.0f, 0.0f, 1);
}

/* PLAYERS = nobody plays him */
static int PlayerOf(const Character *character)
{
    int player;

    for (player = 0; player < PLAYERS && game_players[player] != character; player++)
        ;
    return player;
}

/* The keyboard layouts have no keys for a click of the sticks. */
static int SwitchHeld(const Character *yoda, int player, uint32_t button, int key)
{
    if (IsGamepad(game_slots[player].device))
        return (yoda->input->buttons & button) != 0;
    return (GetAsyncKeyState(key) & 0x8000) && GetForegroundWindow() == game_window;
}

#define ADDR_JUMP          0x00562570
#define JUMP_CAN_BACKFLIP  2 /* flags */

/* The last arguments are those of the game's call for Jedi. */
static void GameJump(Character *character, int pressed, int held, int flags, int attack, int a, int b)
{
    CDECL_FN(void, ADDR_JUMP, Character *, int, int, int, int, int, int)(character, pressed, held, flags, attack, a, b);
}

static void GamePutSaberAway(Character *character, int with_sound)
{
    CDECL_FN(void, 0x0058D930, Character *, int)(character, with_sound);
}

/* mov eax, [esp+4]; mov cx, [eax+1064h]: Grievous with his sabers put away */
#define ADDR_HAS_NO_SABERS 0x00428EF0
#define HAS_NO_SABERS_HEAD 11

static int (__cdecl *g_has_no_sabers)(const Character *);

#define game_dagobah_levels ((const int *)0x0087B238) /* Dagobah_A to Dagobah_E */
#define DAGOBAH_LEVELS      5
#define game_free_play      AT(const int, 0x0093B2A4) /* also in challenges; 0 in Story and Super Story */

/* No seat and no hops there. The switches stay as they are for the next level. */
static int InDagobahStory(void)
{
    int level = LevelOf(game_current_area);
    int i;

    for (i = 0; i < DAGOBAH_LEVELS; i++) {
        if (!game_free_play && level && level == game_dagobah_levels[i])
            return 1;
    }
    return 0;
}

/* Yoda stands up to fight. */
static int __cdecl SitsOrHasNoSabers(const Character *character)
{
    if (!IsYoda(character))
        return g_has_no_sabers(character);
    return g_sits && IsLoaded(g_seat_id) && !InDagobahStory() &&
           (!(character->saber_flags & SABER_OUT) || character->saber_move == SABER_PUTTING_AWAY);
}

static void GetIn(const Character *yoda)
{
    g_sits = 1;
    g_switching = yoda;
    g_switch_time = GameAnimationLength(yoda->id, ANIMATION_SIT_DOWN);
    PlayAt("Yoda_IntoHover", yoda->sound_position);
}

static void GetOut(const Character *yoda)
{
    g_sits = 0;
    g_jumping_off = yoda;
    PlayAt("Yoda_OutHover", yoda->sound_position);
}

/* With the lightsaber out he always sits down. A jump gets him out, as in the first game. */
static void SwitchSeat(Character *yoda)
{
    static int was_held[PLAYERS], was_jumping[PLAYERS];
    int player = PlayerOf(yoda);
    int held, jumping;

    if (player == PLAYERS || !IsPlayed(yoda) || !yoda->input || InDagobahStory())
        return;
    held = SwitchHeld(yoda, player, BUTTON_RIGHT_STICK, 'Y');
    jumping = yoda->state == STATE_JUMPING;
    if (jumping && !was_jumping[player] && SitsOrHasNoSabers(yoda)) {
        GetOut(yoda);
    } else if (held && !was_held[player]) {
        if (yoda->saber_flags & SABER_OUT) {
            GamePutSaberAway(yoda, 1);
            GetIn(yoda);
        } else if (g_sits) {
            GetOut(yoda);
            GameJump(yoda, 1, 1, 0, 0, 0, -1);
        } else {
            GetIn(yoda);
        }
    }
    was_held[player] = held;
    was_jumping[player] = yoda->state == STATE_JUMPING;
}

/* As in the first game: he somersaults off the seat and has his own way to land. */
static void AnimateSwitch(Character *yoda)
{
    int animation = yoda->animation;

    if (yoda == g_switching && g_switch_time > 0) {
        g_switch_time -= game_frame_time;
        if (g_sits && (animation == ANIMATION_SEAT_IDLE || animation == ANIMATION_SEAT_FORWARD))
            yoda->animation = ANIMATION_SIT_DOWN;
    }
    if (yoda == g_jumping_off) {
        if (animation == ANIMATION_JUMP || animation == ANIMATION_SEAT_JUMP)
            yoda->animation = ANIMATION_STAND_UP;
        else if (animation == ANIMATION_LAND || animation == ANIMATION_LAND2)
            yoda->animation = ANIMATION_JUMPED_OFF;
        else
            g_jumping_off = NULL;
    } else if (animation == ANIMATION_JUMPED_OFF || animation == ANIMATION_SEAT_LAND2) {
        yoda->animation = ANIMATION_SEAT_IDLE;
    } else if (animation == ANIMATION_FORCE && SitsOrHasNoSabers(yoda)) {
        yoda->animation = ANIMATION_SEAT_FORCE;
    }
}

/* The somersault off the seat is not one of these. */
static int IsSeated(int animation)
{
    return animation == ANIMATION_SIT_DOWN || animation == ANIMATION_SEAT_IDLE || animation == ANIMATION_SEAT_FORWARD ||
           animation == ANIMATION_SEAT_FORCE || animation == ANIMATION_SEAT_FALL || animation == ANIMATION_SEAT_JUMP ||
           animation == ANIMATION_SEAT_JUMP2;
}

/* As in the first game: his running speed there, in three steps of the stick. */
#define SEAT_SPEED 1.66f
static float SeatSpeed(const Character *yoda)
{
    float push = yoda->input ? yoda->input->stick / yoda->type->data->run_speed : 1;

    return push < 0.32f ? SEAT_SPEED / 3 : push < 0.77f ? SEAT_SPEED * 2 / 3 : SEAT_SPEED;
}

#define SEAT_LIFT  0.175f /* also the first game's */
#define LIFT_SPEED 0.6f   /* per second */

static float g_lifts[PLAYERS + 1]; /* the last one for all that nobody plays */

static float *LiftOf(const Character *yoda) { return &g_lifts[PlayerOf(yoda)]; }

static void Float(const Character *yoda)
{
    static float hobble, seat_speed;
    CharacterData *data = yoda->type->data;
    int sits = IsSeated(GameAnimationOf(yoda));
    float *lift = LiftOf(yoda);
    float step = LIFT_SPEED * game_frame_time;

    *lift += max(-step, min(step, (sits ? SEAT_LIFT : 0) - *lift));
    /* With the stick he only hobbles. The game reads the speed right from the type's data. */
    if (data->tiptoe_speed != seat_speed)
        hobble = data->tiptoe_speed;
    seat_speed = SeatSpeed(yoda);
    data->tiptoe_speed = sits ? seat_speed : hobble;
}

/* push esi; mov esi, [esp+8]: picks the animation of a Jedi */
#define ADDR_ANIMATE_JEDI 0x004A9B80
#define ANIMATE_JEDI_HEAD 5

static void (__cdecl *g_animate_jedi)(Character *);

static void __cdecl AnimateJedi(Character *character)
{
    if (!IsYoda(character) || !IsLoaded(g_seat_id)) {
        g_animate_jedi(character);
        return;
    }
    SwitchSeat(character);
    g_animate_jedi(character);
    AnimateSwitch(character);
    Float(character);
    if (IsSeated(GameAnimationOf(character)))
        PlayAt("Yoda_HoverLp", character->position);
}

/* ===== Hopping ===== */

/* In the first game Yoda does not walk with his lightsaber out: whenever he touches the ground he jumps on, with one
 * of three spins. The Complete Saga still has them, as run, run2 and run3. Here a switch turns it on. */
static const int16_t k_spins[] = { 3, 23, 29 };

/* The first game's speed; the game has 1.2 in its code. No macro: x87 code would compare it unrounded. */
static const float k_hop_scale = 1.66f / 1.2f;

static int g_hops; /* all Yodas, as g_sits */

static void GameStartAnimation(Character *character, int animation)
{
    CDECL_FN(void *, 0x0062E650, void *, int)((uint8_t *)character + 8, animation);
}

static int Hops(const Character *yoda)
{
    return g_hops && !InDagobahStory() && (yoda->saber_flags & SABER_OUT) && yoda->saber_move != SABER_PUTTING_AWAY;
}

static int Spins(const Character *yoda)
{
    int animation = yoda->air_animation;

    return yoda->state == STATE_JUMPING &&
           (animation == k_spins[0] || animation == k_spins[1] || animation == k_spins[2]);
}

static void SwitchHops(const Character *yoda)
{
    static int was_held[PLAYERS];
    int player = PlayerOf(yoda);
    int held;

    if (player == PLAYERS)
        return;
    held = SwitchHeld(yoda, player, BUTTON_LEFT_STICK, 'T');
    if (held && !was_held[player] && !InDagobahStory() && !SitsOrHasNoSabers(yoda))
        g_hops = !g_hops;
    was_held[player] = held;
}

static void SetHopSpeed(const Character *yoda)
{
    CharacterData *data = yoda->type->data;
    static float stock;

    if (data->jump_move_scale != k_hop_scale)
        stock = data->jump_move_scale;
    data->jump_move_scale = Hops(yoda) ? k_hop_scale : stock;
}

static void __cdecl JumpJedi(Character *character, int pressed, int held, int flags, int attack, int a, int b)
{
    int hops = 0;

    if (IsYoda(character) && IsPlayed(character) && character->input) {
        SwitchHops(character);
        SetHopSpeed(character);
        /* A strike ends the spin. The game starts it later in this tick, but only for those on the ground. */
        if (attack && Spins(character) && (character->saber_flags & SABER_OUT)) {
            character->state = STATE_NONE;
            character->on_ground = 1;
        }
        hops = Hops(character) && !pressed && !attack && character->state == STATE_NONE && character->on_ground &&
               character->input->stick > 0;
    }
    GameJump(character, pressed || hops, held, hops ? flags & ~JUMP_CAN_BACKFLIP : flags, attack, a, b);
    if (hops && character->state == STATE_JUMPING) {
        character->air_animation = k_spins[GameRandom() * COUNT(k_spins) / 65536];
        GameStartAnimation(character, character->air_animation);
    }
}

/* Puts the lightsaber away during animations marked gun_off. */
#define ADDR_FOLLOW_GUN_MARKS 0x0058DD90

/* A spin that ends above the ground turns into the fall, which is marked: without the lightsaber he would walk on. */
static void __cdecl FollowGunMarks(Character *character)
{
    if (IsYoda(character) && IsPlayed(character) && Hops(character) &&
        (character->state == STATE_NONE || character->state == STATE_JUMPING))
        return;
    CDECL_FN(void, ADDR_FOLLOW_GUN_MARKS, Character *)(character);
}

/* ===== Drawing the seat ===== */

#define ADDR_DRAW_ATTACHMENT  0x0041E1C0
#define ADDR_DRAW_ATTACHMENTS 0x0041E2C0
static const uintptr_t k_draws[] = { 0x0041E73A, 0x0041EFB6 };

/* Also draws the reflection. Without a pose the model stands still. */
static void GameDrawAttachment(const Character *character, int id, const void *joints, const float *matrix)
{
    int joint = -1; /* the matrix instead */

    __asm__ volatile("pushl $0\n\t"
                     "pushl %[joints]\n\t"
                     "pushl %[id]\n\t"
                     "pushl %[character]\n\t"
                     "call *%[draw]\n\t"
                     "addl $16, %%esp"
                     : "+a"(joint), "+d"(matrix)
                     : [joints] "S"(joints), [id] "D"(id), [character] "b"(character), [draw] "c"(ADDR_DRAW_ATTACHMENT)
                     : "memory", "cc");
}

static void Mix(float *pose, const float *a, const float *b, float share_of_b)
{
    int i;

    for (i = 0; i < POSE_SIZE; i++)
        pose[i] = a[i] + (b[i] - a[i]) * share_of_b;
}

#define FULL_TURN 6.2831853f

/* time counts from 1 */
static void PoseSeat(float *pose, int animation, float time)
{
    SeatMotion motion = animation == ANIMATION_SIT_DOWN       ? SEAT_IN
                        : animation == ANIMATION_STAND_UP     ? SEAT_OUT
                        : animation == ANIMATION_SEAT_FORWARD ? SEAT_FORWARD
                        : animation == ANIMATION_SEAT_FORCE   ? SEAT_FORCE
                                                              : SEAT_HOVER;
    int shows = IsSeated(animation) || animation == ANIMATION_STAND_UP;

    if (shows && PoseAt(pose, motion, time - 1)) {
        if (motion == SEAT_IN)
            pose[POSE_PITCH] -= FULL_TURN; /* it ends a turn ahead of the others, which would show in the blending */
        return;
    }
    memset(pose, 0, POSE_SIZE * sizeof *pose);
    if (IsSeated(animation))
        pose[POSE_SCALE] = pose[POSE_SCALE_Y] = pose[POSE_SCALE_Z] = 1;
}

static void Turn(float *a, float *b, float angle)
{
    float old = *a;

    *a = old * cosf(angle) - *b * sinf(angle);
    *b = old * sinf(angle) + *b * cosf(angle);
}

/* matrix = scale, turns and position of the pose, all within base */
static void PlaceSeat(float *matrix, const float *pose, const float *base)
{
    int row, axis;

    memcpy(matrix, base, 16 * sizeof *matrix);
    for (row = 0; row < 4; row++) {
        float v[3] = { 0, 0, 0 };

        if (row < 3) {
            v[row] = pose[POSE_SCALE + row];
            Turn(&v[1], &v[2], -pose[POSE_PITCH]); /* z points backward here, in the files forward */
            Turn(&v[2], &v[0], -pose[POSE_YAW]);
            Turn(&v[0], &v[1], pose[POSE_ROLL]);
        } else {
            v[0] = pose[POSE_X];
            v[1] = pose[POSE_Y];
            v[2] = -pose[POSE_Z];
        }
        for (axis = 0; axis < 3; axis++)
            matrix[4 * row + axis] = v[0] * base[axis] + v[1] * base[4 + axis] + v[2] * base[8 + axis] +
                                     (row == 3 ? base[12 + axis] : 0);
    }
}

static void DrawSeat(const Character *yoda, const void *joints)
{
    const AnimationState *state = AnimationStateOf(yoda);
    float pose[POSE_SIZE];
    float base[16], matrix[16];

    if (state->blends) {
        float from[POSE_SIZE], to[POSE_SIZE];

        PoseSeat(from, state->from, state->from_time);
        PoseSeat(to, state->to, state->to_time);
        Mix(pose, from[POSE_SCALE] > 0 ? from : to, to, state->blend_time / state->blend_length);
    } else {
        PoseSeat(pose, state->animation, state->time);
    }
    if (pose[POSE_SCALE] < 0.02f)
        return;
    memcpy(base, yoda->matrix, sizeof base);
    base[13] += *LiftOf(yoda);
    PlaceSeat(matrix, pose, base);
    GameDrawAttachment(yoda, g_seat_id, joints, matrix);
}

static void __cdecl DrawAttachments(const Character *character, const void *joints)
{
    CDECL_FN(void, ADDR_DRAW_ATTACHMENTS, const Character *, const void *)(character, joints);
    if (IsYoda(character) && IsLoaded(g_seat_id))
        DrawSeat(character, joints);
}

#define ADDR_DRAW_CHARACTER 0x0041CB50

/* Only the picture floats: he still stands on the floor for the rest of the game. */
static int __cdecl DrawCharacter(void *model, void *pose, const float *matrix, const void *second, const float *reflection,
                                 void *joints, Character *character, int layers)
{
    float lift = IsYoda(character) ? *LiftOf(character) : 0;
    int drawn;

    character->matrix[13] += lift;
    character->reflection[13] -= lift;
    drawn = CDECL_FN(int, ADDR_DRAW_CHARACTER, void *, void *, const float *, const void *, const float *, void *,
                     Character *, int)(model, pose, matrix, second, reflection, joints, character, layers);
    character->matrix[13] -= lift;
    character->reflection[13] += lift;
    return drawn;
}

static const uintptr_t k_list_reads[] = { 0x00630867, 0x00630A52 };

static const PatchEntry k_cut_content_patches[] = {
    { SITES(k_list_reads), CALLS(ADDR_READ_LINE), CALL_TO(ReadCharacterList) },
    { SITE(ADDR_OPEN_CHARACTER), CALLS(ADDR_OPEN_TEXT), CALL_TO(OpenCharacterText) },
    { SITE(0x004896F8), HOLDS(0xA1, 0xD8, 0x17, 0x7F, 0x00), ADDRESS_AT(1, &k_attachments[0][0]) },
    { SITE(0x00489701), HOLDS(0xBE, 0xDC, 0x17, 0x7F, 0x00), ADDRESS_AT(1, &k_attachments[0][1]) },
    { SITE(0x0048B577), HOLDS(0x68, 0xD8, 0x17, 0x7F, 0x00), ADDRESS_AT(1, &k_attachments[0][0]) },
    { SITE(0x0047CF81), CALLS(ADDR_LOAD_VISITOR), CALL_TO(LoadVisitor) },
    { SITES(k_visitor_lists), CALLS(ADDR_LIST_VISITORS), CALL_TO(ListVisitors) },
    { SITE(ADDR_ANIMATE_JEDI), HOLDS(0x56, 0x8B, 0x74, 0x24, 0x08),
      DETOUR(AnimateJedi, ANIMATE_JEDI_HEAD, &g_animate_jedi) },
    { SITE(ADDR_HAS_NO_SABERS), HOLDS(0x8B, 0x44, 0x24, 0x04, 0x66, 0x8B, 0x88, 0x64, 0x10, 0x00, 0x00),
      DETOUR(SitsOrHasNoSabers, HAS_NO_SABERS_HEAD, &g_has_no_sabers) },
    { SITE(0x004B364C), CALLS(ADDR_JUMP), CALL_TO(JumpJedi) },
    { SITE(0x00418F86), CALLS(ADDR_FOLLOW_GUN_MARKS), CALL_TO(FollowGunMarks) },
    { SITE(0x0041F523), CALLS(ADDR_DRAW_CHARACTER), CALL_TO(DrawCharacter) },
    { SITES(k_draws), CALLS(ADDR_DRAW_ATTACHMENTS), CALL_TO(DrawAttachments) },
};

const Feature k_cut_content_feature = {
    .name = "Yoda's seat and the battle droid blaster",
    PATCHES(k_cut_content_patches),
    .finish = LoadSeatMotions,
};
