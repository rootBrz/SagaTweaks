/* SPDX-License-Identifier: GPL-3.0-only */
#include "settings.h"

#include "support/common.h"
#include "support/log.h"

Settings g_settings;

static char g_ini_path[MAX_PATH];

int ReadSetting(const char *key, int fallback)
{
    return (int)GetPrivateProfileIntA(SETTINGS_SECTION, key, fallback, g_ini_path);
}

int HasSetting(const char *key)
{
    char text[4];

    GetPrivateProfileStringA(SETTINGS_SECTION, key, "\n", text, sizeof text, g_ini_path);
    return text[0] != '\n';
}

static double ReadNumber(const char *key, const char *fallback)
{
    char text[32];

    GetPrivateProfileStringA(SETTINGS_SECTION, key, fallback, text, sizeof text, g_ini_path);
    return atof(text);
}

int SaveSettingText(const char *key, const char *text)
{
    return WritePrivateProfileStringA(SETTINGS_SECTION, key, text, g_ini_path);
}

void SaveSetting(const char *key, int value)
{
    char text[16];

    snprintf(text, sizeof text, "%d", value);
    SaveSettingText(key, text);
}

static int AtLeast(int value, int minimum)
{
    return value < minimum ? minimum : value;
}

static int InRange(int value, int minimum, int maximum)
{
    return value > maximum ? maximum : AtLeast(value, minimum);
}

static int Choice(int value, int choices, int fallback)
{
    return value >= 0 && value < choices ? value : fallback;
}

static void LoadInput(void)
{
    int both_styles = ReadSetting("ButtonPrompts", PROMPTS_AUTO);

    g_settings.hot_switch = ReadSetting("HotSwitchInput", 1);
    g_settings.start_button = ReadSetting("StartButton", 7);
    g_settings.fix_device_freezes = ReadSetting("FixDeviceFreezes", 1);
    g_settings.prompt_glyphs = ReadSetting("PromptGlyphs", 1);
    g_settings.prompt_style[0] = Choice(ReadSetting("ButtonPromptsP1", both_styles), PROMPT_STYLES, PROMPTS_AUTO);
    g_settings.prompt_style[1] = Choice(ReadSetting("ButtonPromptsP2", both_styles), PROMPT_STYLES, PROMPTS_AUTO);
}

static void LoadFramerate(void)
{
    g_settings.max_fps = AtLeast(ReadSetting("MaxFPS", 0), 0);
    g_settings.logic_hz = ReadSetting("LogicHz", 0);
    g_settings.refresh_override = AtLeast(ReadSetting("RefreshRate", 0), 0);
    g_settings.fix_counters = ReadSetting("FixFrameCounters", 1);
    g_settings.fix_physics = ReadSetting("FixJumpPhysics", 1);
    g_settings.fix_contact = ReadSetting("FixContactVelocity", 1);
    g_settings.fix_gameplay = ReadSetting("FixGameplayRates", 1);
    g_settings.fix_hover_attack = ReadSetting("FixHoverAttack", 1);
}

static double ValidRenderScale(double scale)
{
    if (scale < 0.25)
        return 1.0;
    return scale > MAX_RENDER_SCALE ? MAX_RENDER_SCALE : scale;
}

static int ValidEffectsQuality(int quality)
{
    return quality == 2 || quality == 4 ? quality : 1;
}

static void LoadDisplay(void)
{
    g_settings.vsync = ReadSetting("VSync", 1);
    g_settings.window_mode = Choice(ReadSetting("WindowMode", WINDOW_FULLSCREEN), WINDOW_MODES, WINDOW_FULLSCREEN);
    g_settings.render_scale = ValidRenderScale(ReadNumber("RenderScale", "1.0"));
    if (g_settings.render_scale != 1.0 && g_settings.window_mode == WINDOW_FULLSCREEN)
        g_settings.window_mode = WINDOW_BORDERLESS; /* a scaled backbuffer needs a windowed device */
    g_settings.effects_quality = ValidEffectsQuality(ReadSetting("EffectsQuality", 1));
    g_settings.ambient_occlusion = ReadSetting("AmbientOcclusion", 0);
    g_settings.fix_aspect = ReadSetting("FixAspect", 1);
    g_settings.fix_title_aspect = ReadSetting("FixTitleAspect", 1);
    g_settings.cutscene_fov = ReadSetting("CutsceneFOV", 1);
    g_settings.hud_wide = ReadSetting("HudWide", 0);
}

static double ValidForcedAspect(double aspect)
{
    return aspect < 1.0 || aspect > 8.0 ? 0.0 : aspect;
}

static void LoadDebug(void)
{
    g_settings.force_aspect = ValidForcedAspect(ReadNumber("ForceAspect", "0"));
    g_settings.log_fps = ReadSetting("LogFPS", 0);
    g_settings.log_input = ReadSetting("LogInput", 0);
    g_settings.live_ini = ReadSetting("LiveIni", 0);
    g_settings.profile = ReadSetting("Profile", 0);
    g_settings.dump_textures = ReadSetting("DumpTextures", 0);
    g_settings.probe_sweep = ReadSetting("ProbeSweep", 0);
    g_settings.probe_hero = ReadSetting("ProbeHero", 0);
    g_settings.probe_buttons = ReadSetting("ProbeButtons", 0);
    g_settings.probe_lever = ReadSetting("ProbeLever", 0);
    g_settings.probe_animations = ReadSetting("ProbeAnim", 0);
    g_settings.probe_hatch = ReadSetting("ProbeHatch", 0);
    g_settings.probe_effects = ReadSetting("ProbeEffects", 0);
    g_settings.probe_camera = ReadSetting("ProbeCamera", 0);
    g_settings.probe_constants = ReadSetting("ProbeConsts", 0);
    g_settings.probe_draws = ReadSetting("ProbeDraw", 0);
    g_settings.probe_draw_x = ReadSetting("ProbeDrawX", 0);
    g_settings.probe_draw_z = ReadSetting("ProbeDrawZ", 0);
    g_settings.probe_draw_radius = ReadSetting("ProbeDrawR", 0);
}

static void LogSettings(void)
{
    Log("ini: MaxFPS=%d LogicHz=%d VSync=%d FixFrameCounters=%d FixJumpPhysics=%d FixContactVelocity=%d "
        "FixGameplayRates=%d RenderScale=%.2f WindowMode=%d EffectsQuality=%d AmbientOcclusion=%d\n",
        g_settings.max_fps, g_settings.logic_hz, g_settings.vsync, g_settings.fix_counters, g_settings.fix_physics,
        g_settings.fix_contact, g_settings.fix_gameplay, g_settings.render_scale, g_settings.window_mode,
        g_settings.effects_quality, g_settings.ambient_occlusion);
}

void LoadSettings(const char *ini_path)
{
    lstrcpynA(g_ini_path, ini_path, sizeof g_ini_path);
    g_settings.skip_logos = ReadSetting("SkipLogos", 1);
    g_settings.skip_title = ReadSetting("SkipTitle", 1);
    g_settings.skip_cutscenes = ReadSetting("SkipCutscenes", 1);
    g_settings.save_extras = ReadSetting("SaveExtras", 0);
    g_settings.vader_breathing = ReadSetting("VaderBreathing", 1);
    g_settings.full_high_jump = ReadSetting("FullHighJump", 1);
    g_settings.dark_cave = ReadSetting("DarkCave", 1);
    g_settings.echo = ReadSetting("Echo", 1);
    LoadInput();
    LoadFramerate();
    LoadDisplay();
    g_settings.preload_areas = ReadSetting("PreloadAllAreas", 1);
    g_settings.preload_mb = InRange(ReadSetting("PreloadMemoryMB", 512), 64, 2048);
    g_settings.fast_shader_compile = ReadSetting("FastShaderCompile", 1);
    g_settings.shader_cache = ReadSetting("ShaderCache", 1);
    LoadDebug();
    LogSettings();
    CompleteSettingsFile(ini_path);
}
