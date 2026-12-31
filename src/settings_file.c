/* SPDX-License-Identifier: GPL-3.0-only */
/* Keeps every option in the ini, with its default and a comment. */
#include "settings.h"

#include "support/common.h"
#include "support/log.h"

#define NEW_LINE "\r\n"

typedef struct Option {
    const char *key;
    const char *fallback; /* the same as where the setting is read: tools/test_settings.c compares them */
    const char *comment;
} Option;

static const Option k_options[] = {
    { "SkipLogos", "1", "Skip boot logos (0 or 1, like every option without other values listed)" },
    { "SkipTitle", "1", "Skip the \"Press any button\" screen" },
    { "SkipCutscenes", "1", "Start skips cutscenes" },
    { "SaveExtras", "0", "Extras you turned on stay on the next time you play" },
    { "VaderBreathing", "1", "Darth Vader breathes when he stands still" },
    { "FullHighJump", "1", "High jumpers such as Jar Jar and Grievous jump as high in Episodes IV to VI as in I to III. Can skip parts of levels" },
    { "DarkCave", "1", "The cave on Dagobah is as dark as in LEGO Star Wars II, without the glow" },
    { "Echo", "1", "Sounds echo in the cave on Dagobah and two other levels, as in LEGO Star Wars II on PlayStation 2" },
    { "HotSwitchInput", "1", "Player 1 follows the last used device" },
    { "ButtonPromptsP1", "0", "Button icons of player 1: 0 auto, 1 Xbox, 2 PlayStation" },
    { "ButtonPromptsP2", "0", "Button icons of player 2: 0 auto, 1 Xbox, 2 PlayStation" },
    { "PromptGlyphs", "1", "0 keeps the original button icons" },
    { "StartButton", "7", "Start button number for gamepads the game doesn't know" },
    { "FixDeviceFreezes", "1", "Fix freezes from controller checks" },
    { "MaxFPS", "0", "Frame rate limit, 0 is unlimited" },
    { "RefreshRate", "0", "Refresh rate in Hz, 0 uses the desktop's" },
    { "VSync", "1", "Vertical sync" },
    { "WindowMode", "0", "0 fullscreen, 1 windowed, 2 borderless" },
    { "RenderScale", "1.0", "Internal resolution, 0.25 to 4.0. Anything but 1.0 needs windowed or borderless" },
    { "EffectsQuality", "1", "Shadow and heat haze resolution: 1, 2 or 4. 4 needs a lot of video memory" },
    { "AmbientOcclusion", "1", "Soft shadows where surfaces meet" },
    { "FixAspect", "1", "0 brings back the game's own aspect ratio setting" },
    { "FixTitleAspect", "1", "Don't stretch the title screen" },
    { "CutsceneFOV", "1", "Don't crop cutscenes on ultrawide" },
    { "HudWide", "0", "Move the HUD to the screen edges on ultrawide" },
    { "FixFrameCounters", "1", "Timers run at the same speed at any frame rate" },
    { "FixGameplayRates", "1", "Same for other gameplay that depends on the frame rate" },
    { "FixJumpPhysics", "1", "Same jump height as at 60 fps" },
    { "FixContactVelocity", "1", "Same collision response as at 60 fps" },
    { "LogicHz", "0", "Limit game logic updates per second, 0 is every frame" },
    { "FixHoverAttack", "1", "Fix R2-D2, R4-P17 and R2-Q5 not being able to zap after a short hop" },
    { "ShaderCache", "1", "Load compiled shaders from ShaderCache and save new ones there" },
    { "FastShaderCompile", "1", "Compile big shaders faster" },
    { "PreloadAllAreas", "1", "Load neighbouring areas in advance" },
    { "PreloadMemoryMB", "512", "Memory limit for that, 64 to 2048" },
    { "ForceAspect", "0", "Debug: lay out for this width / height, for example 2.37. 0 is off" },
    { "LogFPS", "0", "Debug: log the frame rate" },
    { "LogInput", "0", "Debug: log changes of the input and player state" },
    { "LiveIni", "0", "Debug: read LogicHz, MaxFPS and the fix switches again every second" },
    { "Profile", "0", "Debug: log timings every second" },
    { "DumpTextures", "0", "Debug: save the game's textures. Can crash the game" },
    { "ProbeSweep", "0", "Debug: log the hero's collision sweeps" },
    { "ProbeHero", "0", "Debug: log player 1 near the log of Speeder Showdown" },
    { "ProbeButtons", "0", "Debug: log floor buttons" },
    { "ProbeLever", "0", "Debug: log the crank a player holds" },
    { "ProbeAnim", "0", "Debug: log how often animations are stepped" },
    { "ProbeHatch", "0", "Debug: log crawling through hatches" },
    { "ProbeEffects", "0", "Debug: log picked-up studs that fly to the counter" },
    { "ProbeCamera", "0", "Debug: log the main camera" },
    { "ProbeConsts", "0", "Debug: log shader constants" },
    { "ProbeDraw", "0", "Debug: log shader constants per draw" },
    { "ProbeDrawX", "0", "Debug: centre of the draws ProbeDraw logs, in centimetres" },
    { "ProbeDrawZ", "0", "Debug: the same, Z" },
    { "ProbeDrawR", "0", "Debug: radius around that centre in centimetres, 0 is every draw" },
};

/* An older ini may set both players with one key. */
static const char *DefaultOf(const Option *option, char *text, size_t size)
{
    if (strncmp(option->key, "ButtonPromptsP", 14) != 0)
        return option->fallback;
    snprintf(text, size, "%d", ReadSetting("ButtonPrompts", atoi(option->fallback)));
    return text;
}

static void WriteMissing(FILE *out)
{
    char text[16];
    int i;

    for (i = 0; i < COUNT(k_options); i++)
        if (!HasSetting(k_options[i].key))
            fprintf(out, "; %s" NEW_LINE "%s=%s" NEW_LINE, k_options[i].comment, k_options[i].key,
                    DefaultOf(&k_options[i], text, sizeof text));
}

static int IsAnyMissing(void)
{
    int i;

    for (i = 0; i < COUNT(k_options); i++)
        if (!HasSetting(k_options[i].key))
            return 1;
    return 0;
}

static const char *SkipBlanks(const char *text)
{
    return text + strspn(text, " \t");
}

static int IsOurSection(const char *line)
{
    return _strnicmp(line, "[" SETTINGS_SECTION "]", strlen("[" SETTINGS_SECTION "]")) == 0;
}

static const Option *OptionOnLine(const char *line)
{
    size_t length = strcspn(line, "= \t\r\n");
    int i;

    if (*SkipBlanks(line + length) != '=')
        return NULL;
    for (i = 0; i < COUNT(k_options); i++)
        if (strlen(k_options[i].key) == length && _strnicmp(line, k_options[i].key, length) == 0)
            return &k_options[i];
    return NULL;
}

/* Copies the ini. The missing options go below the section's name, where they count whatever follows. */
static void WriteCompleted(FILE *out, const char *ini)
{
    int found = 0, inside = 0, after_comment = 0;

    while (*ini) {
        size_t length = strcspn(ini, "\n");
        const char *line = SkipBlanks(ini);
        const Option *option = inside ? OptionOnLine(line) : NULL;
        int is_first = !found && IsOurSection(line);

        if (option && !after_comment)
            fprintf(out, "; %s" NEW_LINE, option->comment);
        fwrite(ini, 1, length, out);
        fputs(ini[length] ? "\n" : NEW_LINE, out);
        if (*line == '[')
            inside = is_first;
        if (is_first)
            WriteMissing(out);
        found |= is_first;
        after_comment = *line == ';';
        ini += length + (ini[length] != 0);
    }
    if (!found) {
        fputs("[" SETTINGS_SECTION "]" NEW_LINE, out);
        WriteMissing(out);
    }
}

/* The text of the file, "" if there is none, NULL if it cannot be read as text. Free it. */
static char *ReadIni(const char *path)
{
    FILE *file = fopen(path, "rb");
    long size = 0;
    char *text;

    if (!file)
        return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES ? calloc(1, 1) : NULL;
    if (fseek(file, 0, SEEK_END) == 0)
        size = ftell(file);
    rewind(file);
    text = size >= 0 ? calloc(1, (size_t)size + 1) : NULL;
    if (text && (fread(text, 1, (size_t)size, file) != (size_t)size || strlen(text) != (size_t)size)) {
        free(text); /* a failed read, or UTF-16 */
        text = NULL;
    }
    fclose(file);
    return text;
}

static int ReplaceIni(const char *path, const char *ini)
{
    char temporary[MAX_PATH + 8];
    FILE *out;
    int failed;

    snprintf(temporary, sizeof temporary, "%s.new", path);
    out = fopen(temporary, "wb");
    if (!out)
        return 0;
    WriteCompleted(out, ini);
    failed = ferror(out);
    failed |= fclose(out);
    if (!failed && MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return 1;
    DeleteFileA(temporary);
    return 0;
}

void CompleteSettingsFile(const char *path)
{
    char *ini;

    if (!IsAnyMissing())
        return;
    ini = ReadIni(path);
    if (!ini || !ReplaceIni(path, ini))
        Log("ini: cannot add the missing options\n");
    free(ini);
}
