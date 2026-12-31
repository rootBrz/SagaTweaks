/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

#define SETTINGS_SECTION "SagaTweaks"
#define MAX_RENDER_SCALE 4.0

enum { WINDOW_FULLSCREEN, WINDOW_WINDOWED, WINDOW_BORDERLESS, WINDOW_MODES };
enum { PROMPTS_AUTO, PROMPTS_XBOX, PROMPTS_PLAYSTATION, PROMPT_STYLES };

typedef struct Settings {
    int skip_logos;
    int skip_title;
    int skip_cutscenes;
    int save_extras;
    int vader_breathing;
    int full_high_jump;

    int hot_switch;
    int start_button; /* on a gamepad the game has no layout for */
    int fix_device_freezes;
    int prompt_glyphs;
    int prompt_style[2];

    int max_fps;          /* 0 = unlimited */
    int logic_hz;         /* 0 = every frame */
    int refresh_override; /* 0 = the desktop's refresh rate */
    int fix_counters;
    int fix_physics;
    int fix_contact;
    int fix_gameplay;
    int fix_hover_attack;

    int vsync;
    int window_mode;
    double render_scale;
    int effects_quality; /* 1, 2 or 4 */
    int ambient_occlusion;
    int fix_aspect;
    int fix_title_aspect;
    int cutscene_fov;
    int hud_wide;

    int preload_areas;
    int preload_mb;
    int fast_shader_compile;
    int shader_cache;

    /* Debugging aids, see docs/DEVELOPMENT.md. */
    double force_aspect;
    int log_fps;
    int log_input;
    int live_ini;
    int profile;
    int dump_textures;
    int probe_sweep;
    int probe_hero;
    int probe_buttons;
    int probe_lever;
    int probe_animations;
    int probe_hatch;
    int probe_effects;
    int probe_camera;
    int probe_constants;
    int probe_draws;
    int probe_draw_x; /* centimetres */
    int probe_draw_z;
    int probe_draw_radius;
} Settings;

#ifdef __cplusplus
extern "C" {
#endif

extern Settings g_settings;

void LoadSettings(const char *ini_path);
int ReadSetting(const char *key, int fallback);
int HasSetting(const char *key);
void SaveSetting(const char *key, int value);
/* text NULL removes the key. Returns 0 when the ini cannot be written. */
int SaveSettingText(const char *key, const char *text);
/* Adds the options the ini does not have yet. */
void CompleteSettingsFile(const char *path);

#ifdef __cplusplus
}
#endif
