/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

int WindowReady(void);
void WindowInstall(void);
void WindowFrame(void);

const char *WindowModeName(int mode);
int FullscreenAllowed(void);

/* The next mode in a direction (+1 or -1) that works with the current render scale. */
int NextWindowMode(int mode, int step);

/* Applies the window mode and vsync settings with a device reset. */
void ApplyWindowMode(void);

int VsyncReady(void);
void VsyncInstall(void);

/* Takes the setting over; the next device reset uses it. */
void UpdateVsync(void);

int DeviceHooksReady(void);
void DeviceHooksInstall(void);
void DeviceHooksFrame(void);

int RenderScaleReady(void);
void RenderScaleInstall(void);
void SetRenderScale(double scale);

int EffectsQualityReady(void);
void EffectsQualityInstall(void);

int AmbientOcclusionReady(void);
void AmbientOcclusionInstall(void);

#define ASPECT_16_9_RATIO (16.0 / 9.0)

/* Width / height the picture is laid out for, whatever the Aspect row says. */
double CurrentAspect(void);

/* The screen's width compared with a 16:9 one: 1.33 at 21:9. */
double WidthOver16To9(void);

int AspectReady(void);
void AspectInstall(void);
void AspectFrame(void);

int TitleCameraReady(void);
void TitleCameraInstall(void);

/* HudWide: where a HUD element at x goes on a screen wider than 16:9. x = +-1 are the sides of a 16:9 screen. */
float MoveToSide(float x);

/* The same, but only while the players' HUD is being drawn. */
float __cdecl MoveHudElement(float x);

void UpdateHudAnchors(void);
int AspectHudReady(void);
void AspectHudInstall(void);

/* What a place in a text layout is multiplied by to stay in the 16:9 middle of the screen. */
double TextFit(void);

int AspectTextReady(void);
void AspectTextInstall(void);

int DeadZoneBarReady(void);
void DeadZoneBarInstall(void);

int FlyingStudsReady(void);
void FlyingStudsInstall(void);
