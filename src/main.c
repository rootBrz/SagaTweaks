/* SPDX-License-Identifier: GPL-3.0-only */
#include "areas/areas.h"
#include "features/features.h"
#include "display/display.h"
#include "framerate/framerate.h"
#include "freeze/freeze.h"
#include "game/area.h"
#include "game/controls.h"
#include "input/input.h"
#include "laa.h"
#include "menus/menus.h"
#include "mods/mods.h"
#include "probes/probes.h"
#include "prompts/prompts.h"
#include "settings.h"
#include "shaders/shaders.h"
#include "support/log.h"
#include "support/patch.h"

#define DECRYPTION_TRIES 120000 /* about 2 minutes, one per millisecond */

/* --- Every frame --- */

static void RescanChangedDevices(void)
{
    if (!FreezeTakeRescan())
        return;
    GameRequestDeviceRescans(1.0f, 3);
    Log("device lists changed, game rescan requested\n");
}

static void MeasureFrame(void)
{
    PaceFrame();
    ProfileFrame();
    if (g_settings.live_ini)
        PollLiveIni();
    if (g_settings.log_fps)
        LogFps();
}

/* By the first level every other mod has had its turn. */
static void CheckPatchesOnce(const Area *area)
{
    static int checked;

    if (checked || !InLevel(area))
        return;
    checked = 1;
    CheckPatches();
}

static void __cdecl FrameHook(Area *area, int *out)
{
    StartupFrame(area);
    ButtonLabelsFrame();
    MeasureFrame();
    WindowFrame();
    AspectFrame();
    RescanChangedDevices();
    if (g_settings.hot_switch && area)
        HotSwitchFrame();
    if (g_settings.fix_hover_attack && area)
        HoverAttackFrame();
    RefreshRateFrame();
    DeviceHooksFrame();
    if (g_settings.dump_textures)
        TextureDumpFrame(InLevel(area));
    CheckPatchesOnce(area);
    CutsceneSkipFrame(area);
    ExtrasFrame(area);
    RunLogicFrame(area, out);
    PreloadFrame();
}

/* --- Installation --- */

static const PatchEntry k_frame_hook_patches[] = {
    { SITE(ADDR_FRAME_CALL), CALLS(ADDR_FRAME), CALL_TO(FrameHook) },
};

static const Feature k_frame_hook_feature = {
    .name = "frame hook",
    PATCHES(k_frame_hook_patches),
};

static const Feature *const k_features[] = {
    &k_device_freezes_feature,
    &k_overrides_feature,
    &k_logo_skip_feature,
    &k_limiter_feature,
    &k_refresh_rate_feature,
    &k_clocks_feature,
    &k_foliage_feature,
    &k_collision_feature,
    &k_damping_feature,
    &k_smoothing_feature,
    &k_rounding_feature,
    &k_pushes_feature,
    &k_counters_feature,
    &k_rolls_feature,
    &k_trails_feature,
    &k_particles_feature,
    &k_hatch_crawl_feature,
    &k_window_mode_feature,
    &k_vsync_feature,
    &k_aspect_feature,
    &k_hud_feature,
    &k_wide_text_feature,
    &k_flying_studs_feature,
    &k_dead_zone_bar_feature,
    &k_render_scale_feature,
    &k_title_camera_feature,
    &k_effects_quality_feature,
    &k_ambient_occlusion_feature,
    &k_device_hooks_feature,
    &k_custom_pages_feature,
    &k_video_page_feature,
    &k_effects_page_feature,
    &k_options_page_feature,
    &k_main_menu_feature,
    &k_pad_layout_feature,
    &k_hot_switch_feature,
    &k_players_feature,
    &k_joining_feature,
    &k_button_labels_feature,
    &k_extras_feature,
    &k_speed_blur_feature,
    &k_jawa_sound_feature,
    &k_character_sounds_feature,
    &k_indiana_voice_feature,
    &k_cut_content_feature,
    &k_high_jump_feature,
    &k_dark_cave_feature,
    &k_echo_feature,
    &k_shader_compiler_feature,
    &k_area_preload_feature,
    &k_profiler_feature, /* over the two above */
    &k_animation_probe_feature,
    &k_sweep_probe_feature,
    &k_frame_hook_feature,
};

static const char *FirstUnready(void)
{
    int i;

    for (i = 0; i < COUNT(k_features); i++)
        if (!FeatureReady(k_features[i]))
            return k_features[i]->name;
    return NULL;
}

/* SteamStub decrypts the game's code after this thread has started. */
static int WaitForGameCode(void)
{
    const char *unready = FirstUnready();
    int tries;

    for (tries = 1; unready && tries < DECRYPTION_TRIES; tries++) {
        Sleep(1);
        unready = FirstUnready();
    }
    if (!unready)
        return 1;
    LogChangedSite(unready);
    Log("expected code not found, not patching (different exe version or another mod?)\n");
    return 0;
}

static DWORD WINAPI PatchGame(LPVOID unused)
{
    int i;

    (void)unused;
    if (!WaitForGameCode())
        return 0;
    EnableLargeAddresses();
    for (i = 0; i < COUNT(k_features); i++)
        InstallFeature(k_features[i]);
    JoinTextInstall();
    PreloadShaders();
    return 0;
}

static void LoadFilesBeside(HINSTANCE module)
{
    char path[MAX_PATH];
    char *slash = NULL;

    if (GetModuleFileNameA(module, path, sizeof path))
        slash = strrchr(path, '\\');
    if (!slash)
        return;
    strcpy(slash + 1, "SagaTweaks.log");
    OpenLog(path);
    Log("SagaTweaks " SAGA_VERSION "\n");
    strcpy(slash + 1, "SagaTweaks.ini");
    LoadSettings(path);
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(module);
    LoadFilesBeside(module);
    CloseHandle(CreateThread(NULL, 0, PatchGame, NULL, 0, NULL));
    return TRUE;
}
