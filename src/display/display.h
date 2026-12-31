/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/patch.h"

extern const Feature k_window_mode_feature;
void WindowFrame(void);

const char *WindowModeName(int mode);
int FullscreenAllowed(void);

/* The next mode in a direction (+1 or -1) that works with the current render scale. */
int NextWindowMode(int mode, int step);

/* Applies the window mode and vsync settings with a device reset. */
void ApplyWindowMode(void);

extern const Feature k_vsync_feature;

/* Takes the setting over; the next device reset uses it. */
void UpdateVsync(void);

extern const Feature k_device_hooks_feature;
void DeviceHooksFrame(void);

extern const Feature k_render_scale_feature;
void SetRenderScale(double scale);

extern const Feature k_effects_quality_feature;

extern const Feature k_ambient_occlusion_feature;

#define ASPECT_16_9_RATIO (16.0 / 9.0)

/* Width / height the picture is laid out for, whatever the Aspect row says. */
double CurrentAspect(void);

/* The screen's width compared with a 16:9 one: 1.33 at 21:9. */
double WidthOver16To9(void);

extern const Feature k_aspect_feature;
void AspectFrame(void);

extern const Feature k_title_camera_feature;

/* HudWide: where a HUD element at x goes on a screen wider than 16:9. x = +-1 are the sides of a 16:9 screen. */
float MoveToSide(float x);

/* The same, but only while the players' HUD is being drawn. */
float __cdecl MoveHudElement(float x);

void UpdateHudAnchors(void);
extern const Feature k_hud_feature;

/* What a place in a text layout is multiplied by to stay in the 16:9 middle of the screen. */
double TextFit(void);

extern const Feature k_wide_text_feature;

extern const Feature k_dead_zone_bar_feature;

extern const Feature k_flying_studs_feature;
