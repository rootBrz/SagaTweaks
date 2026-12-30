/* SPDX-License-Identifier: GPL-3.0-only */
#include "display/display.h"

#include "game/area.h"
#include "game/device.h"
#include "probes/probes.h"
#include "settings.h"
#include "support/patch.h"

/* ===== Aspect ===== */

#define ADDR_SET_CAMERA_ASPECT  0x00565470
#define SET_CAMERA_ASPECT_HEAD  5
#define ADDR_CUTSCENE_RATIO_CALL 0x0040AF3C

#define NARROWEST_WIDESCREEN 1.4667 /* the game's own limit between its 4:3 and widescreen layouts */

/* Heights / widths. */
#define HEIGHT_4_3   0.75f
#define HEIGHT_16_9  0.5625f
#define HEIGHT_16_10 0.625f

static double AspectOfGameSetting(void)
{
    switch (game_aspect_setting) {
    case ASPECT_16_9:
        return ASPECT_16_9_RATIO;
    case ASPECT_16_10:
        return 1.6;
    case ASPECT_FROM_SCREEN:
        return game_device.aspect_ratio;
    default:
        return 4.0 / 3.0;
    }
}

double CurrentAspect(void)
{
    int width = game_device.backbuffer_width;
    int height = game_device.backbuffer_height;
    double aspect;

    if (!g_settings.fix_aspect)
        return AspectOfGameSetting();
    if (g_settings.force_aspect > 0.0)
        return g_settings.force_aspect;
    if (width <= 0 || height <= 0)
        return ASPECT_16_9_RATIO;
    aspect = (double)width / height;
    return aspect > 1.0 && aspect < 8.0 ? aspect : ASPECT_16_9_RATIO;
}

double WidthOver16To9(void)
{
    return CurrentAspect() / ASPECT_16_9_RATIO;
}

static float FieldOfView(int wide, float view_height)
{
    float lens = game_lens;

    if (game_custom_lens && lens != 0.0f) {
        float field_of_view = GameLensToFov(lens);

        return wide ? (float)(field_of_view * (view_height / 0.75)) : field_of_view;
    }
    if (!wide)
        return HEIGHT_4_3;
    if (game_custom_lens)
        return view_height;
    return (float)((view_height + 0.75) * 0.5);
}

static void SetStockAspect(Camera *camera, int wide)
{
    float height = HEIGHT_4_3;

    if (wide)
        height = game_aspect_setting == ASPECT_16_10 ? HEIGHT_16_10 : HEIGHT_16_9;
    camera->aspect = height;
    camera->field_of_view = FieldOfView(wide, height);
    GameSetTextScale(wide ? 0.75f : 1.0f, 1.0f);
}

/* The vertical view and the size of texts and icons stay those of 16:9 at every ratio; only the world gets wider. */
static void SetRealAspect(Camera *camera, int wide)
{
    float height = (float)(1.0 / CurrentAspect());

    if (g_settings.fix_title_aspect && IsTitles(game_current_area)) /* else the logo jumps when the menu opens */
        wide = 1;
    camera->aspect = height;
    camera->field_of_view = FieldOfView(wide, HEIGHT_16_9);
    GameSetTextScale(height / HEIGHT_4_3, 1.0f);
}

/* Replaces the game's function, which knows no other widescreen ratios than 16:9 and 16:10. */
static void __cdecl SetCameraAspect(int wide)
{
    if (g_settings.fix_aspect)
        SetRealAspect(game_camera, wide);
    else
        SetStockAspect(game_camera, wide);
}

/* A cutscene crops the top and bottom of the shot on wider screens. Held at 16:9, it widens sideways instead. */
static double __cdecl CutsceneRatio(void)
{
    double ratio = GameAspectRatio();

    if (g_settings.fix_aspect && g_settings.cutscene_fov && ratio > ASPECT_16_9_RATIO)
        return ASPECT_16_9_RATIO;
    return ratio;
}

static void ForceAspect(float aspect)
{
    int wide = g_settings.force_aspect >= NARROWEST_WIDESCREEN;

    game_device.aspect_ratio = aspect;
    game_device.widescreen = wide;
    game_aspect_widescreen = wide;
}

void AspectFrame(void)
{
    UpdateHudAnchors();
    if (g_settings.probe_camera)
        ProbeCamera();
    if (g_settings.probe_effects)
        ProbeEffects();
    if (!g_settings.fix_aspect)
        return;
    game_aspect_setting = ASPECT_FROM_SCREEN;
    game_aspect_pending = ASPECT_FROM_SCREEN;
    if (g_settings.force_aspect > 0.0)
        ForceAspect((float)g_settings.force_aspect);
}

int AspectReady(void)
{
    return SITE_HOLDS(ADDR_SET_CAMERA_ASPECT, 0x51, 0x83, 0x3D, 0x94, 0x64, 0x82, 0x00, 0x02) &&
           IsCallTo(ADDR_CUTSCENE_RATIO_CALL, ADDR_ASPECT_RATIO);
}

void AspectInstall(void)
{
    PatchGroup group = { .name = "aspect ratio" };

    PatchJump(&group, ADDR_SET_CAMERA_ASPECT, SetCameraAspect, SET_CAMERA_ASPECT_HEAD);
    PatchCall(&group, ADDR_CUTSCENE_RATIO_CALL, CutsceneRatio);
    FinishPatches(&group);
}

/* ===== Title camera ===== */

static const uintptr_t k_set_camera_calls[] = { 0x005F6B77, 0x005F6ED4, 0x00603B44 };

/* The places of a projection's scales in the 4x4 matrix. */
enum { X_SCALE = 0, Y_SCALE = 5 };

static float MenuZoom(void)
{
    const Camera *camera = game_camera;

    if (camera && camera->field_of_view > 0.1f && camera->field_of_view < 2.0f)
        return (float)(1.0 / tan(camera->field_of_view * 0.5));
    return game_main_projection[Y_SCALE];
}

static int IsTooNarrow(const float *projection, double aspect)
{
    if (projection[X_SCALE] <= 0.1f || projection[Y_SCALE] <= 0.1f || aspect <= 1.0)
        return 0;
    return projection[Y_SCALE] / projection[X_SCALE] < aspect - 0.01;
}

/* The title screen has a 4:3 camera, and one that is zoomed differently from the menu's: the logo would pop. */
static int __cdecl SetCamera(const void *view, const float *projection)
{
    float corrected[16];
    double aspect;
    float zoom;

    if (!g_settings.fix_title_aspect || !projection || !IsTitles(game_current_area) || !game_widescreen_layout)
        return GameSetCamera(view, projection);
    aspect = CurrentAspect();
    zoom = MenuZoom();
    if (!IsTooNarrow(projection, aspect) || zoom <= 0.1f)
        return GameSetCamera(view, projection);
    memcpy(corrected, projection, sizeof corrected);
    corrected[Y_SCALE] = zoom;
    corrected[X_SCALE] = (float)(zoom / aspect);
    return GameSetCamera(view, corrected);
}

int TitleCameraReady(void)
{
    return AreCallsTo(k_set_camera_calls, COUNT(k_set_camera_calls), ADDR_SET_CAMERA);
}

void TitleCameraInstall(void)
{
    PatchGroup group = { .name = "title screen camera" };

    PatchCalls(&group, k_set_camera_calls, COUNT(k_set_camera_calls), SetCamera);
    FinishPatches(&group);
}
