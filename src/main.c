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

typedef struct Feature {
    const char *name;
    int (*is_ready)(void); /* the game's code is decrypted and stock */
    void (*install)(void);
} Feature;

static const Feature k_features[] = {
    { "mod file overrides", OverridesReady, OverridesInstall },
    { "logo skip", StartupReady, StartupInstall },
    { "frame limiter", LimiterReady, LimiterInstall },
    { "refresh rate", RefreshRateReady, RefreshRateInstall },
    { "clocks", ClocksReady, ClocksInstall },
    { "foliage", FoliageReady, FoliageInstall },
    { "collision", CollisionReady, CollisionInstall },
    { "damping", DampingReady, DampingInstall },
    { "smoothing", SmoothingReady, SmoothingInstall },
    { "rounding", RoundingReady, RoundingInstall },
    { "pushes", PushesReady, PushesInstall },
    { "counters", CountersReady, CountersInstall },
    { "rolls", RollsReady, RollsInstall },
    { "trails", TrailsReady, TrailsInstall },
    { "particles", ParticlesReady, ParticlesInstall },
    { "hatch crawl", HatchReady, HatchInstall },
    { "window mode", WindowReady, WindowInstall },
    { "VSync", VsyncReady, VsyncInstall },
    { "aspect ratio", AspectReady, AspectInstall },
    { "HUD position", AspectHudReady, AspectHudInstall },
    { "text shape", AspectTextReady, AspectTextInstall },
    { "flying studs", FlyingStudsReady, FlyingStudsInstall },
    { "dead zone bar", DeadZoneBarReady, DeadZoneBarInstall },
    { "render scale", RenderScaleReady, RenderScaleInstall },
    { "title camera", TitleCameraReady, TitleCameraInstall },
    { "effects quality", EffectsQualityReady, EffectsQualityInstall },
    { "ambient occlusion", AmbientOcclusionReady, AmbientOcclusionInstall },
    { "device hooks", DeviceHooksReady, DeviceHooksInstall },
    { "Tweaks and Mods pages", CustomPageReady, CustomPageInstall },
    { "Video Settings page", VideoPageReady, VideoPageInstall },
    { "Effects Settings page", EffectsPageReady, EffectsPageInstall },
    { "Options page", OptionsPageReady, OptionsPageInstall },
    { "main and pause menu", MainMenuReady, MainMenuInstall },
    { "gamepad layouts", PadLayoutReady, PadLayoutInstall },
    { "input hot-switch", HotSwitchReady, NULL },
    { "players", PlayersReady, PlayersInstall },
    { "joining", JoinReady, JoinInstall },
    { "button labels", ButtonLabelsReady, ButtonLabelsInstall },
    { "extras", ExtrasReady, ExtrasInstall },
    { "speed blur", SpeedBlurReady, SpeedBlurInstall },
    { "Jawa sound", JawaSoundReady, JawaSoundInstall },
    { "Vader breathing", VaderBreathingReady, VaderBreathingInstall },
    { "high jump", HighJumpReady, HighJumpInstall },
    { "shader compiler", CompilerReady, CompilerInstall },
    { "area preload", PreloadReady, PreloadInstall },
    { "profiler", ProfileHooksReady, ProfileHooksInstall }, /* over the two above */
};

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

static const char *FirstUnready(void)
{
    int i;

    for (i = 0; i < COUNT(k_features); i++)
        if (!k_features[i].is_ready())
            return k_features[i].name;
    return IsCallTo(ADDR_FRAME_CALL, ADDR_FRAME) ? NULL : "frame hook";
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

static void InstallFrameHook(void)
{
    PatchGroup group = { .name = "frame hook" };

    PatchCall(&group, ADDR_FRAME_CALL, FrameHook);
    FinishPatches(&group);
}

static DWORD WINAPI PatchGame(LPVOID unused)
{
    int i;

    (void)unused;
    if (!WaitForGameCode())
        return 0;
    EnableLargeAddresses();
    FreezeInstall();
    for (i = 0; i < COUNT(k_features); i++)
        if (k_features[i].install)
            k_features[i].install();
    JoinTextInstall();
    AnimationProbeInstall();
    SweepProbeInstall();
    InstallFrameHook();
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
