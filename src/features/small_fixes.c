/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include "game/character.h"
#include "game/text_file.h"
#include "settings.h"
#include "support/patch.h"

/* ===== Hover attack ===== */

static int IsStuckRising(const Character *character)
{
    if (!character->type || !(character->type->flags & TYPE_HOVER_JUMP))
        return 0;
    return character->hover_phase == HOVER_RISING && character->on_ground && character->state != STATE_JUMPING;
}

/* An astromech droid that lands before the top of its hover keeps rising by its own account, and cannot zap. */
void HoverAttackFrame(void)
{
    int i;

    if (!game_characters)
        return;
    for (i = 0; i < game_character_count; i++)
        if (IsStuckRising(&game_characters[i]))
            game_characters[i].hover_phase = HOVER_FALLING;
}

/* ===== Jawa sound ===== */

#define ADDR_JAWA_SOUND_CALL 0x004B3D2C

#define NO_SOUND (-1)

/* Jawas pass sound 0, a menu sound, where every other character passes the one of its type. */
static void __cdecl PlaySoundOfType(Character *character, int sound, float pause)
{
    const CharacterData *data = character->type->data;

    (void)sound;
    (void)pause;
    if (data->idle_sound != NO_SOUND)
        GameIdleSound(character, data->idle_sound, (float)data->idle_pause);
}

static const PatchEntry k_jawa_sound_patches[] = {
    { SITE(ADDR_JAWA_SOUND_CALL), HOLDS(0xE8, 0x7F, 0x3F, 0x09, 0x00), CALL_TO(PlaySoundOfType) },
};

const Feature k_jawa_sound_feature = {
    .name = "Jawa idle sound",
    PATCHES(k_jawa_sound_patches),
};

/* ===== Vader's breathing, Grievous's sounds, the AT-AT standing up ===== */

/* The game loads all of these with the three, but plays nothing for Vader and the AT-AT and the Jedi's sounds for
 * Grievous. */
#define SPIN_BLOCK "GrievSpinBlock"

static int IsSpinBlocking(const Character *character)
{
    return character->id == game_grievous_id && GameAnimationOf(character) == ANIMATION_BLOCK_1;
}

static void KeepLoopPlaying(const char *name, const Character *character, float near_range, float far_range)
{
    int loop = GameFindSample(name);

    if (loop == NO_SOUND)
        return;
    game_samples[loop].pitch_random = 0.0f;
    game_samples[loop].volume_random = 0.0f;
    game_samples[loop].near_range = near_range;
    game_samples[loop].far_range = far_range;
    GamePlaySampleAt(loop, character->position);
}

/* As in LEGO Star Wars II, whose sound list also has these ranges: a boss is heard from far away. */
static void Breathe(const Character *character)
{
    int animation = GameAnimationOf(character);

    if (animation != ANIMATION_IDLE && animation != ANIMATION_WEAPON_IDLE)
        return;
    if (character->script_flags & CHARACTER_BOSS)
        KeepLoopPlaying("VaderBreatheLpFar", character, 10.0f, 50.0f);
    else
        KeepLoopPlaying("VaderBreatheLp", character, 1.0f, 5.0f);
}

static void __cdecl IdleUpdateWithLoops(Character *character)
{
    GameIdleUpdate(character);
    if (g_settings.vader_breathing && character->id == game_darth_vader_id)
        Breathe(character);
    if (IsSpinBlocking(character))
        KeepLoopPlaying(SPIN_BLOCK, character, 0.0f, 0.0f);
}

/* A character out of view gets the full update every tenth frame, and the second call on the others. */
static const uintptr_t k_idle_updates[] = { 0x00418B98, 0x00435465 };

/* mov ecx, [esp+4]; mov eax, [ecx+54h] and push esi; mov esi, [esp+0Ch] */
#define JUMP_SOUND_HEAD 7
#define LAND_SOUND_HEAD 5

typedef void(__cdecl *MoveSoundFn)(Character *, int);

static MoveSoundFn g_jump_sound;
static MoveSoundFn g_land_sound;

static void PlayMove(Character *character, int move, const char *grievous_sound, MoveSoundFn stock)
{
    int sound = NO_SOUND;

    if (grievous_sound && character->id == game_grievous_id)
        sound = GameFindSample(grievous_sound);
    if (sound == NO_SOUND)
        stock(character, move);
    else
        GamePlaySampleAt(sound, character->sound_position);
}

static void __cdecl PlayJump(Character *character, int move)
{
    const char *sound = move == JUMP_BACKFLIP ? "GrievRollBack" : move == JUMP_SLAM ? "GrievJumpSlam" : NULL;

    PlayMove(character, move, sound, g_jump_sound);
}

static void __cdecl PlayLanding(Character *character, int move)
{
    PlayMove(character, move, move == LAND_SLAM ? "GrievX2Slam" : NULL, g_land_sound);
}

/* push esi; mov esi, [esp+8] */
#define ADDR_ACTIVATE 0x004327A0
#define ACTIVATE_HEAD 5

typedef void(__cdecl *ActivateFn)(Character *);

static ActivateFn g_activate;

/* Starts the animation "activate", which an AT-ST has too. The ranges are those of LEGO Star Wars II. */
static void __cdecl Activate(Character *character)
{
    int sound;

    g_activate(character);
    if (character->id != game_atat_id)
        return;
    sound = GameFindSample("AT_AT_Activate");
    if (sound == NO_SOUND)
        return;
    game_samples[sound].near_range = 10.0f;
    game_samples[sound].far_range = 40.0f;
    GamePlaySampleAt(sound, character->sound_position);
}

/* movzx ecx, word [eax+28h]; cmp cx, -1: the sound of an animation effect (eax) of a character (esi) */
#define ADDR_EFFECT_SOUND 0x0062D290
#define EFFECT_SOUND_SIZE 8

/* The saber hits of the block animation make way for the loop. */
static int __cdecl EffectSound(const Character *character, const AnimationEffect *effect)
{
    if (IsSpinBlocking(character) && GameFindSample(SPIN_BLOCK) != NO_SOUND)
        return NO_SOUND;
    return effect->sound;
}

/* The code around it still needs eax and edx, and the flags of the comparison. */
static void __attribute__((naked)) EffectSoundThunk(void)
{
    __asm__("pushl %%edx\n\t"
            "pushl %%eax\n\t"
            "pushl %%eax\n\t"
            "pushl %%esi\n\t"
            "call %P0\n\t"
            "addl $8, %%esp\n\t"
            "movzwl %%ax, %%ecx\n\t"
            "popl %%eax\n\t"
            "popl %%edx\n\t"
            "cmpw $-1, %%cx\n\t"
            "ret"
            :
            : "i"(EffectSound));
}

static const PatchEntry k_character_sounds_patches[] = {
    { SITES(k_idle_updates), CALLS(ADDR_IDLE_UPDATE), CALL_TO(IdleUpdateWithLoops) },
    { SITE(ADDR_EFFECT_SOUND), HOLDS(0x0F, 0xB7, 0x48, 0x28, 0x66, 0x83, 0xF9, 0xFF),
      CALL_OVER(EffectSoundThunk, EFFECT_SOUND_SIZE) },
    { SITE(ADDR_JUMP_SOUND), HOLDS(0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x41, 0x54),
      DETOUR(PlayJump, JUMP_SOUND_HEAD, &g_jump_sound) },
    { SITE(ADDR_LAND_SOUND), HOLDS(0x56, 0x8B, 0x74, 0x24, 0x0C), DETOUR(PlayLanding, LAND_SOUND_HEAD, &g_land_sound) },
    { SITE(ADDR_ACTIVATE), HOLDS(0x56, 0x8B, 0x74, 0x24, 0x08), DETOUR(Activate, ACTIVATE_HEAD, &g_activate) },
};

const Feature k_character_sounds_feature = {
    .name = "Vader, Grievous and AT-AT sounds",
    PATCHES(k_character_sounds_patches),
};

/* ===== Indiana Jones's voice ===== */

/* Both in the function that reads Audio.cfg. */
static const uintptr_t k_sound_list_reads[] = { 0x006520D0, 0x006520FE };

/* Audio.cfg says IJ__Grunt, IJ__Hurt and IJ__Death, his character file and the wav files IJ_Grunt and so on. */
static int __cdecl ReadSoundListLine(TextFile *file)
{
    int result = GameReadLine(file);
    char *name = file->line;

    while ((name = strstr(name, "IJ__")) != NULL) {
        name += strlen("IJ_");
        memmove(name, name + 1, strlen(name));
    }
    return result;
}

static const PatchEntry k_indiana_voice_patches[] = {
    { SITES(k_sound_list_reads), CALLS(ADDR_READ_LINE), CALL_TO(ReadSoundListLine) },
};

const Feature k_indiana_voice_feature = {
    .name = "Indiana Jones's voice",
    PATCHES(k_indiana_voice_patches),
};

/* ===== High jump ===== */

/* fld 0.75: the height of high jumps outside Episodes I to III, where it is 1.14 */
#define ADDR_LOW_HIGH_JUMP    0x0048FC1C
#define ADDR_FULL_JUMP_HEIGHT 0x0075AC30

static const PatchEntry k_high_jump_patches[] = {
    { SITE(ADDR_LOW_HIGH_JUMP), READS(0xD9, 0x05, 0x007518E4), READ_FROM((const void *)ADDR_FULL_JUMP_HEIGHT) },
};

const Feature k_high_jump_feature = {
    .name = "full high jump",
    .setting = &g_settings.full_high_jump,
    PATCHES(k_high_jump_patches),
};

/* ===== The cave on Dagobah ===== */

/* LEGO Star Wars II has no glow in this level. Here it brightens the whole picture. */
#define ADDR_LOAD_GLOW 0x006412B0

typedef struct Glow {
    uint8_t unknown_0[20];
    float strength;
    uint8_t unknown_24[80];
    float last_strength; /* what the game blends from */
} Glow;
CHECK_FIELD(Glow, strength, 20);
CHECK_FIELD(Glow, last_strength, 104);

static Glow *__cdecl LoadGlow(const char *path, void *memory)
{
    static const char cave[] = "\\dagobah_d.bur";
    Glow *glow = CDECL_FN(Glow *, ADDR_LOAD_GLOW, const char *, void *)(path, memory);
    size_t length = strlen(path);

    if (length >= sizeof cave - 1 && !_stricmp(path + length - (sizeof cave - 1), cave))
        glow->strength = glow->last_strength = 0;
    return glow;
}

static const PatchEntry k_dark_cave_patches[] = {
    { SITE(0x005959E0), CALLS(ADDR_LOAD_GLOW), CALL_TO(LoadGlow) },
};

const Feature k_dark_cave_feature = {
    .name = "dark cave on Dagobah",
    .setting = &g_settings.dark_cave,
    PATCHES(k_dark_cave_patches),
};

/* ===== Speed blur ===== */

/* push 1; mov ecx, settings; call: turns the blur on after pcconfig.txt has been read */
#define ADDR_FORCE_BLUR 0x006DC0B3
#define FORCE_BLUR_SIZE 12

#define USER_FOLDER_OFFSET 172

#define game_blur_enabled AT(uint8_t, 0x008264C6)
#define game_config_path  ARRAY_AT(const char, 0x00826074)
#define game_user_paths   AT(const char *, 0x00800478)

static FILE *OpenConfig(void)
{
    char path[MAX_PATH + 16];
    FILE *config = fopen(game_config_path, "r");

    if (config || !game_user_paths)
        return config;
    snprintf(path, sizeof path, "%.*spcconfig.txt", MAX_PATH, game_user_paths + USER_FOLDER_OFFSET);
    return fopen(path, "r");
}

/* The game may have read the file before the patch landed. */
static void RestoreBlurSetting(void)
{
    FILE *config = OpenConfig();
    char line[128];
    int value;

    if (!config)
        return;
    while (fgets(line, sizeof line, config))
        if (sscanf(line, "SpeedBlurEnabled %d", &value) == 1)
            game_blur_enabled = value > 0;
    fclose(config);
}

static const PatchEntry k_speed_blur_patches[] = {
    { SITE(ADDR_FORCE_BLUR), HOLDS(0x6A, 0x01, 0xB9, 0x70, 0x60, 0x82, 0x00, 0xE8, 0xA1, 0xEF, 0xFF, 0xFF),
      NOPS_OVER(FORCE_BLUR_SIZE) },
};

const Feature k_speed_blur_feature = {
    .name = "speed blur setting",
    PATCHES(k_speed_blur_patches),
    .finish = RestoreBlurSetting,
};
