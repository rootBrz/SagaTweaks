/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

typedef struct CharacterData {
    uint8_t unknown_0[20];
    float tiptoe_speed;
    uint8_t unknown_24[4];
    float run_speed;
    uint8_t unknown_32[4];
    float gravity; /* negative */
    uint8_t unknown_40[92];
    float jump_move_scale; /* jump_move_speed_scale */
    uint8_t unknown_136[92];
    int16_t shoot_sound; /* -1 = the one of the weapon */
    uint8_t unknown_230[2];
    int16_t idle_sound; /* -1 = none */
    uint8_t unknown_234[52];
    uint8_t idle_pause;
} CharacterData;
CHECK_FIELD(CharacterData, tiptoe_speed, 20);
CHECK_FIELD(CharacterData, run_speed, 28);
CHECK_FIELD(CharacterData, gravity, 36);
CHECK_FIELD(CharacterData, jump_move_scale, 132);
CHECK_FIELD(CharacterData, shoot_sound, 0xE4);
CHECK_FIELD(CharacterData, idle_sound, 0xE8);
CHECK_FIELD(CharacterData, idle_pause, 0x11E);

typedef struct CharacterType {
    uint8_t unknown_0[4];
    uint8_t flags;
    uint8_t unknown_5[7];
    const char *name; /* of its files */
    uint8_t unknown_16[20];
    CharacterData *data;
    uint8_t unknown_40[36];
} CharacterType;
CHECK_FIELD(CharacterType, flags, 4);
CHECK_FIELD(CharacterType, name, 12);
CHECK_FIELD(CharacterType, data, 36);
CHECK_SIZE(CharacterType, 76);

#define TYPE_HOVER_JUMP 0x40 /* astromech droids */

typedef struct Crank {
    uint8_t unknown_0[124];
    uint16_t angle; /* 65536 per turn */
    uint8_t unknown_126[2];
    uint16_t previous_angle;
    uint8_t unknown_130[2];
    uint32_t flags;
} Crank;
CHECK_FIELD(Crank, angle, 124);
CHECK_FIELD(Crank, previous_angle, 128);
CHECK_FIELD(Crank, flags, 132);

typedef struct PadInput {
    uint8_t unknown_0[4];
    uint32_t buttons;
    uint8_t unknown_8[32];
    float stick; /* how far it is pushed, as a speed of the character */
} PadInput;
CHECK_FIELD(PadInput, stick, 40);

/* Times are in frames of 1/30 s and count from 1. */
typedef struct AnimationState {
    float time;
    uint8_t unknown_4[4];
    float blend_time;
    float blend_length;
    float from_time;
    float to_time;
    uint8_t unknown_24[25];
    uint8_t blends;
    int16_t from;
    int16_t to;
    int16_t animation; /* while it does not blend */
} AnimationState;
CHECK_FIELD(AnimationState, blends, 49);
CHECK_FIELD(AnimationState, animation, 54);

typedef struct Character {
    uint8_t unknown_0[66];
    int16_t animation; /* the one to play next */
    uint8_t unknown_68[16];
    const CharacterType *type;
    uint8_t unknown_88[4];
    float position[3];
    float velocity[3];
    uint8_t unknown_116[16];
    float unknown_132;
    uint8_t unknown_136[32];
    float height_scale;
    uint8_t unknown_172[12];
    float matrix[16];
    uint8_t unknown_248[64];
    float reflection[16];
    uint8_t unknown_376[28];
    float unknown_404;
    uint8_t unknown_408[4];
    float sound_position[3];
    uint8_t unknown_424[84];
    uint32_t flags;
    uint8_t unknown_512[28];
    float floor_height;
    uint8_t unknown_544[94];
    int16_t unknown_638;
    uint8_t unknown_640;
    int8_t on_ground;
    uint8_t unknown_642[1226];
    float unknown_1868;
    uint8_t unknown_1872[44];
    float crawl_time;
    uint8_t unknown_1920[4];
    float crawl_duration;
    uint8_t unknown_1928[16];
    Crank *crank;
    uint8_t unknown_1948[14];
    int16_t air_animation; /* of the jump */
    uint8_t unknown_1964[7];
    int8_t crawl_from;
    int8_t crawl_to;
    int8_t state;
    int8_t grip;
    uint8_t unknown_1975;
    uint8_t unknown_1976;
    uint8_t unknown_1977[1259];
    const PadInput *input;
    uint8_t unknown_3240[284];
    float wall_push_time;
    uint8_t unknown_3528[90];
    uint8_t saber_flags;
    uint8_t unknown_3619[15];
    int8_t hover_phase;
    int8_t saber_move;
    uint8_t unknown_3636[184];
    uint32_t script_flags;
    uint8_t unknown_3824[256];
    float height_offset;
    uint8_t unknown_4084[92];
    uint8_t sweep_flags[20];
    int16_t id; /* of its type */
    uint8_t unknown_4198[114];
} Character;
CHECK_FIELD(Character, animation, 66);
CHECK_FIELD(Character, type, 84);
CHECK_FIELD(Character, position, 92);
CHECK_FIELD(Character, velocity, 104);
CHECK_FIELD(Character, unknown_132, 132);
CHECK_FIELD(Character, height_scale, 168);
CHECK_FIELD(Character, matrix, 184);
CHECK_FIELD(Character, reflection, 312);
CHECK_FIELD(Character, unknown_404, 404);
CHECK_FIELD(Character, sound_position, 412);
CHECK_FIELD(Character, flags, 508);
CHECK_FIELD(Character, floor_height, 540);
CHECK_FIELD(Character, unknown_638, 638);
CHECK_FIELD(Character, on_ground, 641);
CHECK_FIELD(Character, unknown_1868, 1868);
CHECK_FIELD(Character, crawl_time, 1916);
CHECK_FIELD(Character, crawl_duration, 1924);
CHECK_FIELD(Character, crank, 1944);
CHECK_FIELD(Character, air_animation, 1962);
CHECK_FIELD(Character, crawl_from, 1971);
CHECK_FIELD(Character, state, 1973);
CHECK_FIELD(Character, unknown_1976, 1976);
CHECK_FIELD(Character, input, 3236);
CHECK_FIELD(Character, wall_push_time, 3524);
CHECK_FIELD(Character, saber_flags, 3618);
CHECK_FIELD(Character, hover_phase, 3634);
CHECK_FIELD(Character, saber_move, 3635);
CHECK_FIELD(Character, script_flags, 3820);
CHECK_FIELD(Character, height_offset, 4080);
CHECK_FIELD(Character, sweep_flags, 4176);
CHECK_FIELD(Character, id, 4196);
CHECK_SIZE(Character, 4312);

#define CHARACTER_PLAYED 0x80 /* flags: a player controls it */
#define CHARACTER_BOSS   0x8000000 /* script_flags: set by the script command SetBoss */
#define STATE_NONE       (-1) /* stands or walks */
#define STATE_JUMPING    0

#define SABER_OUT          1 /* saber_flags */
#define SABER_PUTTING_AWAY 2 /* saber_move */

#define HOVER_RISING  1
#define HOVER_FALLING 3

#define MAX_PLAYERS 4

#define game_players         ARRAY_AT(Character *, 0x0093D7F0)
#define game_character_count AT(int, 0x0093D500)
#define game_characters      AT(Character *, 0x0093D504)
#define game_darth_vader_id  AT(const int16_t, 0x007F199C)
#define game_grievous_id     AT(const int16_t, 0x007F1968)
#define game_atat_id         AT(const int16_t, 0x007F1914)
#define game_state_cranking  AT(int, 0x00802850) /* the id of that state, -1 = none */

static inline int IsPlayed(const Character *character) { return character && (character->flags & CHARACTER_PLAYED); }

/* The character a position pointer from the game belongs to. */
static inline Character *CharacterAt(float *position)
{
    return (Character *)((uint8_t *)position - offsetof(Character, position));
}

static inline void GameDropPlayer(int player) { CDECL_FN(void, 0x00427CD0, int, int, int, int)(player, 1, 0, 0); }

static inline void GameIdleSound(Character *character, int sound, float pause)
{
    CDECL_FN(void, 0x00547CB0, Character *, int, float)(character, sound, pause);
}

/* An entry of Audio.cfg. */
typedef struct Sample {
    uint8_t unknown_0[28];
    float pitch_random; /* rolled on every call, also for a loop that already plays */
    float volume_random;
    float near_range; /* full volume up to here; both 0 = the defaults, 2 and 15 */
    float far_range;  /* silent from here */
    uint8_t unknown_44[20];
} Sample;
CHECK_FIELD(Sample, pitch_random, 28);
CHECK_FIELD(Sample, volume_random, 32);
CHECK_FIELD(Sample, near_range, 36);
CHECK_FIELD(Sample, far_range, 40);
CHECK_SIZE(Sample, 64);

#define game_samples AT(Sample *, 0x02947B74)

/* The index of a sample, -1 = none. */
static inline int GameFindSample(const char *name) { return CDECL_FN(int, 0x00650DC0, const char *)(name); }

/* A loop stops 133 ms after the last call with the same position pointer. */
static inline void GamePlaySampleAt(int sample, const float *position)
{
    CDECL_FN(void, 0x00681E90, int, const float *)(sample, position);
}

typedef struct AnimationEffect {
    uint8_t unknown_0[40];
    int16_t sound; /* -1 = none */
} AnimationEffect;
CHECK_FIELD(AnimationEffect, sound, 0x28);

#define ANIMATION_IDLE        1
#define ANIMATION_WEAPON_IDLE 25
#define ANIMATION_BLOCK_1     26
static inline const AnimationState *AnimationStateOf(const Character *character)
{
    return (const AnimationState *)((const uint8_t *)character + 8);
}

static inline int GameAnimationOf(const Character *character)
{
    return CDECL_FN(int, 0x0062F1A0, const void *)((const uint8_t *)character + 8);
}

#define ADDR_JUMP_SOUND 0x00547F30
#define ADDR_LAND_SOUND 0x00548020
#define JUMP_BACKFLIP   2
#define JUMP_SLAM       4
#define LAND_SLAM       2

#define ADDR_IDLE_UPDATE 0x004B6B80
static inline void GameIdleUpdate(Character *character) { CDECL_FN(void, ADDR_IDLE_UPDATE, Character *)(character); }

typedef struct ObstacleAnimation {
    uint8_t unknown_0[12];
    int state; /* a floor button: 0 up, 1 pressing, 2 down, 3 releasing */
} ObstacleAnimation;

typedef struct Obstacle {
    uint8_t unknown_0[28];
    float position[3];
    uint8_t unknown_40[12];
    const ObstacleAnimation *animation;
    uint32_t target;
    float hold_time;
    float time_left;
    uint8_t unknown_68[77];
    int8_t type;
    uint8_t unknown_146[6];
    int triggered;
    uint32_t flags;
} Obstacle;
CHECK_FIELD(Obstacle, position, 28);
CHECK_FIELD(Obstacle, animation, 52);
CHECK_FIELD(Obstacle, target, 56);
CHECK_FIELD(Obstacle, hold_time, 60);
CHECK_FIELD(Obstacle, time_left, 64);
CHECK_FIELD(Obstacle, type, 145);
CHECK_FIELD(Obstacle, triggered, 152);
CHECK_SIZE(Obstacle, 160);

#define OBSTACLE_BUTTON   2
#define OBSTACLE_BUTTON_2 6

typedef struct ObstacleEntry {
    const Obstacle *obstacle;
    int unknown_4;
} ObstacleEntry;

typedef struct ObstacleGroup {
    uint8_t unknown_0[4];
    int count;
    uint8_t unknown_8[4];
    const ObstacleEntry *entries;
    uint8_t unknown_16[4];
} ObstacleGroup;
CHECK_FIELD(ObstacleGroup, count, 4);
CHECK_FIELD(ObstacleGroup, entries, 12);
CHECK_SIZE(ObstacleGroup, 20);

#define game_obstacle_group AT(int, 0x00802644)

/* A sprite that flies over the screen, such as a stud on its way to a counter. */
typedef struct Effect {
    uint8_t unknown_0[136];
    float end[3];
    float start[3];
    float current[3];
    float scales[4]; /* the last one is the start size, a fraction of the screen's width */
    float progress;
    float duration;
    uint8_t unknown_196[20];
    uint32_t flags;
    uint8_t unknown_220[28];
    uint8_t active;
    uint8_t unknown_249[27];
} Effect;
CHECK_FIELD(Effect, end, 136);
CHECK_FIELD(Effect, start, 148);
CHECK_FIELD(Effect, current, 160);
CHECK_FIELD(Effect, scales, 172);
CHECK_FIELD(Effect, progress, 188);
CHECK_FIELD(Effect, flags, 216);
CHECK_FIELD(Effect, active, 248);
CHECK_SIZE(Effect, 276);

#define MAX_EFFECTS 128
#define EFFECT_STUD 0x12D
#define EFFECT_ENDS_ON_HUD 8

#define game_effects ARRAY_AT(Effect, 0x00947BC0)

static inline int IsFlyingStud(const Effect *effect)
{
    return effect->active && (effect->flags & EFFECT_STUD) == EFFECT_STUD;
}

#define ADDR_DRAW_EFFECTS 0x00561400
static inline void GameDrawEffects(void) { CDECL_FN(void, ADDR_DRAW_EFFECTS, void)(); }
