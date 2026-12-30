/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <d3d9.h>

#include "support/common.h"

typedef struct VideoMode {
    int width;
    int height;
    int refresh_rate;
    int format;
} VideoMode;
CHECK_SIZE(VideoMode, 16);

/* The game's graphics device object. */
typedef struct GraphicsDevice {
    IDirect3D9 *d3d;
    IDirect3DDevice9 *device;
    uint8_t unknown_8[304];
    int backbuffer_width; /* the D3D present parameters start here */
    int backbuffer_height;
    uint8_t unknown_140[24];
    int windowed;
    uint8_t unknown_15C[12];
    int refresh_rate;
    uint32_t present_interval;
    D3DVIEWPORT9 viewport; /* as asked for: Direct3D gets it cut to the target */
    uint8_t unknown_188[1152];
    int desktop_width;
    int desktop_height;
    int desktop_refresh_rate;
    uint8_t unknown_614[4];
    int mode_count;
    VideoMode *modes;
    uint8_t unknown_620[12];
    int widescreen;
    float aspect_ratio;
    uint8_t unknown_634[40];
    uint8_t windowed_requested;
    uint8_t unknown_65D[3];
    int mode_index;
    uint8_t unknown_664[136];
    IDirect3DSurface9 *depth_surface; /* bound with the backbuffer and the scene's target */
} GraphicsDevice;
CHECK_FIELD(GraphicsDevice, device, 4);
CHECK_FIELD(GraphicsDevice, backbuffer_width, 0x138);
CHECK_FIELD(GraphicsDevice, windowed, 0x158);
CHECK_FIELD(GraphicsDevice, refresh_rate, 0x168);
CHECK_FIELD(GraphicsDevice, present_interval, 0x16C);
CHECK_FIELD(GraphicsDevice, viewport, 0x170);
CHECK_FIELD(GraphicsDevice, desktop_width, 0x608);
CHECK_FIELD(GraphicsDevice, desktop_height, 0x60C);
CHECK_FIELD(GraphicsDevice, desktop_refresh_rate, 0x610);
CHECK_FIELD(GraphicsDevice, mode_count, 0x618);
CHECK_FIELD(GraphicsDevice, modes, 0x61C);
CHECK_FIELD(GraphicsDevice, widescreen, 0x62C);
CHECK_FIELD(GraphicsDevice, aspect_ratio, 0x630);
CHECK_FIELD(GraphicsDevice, windowed_requested, 0x65C);
CHECK_FIELD(GraphicsDevice, mode_index, 0x660);
CHECK_FIELD(GraphicsDevice, depth_surface, 0x6EC);

/* The game moves its window to this on a device reset; x or y below 0 centres it. */
typedef struct WindowPlace {
    int width;
    int height;
    int x;
    int y;
} WindowPlace;

typedef struct ScreenSize {
    int width;
    int height;
} ScreenSize;

#define ADDR_GRAPHICS_DEVICE 0x029765C8
#define game_device          AT(GraphicsDevice, ADDR_GRAPHICS_DEVICE)
#define game_window          AT(HWND, 0x00924864)
#define game_window_place    AT(WindowPlace, 0x0082647C)
#define game_saved_size      AT(const ScreenSize, 0x00826474)

/* What Accept in Video Settings does. */
static inline void GameResetDevice(void)
{
    THISCALL_FN(int, 0x006E3940, GraphicsDevice *, int)(&game_device, 1);
}

#define ADDR_CREATE_FIRST_DEVICE 0x006E42D0
static inline void GameCreateFirstDevice(GraphicsDevice *device)
{
    THISCALL_FN(void, ADDR_CREATE_FIRST_DEVICE, GraphicsDevice *)(device);
}

#define ADDR_FIND_MODE 0x006E1B70
static inline int GameFindMode(GraphicsDevice *device, int width, int height, int refresh_rate)
{
    return THISCALL_FN(int, ADDR_FIND_MODE, GraphicsDevice *, int, int, int)(device, width, height, refresh_rate);
}

#define ADDR_SAVE_WIDTH  0x006DAEF0
#define ADDR_SAVE_HEIGHT 0x006DAF00
static inline void GameSaveWidth(void *settings, int width)
{
    THISCALL_FN(void, ADDR_SAVE_WIDTH, void *, int)(settings, width);
}

static inline void GameSaveHeight(void *settings, int height)
{
    THISCALL_FN(void, ADDR_SAVE_HEIGHT, void *, int)(settings, height);
}

#define ADDR_REFRESH_RATE 0x006DF270
static inline unsigned GameRefreshRate(void) { return CDECL_FN(unsigned, ADDR_REFRESH_RATE, void)(); }

/* The index and type of a device method, for vtable hooks. */
#define DEVICE_METHOD(name) ((int)(offsetof(IDirect3DDevice9Vtbl, name) / sizeof(void *)))
#define DEVICE_METHOD_TYPE(name) __typeof__(((IDirect3DDevice9Vtbl *)0)->name)

typedef struct Camera {
    uint8_t unknown_0[0x40];
    float field_of_view; /* vertical, radians */
    float aspect;        /* height / width */
} Camera;
CHECK_FIELD(Camera, field_of_view, 0x40);
CHECK_FIELD(Camera, aspect, 0x44);

enum { ASPECT_4_3, ASPECT_16_9, ASPECT_16_10, ASPECT_FROM_SCREEN };

#define game_camera             AT(Camera *, 0x00925164)
#define game_widescreen_layout  AT(uint8_t, 0x008668D7)
#define game_aspect_setting     AT(int, 0x00826494)
#define game_aspect_pending     AT(int, 0x00921D04) /* the Aspect row of Video Settings */
#define game_aspect_widescreen  AT(int, 0x0297DBD0) /* what the menus read */
#define game_custom_lens        AT(uint8_t, 0x00921359)
#define game_lens               AT(float, 0x00921360) /* focal length */
#define game_main_projection    ARRAY_AT(const float, 0x0080B748)
#define game_scene_projection   ARRAY_AT(const float, 0x0280D820) /* of the camera that is drawing */

static inline float GameLensToFov(float lens) { return (float)CDECL_FN(double, 0x005D6CC0, float)(lens); }
static inline void GameSetTextScale(float x, float y) { CDECL_FN(void, 0x0050E6D0, float, float)(x, y); }

/* Width / height for the game's own setting. */
#define ADDR_ASPECT_RATIO 0x0040A520
static inline double GameAspectRatio(void)
{
    return ((double (__fastcall *)(GraphicsDevice *))ADDR_ASPECT_RATIO)(&game_device);
}

#define ADDR_SET_CAMERA 0x005FA330
static inline int GameSetCamera(const void *view, const float *projection)
{
    return CDECL_FN(int, ADDR_SET_CAMERA, const void *, const float *)(view, projection);
}
