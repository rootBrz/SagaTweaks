/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/features.h"

#include "game/character.h"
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

int JawaSoundReady(void)
{
    return SITE_HOLDS(ADDR_JAWA_SOUND_CALL, 0xE8, 0x7F, 0x3F, 0x09, 0x00);
}

void JawaSoundInstall(void)
{
    PatchGroup group = { .name = "Jawa idle sound" };

    PatchCall(&group, ADDR_JAWA_SOUND_CALL, PlaySoundOfType);
    FinishPatches(&group);
}

/* ===== Vader's breathing ===== */

/* The game loads the breathing with Darth Vader, but nothing plays it. */
static void __cdecl IdleUpdateWithBreathing(Character *character)
{
    int breathing;

    GameIdleUpdate(character);
    if (character->id != game_darth_vader_id)
        return;
    breathing = GameFindSample("VaderBreatheLp");
    if (breathing == NO_SOUND)
        return;
    game_samples[breathing].pitch_random = 0.0f;
    game_samples[breathing].volume_random = 0.0f;
    GamePlaySampleAt(breathing, character->position);
}

/* A character out of view gets the full update every tenth frame, and the second call on the others. */
static const uintptr_t k_idle_updates[] = { 0x00418B98, 0x00435465 };

int VaderBreathingReady(void)
{
    return AreCallsTo(k_idle_updates, COUNT(k_idle_updates), ADDR_IDLE_UPDATE);
}

void VaderBreathingInstall(void)
{
    PatchGroup group = { .name = "Vader breathing" };

    if (!g_settings.vader_breathing)
        return;
    PatchCalls(&group, k_idle_updates, COUNT(k_idle_updates), IdleUpdateWithBreathing);
    FinishPatches(&group);
}

/* ===== High jump ===== */

/* fld 0.75: the height of high jumps outside Episodes I to III, where it is 1.14 */
#define ADDR_LOW_HIGH_JUMP    0x0048FC1C
#define ADDR_FULL_JUMP_HEIGHT 0x0075AC30

int HighJumpReady(void)
{
    return SITE_HOLDS(ADDR_LOW_HIGH_JUMP, 0xD9, 0x05, 0xE4, 0x18, 0x75, 0x00);
}

void HighJumpInstall(void)
{
    PatchGroup group = { .name = "full high jump" };

    if (!g_settings.full_high_jump)
        return;
    PatchVariable(&group, ADDR_LOW_HIGH_JUMP, (const void *)ADDR_FULL_JUMP_HEIGHT);
    FinishPatches(&group);
}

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

int SpeedBlurReady(void)
{
    return SITE_HOLDS(ADDR_FORCE_BLUR, 0x6A, 0x01, 0xB9, 0x70, 0x60, 0x82, 0x00, 0xE8, 0xA1, 0xEF, 0xFF, 0xFF);
}

void SpeedBlurInstall(void)
{
    PatchGroup group = { .name = "speed blur setting" };

    PatchNops(&group, ADDR_FORCE_BLUR, FORCE_BLUR_SIZE);
    RestoreBlurSetting();
    FinishPatches(&group);
}
