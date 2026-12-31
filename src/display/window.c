/* SPDX-License-Identifier: GPL-3.0-only */
#include "display/display.h"

#include "game/device.h"
#include "probes/probes.h"
#include "prompts/prompts.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Window ===== */

#define ADDR_FIRST_DEVICE_CALL 0x006DF08F

#define FRAMED_STYLE (WS_OVERLAPPEDWINDOW | WS_VISIBLE)
#define BORDERLESS_STYLE (WS_POPUP | WS_VISIBLE)
#define SETTLE_MS 500 /* between the first device and the first reset */
#define CENTERED (-1)

static int g_started_windowed;

const char *WindowModeName(int mode)
{
    static const char *const names[WINDOW_MODES] = { "Fullscreen", "Windowed", "Borderless" };

    return names[mode];
}

int FullscreenAllowed(void)
{
    return g_settings.render_scale == 1.0;
}

int NextWindowMode(int mode, int step)
{
    do
        mode = (mode + step + WINDOW_MODES) % WINDOW_MODES;
    while (mode == WINDOW_FULLSCREEN && !FullscreenAllowed());
    return mode;
}

static DWORD StyleFor(int mode)
{
    return mode == WINDOW_WINDOWED ? FRAMED_STYLE : BORDERLESS_STYLE;
}

/* Always before the size is set: on Windows the style change sends WM_SIZE at once, and the game then stores the old
 * size over the new one. */
static void SetStyle(HWND window, DWORD style)
{
    SetWindowLongA(window, GWL_STYLE, (LONG)style);
    SetWindowPos(window, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

/* A framed window around a picture of this size, shrunk to fit the desktop. */
static WindowPlace FramedPlace(int width, int height, int desktop_width, int desktop_height)
{
    int most_width = desktop_width - 16;
    int most_height = desktop_height * 9 / 10;
    WindowPlace place;
    RECT frame;

    if (height > most_height) {
        width = width * most_height / height;
        height = most_height;
    }
    if (width > most_width) {
        height = height * most_width / width;
        width = most_width;
    }
    SetRect(&frame, 0, 0, width, height);
    AdjustWindowRect(&frame, FRAMED_STYLE, FALSE);
    place.width = frame.right - frame.left;
    place.height = frame.bottom - frame.top;
    place.x = CENTERED;
    place.y = CENTERED;
    return place;
}

static WindowPlace BorderlessPlace(int desktop_width, int desktop_height)
{
    WindowPlace place = { desktop_width, desktop_height, 0, 0 };

    return place;
}

/* SetForegroundWindow alone is refused for a background process. */
static void FocusWindow(HWND window)
{
    HWND foreground = GetForegroundWindow();
    DWORD other_thread = foreground ? GetWindowThreadProcessId(foreground, NULL) : 0;
    DWORD this_thread = GetCurrentThreadId();
    int attached = 0;

    if (other_thread && other_thread != this_thread)
        attached = AttachThreadInput(this_thread, other_thread, TRUE);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    SetFocus(window);
    if (attached)
        AttachThreadInput(this_thread, other_thread, FALSE);
}

static int CanStartWindowed(void)
{
    if (!game_window || g_settings.window_mode == WINDOW_FULLSCREEN)
        return 0;
    if (g_settings.window_mode == WINDOW_BORDERLESS)
        return 1;
    return game_saved_size.width > 0 && game_saved_size.height > 0;
}

static void StartWindowed(GraphicsDevice *device)
{
    int desktop_width = GetSystemMetrics(SM_CXSCREEN);
    int desktop_height = GetSystemMetrics(SM_CYSCREEN);

    SetStyle(game_window, StyleFor(g_settings.window_mode));
    if (g_settings.window_mode == WINDOW_WINDOWED)
        game_window_place = FramedPlace(game_saved_size.width, game_saved_size.height, desktop_width, desktop_height);
    else
        game_window_place = BorderlessPlace(desktop_width, desktop_height);
    device->windowed_requested = 1;
    g_started_windowed = 1;
    Log("first device created %s\n", g_settings.window_mode == WINDOW_WINDOWED ? "windowed" : "borderless");
}

/* The game itself always starts in exclusive fullscreen. */
static void THISCALL CreateFirstDevice(GraphicsDevice *device)
{
    HWND window = game_window;

    if (CanStartWindowed())
        StartWindowed(device);
    GameCreateFirstDevice(device);
    if (g_started_windowed)
        FocusWindow(window);
}

static const VideoMode *CurrentMode(void)
{
    int index = game_device.mode_index;
    const VideoMode *mode;

    if (!game_device.modes || index < 0 || index >= game_device.mode_count)
        return NULL;
    mode = &game_device.modes[index];
    return mode->width > 0 && mode->height > 0 ? mode : NULL;
}

/* Leaving exclusive fullscreen, D3D9 on Windows puts back the style the window had before. */
static void RestoreStyle(HWND window, int mode, int desktop_width, int desktop_height)
{
    WindowPlace place = game_window_place;
    int x = 0;
    int y = 0;

    if ((DWORD)GetWindowLongA(window, GWL_STYLE) == StyleFor(mode))
        return;
    if (mode == WINDOW_WINDOWED) {
        x = (desktop_width - place.width) / 2;
        y = (desktop_height - place.height) / 2;
    }
    SetWindowLongA(window, GWL_STYLE, (LONG)StyleFor(mode));
    SetWindowPos(window, NULL, x, y, place.width, place.height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    Log("window style restored after the device reset\n");
}

void ApplyWindowMode(void)
{
    HWND window = game_window;
    int mode = g_settings.window_mode;
    int desktop_width = game_device.desktop_width;
    int desktop_height = game_device.desktop_height;

    UpdateVsync();
    if (!game_device.device || !window)
        return;
    if (mode != WINDOW_FULLSCREEN && (desktop_width <= 0 || desktop_height <= 0))
        return;
    SetStyle(window, StyleFor(mode));
    if (mode == WINDOW_WINDOWED) {
        const VideoMode *video_mode = CurrentMode();

        if (!video_mode)
            return;
        game_window_place = FramedPlace(video_mode->width, video_mode->height, desktop_width, desktop_height);
    } else if (mode == WINDOW_BORDERLESS) {
        game_window_place = BorderlessPlace(desktop_width, desktop_height);
    }
    game_device.windowed_requested = mode != WINDOW_FULLSCREEN;
    GameResetDevice();
    if (mode != WINDOW_FULLSCREEN)
        RestoreStyle(window, mode, desktop_width, desktop_height);
    Log("display mode applied\n");
}

/* A window mode or vsync from the ini, once the game has its first device. */
void WindowFrame(void)
{
    static DWORD device_since;
    static int done;

    if (done || !game_device.device)
        return;
    if (!device_since)
        device_since = TimerStart();
    if (GetTickCount() - device_since < SETTLE_MS)
        return;
    done = 1;
    if (g_started_windowed)
        return;
    if (g_settings.window_mode != WINDOW_FULLSCREEN || !g_settings.vsync)
        ApplyWindowMode();
}

static const PatchEntry k_window_mode_patches[] = {
    { SITE(ADDR_FIRST_DEVICE_CALL), CALLS(ADDR_CREATE_FIRST_DEVICE), CALL_TO(CreateFirstDevice) },
};

const Feature k_window_mode_feature = {
    .name = "window mode",
    PATCHES(k_window_mode_patches),
};

/* ===== Vsync ===== */

/* mov [esi+16Ch], ebx: the present interval, always 1 */
#define ADDR_SET_INTERVAL     0x006E3A19
#define ADDR_SET_INTERVAL_END 0x006E3A1F
#define SET_INTERVAL_SIZE     6

__attribute__((used)) static DWORD g_present_interval = D3DPRESENT_INTERVAL_ONE;

ASM_STUB(SetPresentInterval,
    "pushl %eax\n"
    "movl _g_present_interval, %eax\n"
    "movl %eax, 0x16C(%esi)\n"
    "popl %eax\n"
    RETURN_TO(ADDR_SET_INTERVAL_END)
);

void UpdateVsync(void)
{
    g_present_interval = g_settings.vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
}

static int PrepareVsync(void)
{
    UpdateVsync();
    return 1;
}

static const PatchEntry k_vsync_patches[] = {
    { SITE(ADDR_SET_INTERVAL), HOLDS(0x89, 0x9E, 0x6C, 0x01, 0x00, 0x00),
      JUMP_OVER(SetPresentInterval, SET_INTERVAL_SIZE) },
};

const Feature k_vsync_feature = {
    .name = "vsync",
    PATCHES(k_vsync_patches),
    .prepare = PrepareVsync,
};

/* ===== Device hooks ===== */

#define ADDR_TEXTURE_SLEEP 0x006020D5 /* push 10; call Sleep: after every texture loaded in the background */
#define TEXTURE_SLEEP_SIZE 8

typedef DEVICE_METHOD_TYPE(Present) PresentFn;
typedef DEVICE_METHOD_TYPE(CreateTexture) CreateTextureFn;
typedef DEVICE_METHOD_TYPE(SetTexture) SetTextureFn;

static PresentFn g_present;
static CreateTextureFn g_create_texture;
static SetTextureFn g_set_texture;
static void **volatile g_hooked_vtable;

static LONGLONG Now(void)
{
    LARGE_INTEGER now;

    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

static HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice9 *device, const RECT *source, const RECT *target,
                                             HWND window, const RGNDATA *dirty)
{
    LONGLONG profile_start;
    LONGLONG started;
    HRESULT result;

    if (g_settings.probe_constants)
        ConstantProbeFrame();
    if (g_settings.probe_draws)
        DrawProbeFrame();
    profile_start = ProfileStart();
    started = Now();
    result = g_present(device, source, target, window, dirty);
    g_present_ticks += Now() - started;
    ProfileStop(PROFILE_PRESENT, profile_start);
    return result;
}

static HRESULT STDMETHODCALLTYPE CreateTextureHook(IDirect3DDevice9 *device, UINT width, UINT height, UINT levels,
                                                   DWORD usage, D3DFORMAT format, D3DPOOL pool,
                                                   IDirect3DTexture9 **texture, HANDLE *shared)
{
    HRESULT result = g_create_texture(device, width, height, levels, usage, format, pool, texture, shared);

    if (FAILED(result) || !texture || !*texture)
        return result;
    NoticeButtonTexture(*texture, width, height, format);
    if (g_settings.dump_textures)
        RememberTexture(*texture, usage);
    return result;
}

static HRESULT STDMETHODCALLTYPE SetTextureHook(IDirect3DDevice9 *device, DWORD stage, IDirect3DBaseTexture9 *texture)
{
    return g_set_texture(device, stage, ButtonTextureFor(texture));
}

static void HookDevice(void)
{
    IDirect3DDevice9 *device = game_device.device;
    void **vtable;

    if (!device)
        return;
    vtable = *(void ***)device;
    if (vtable == g_hooked_vtable)
        return;
    PatchVtableEntry(vtable, DEVICE_METHOD(CreateTexture), CreateTextureHook, &g_create_texture);
    PatchVtableEntry(vtable, DEVICE_METHOD(SetTexture), SetTextureHook, &g_set_texture);
    PatchVtableEntry(vtable, DEVICE_METHOD(Present), PresentHook, &g_present);
    if (g_settings.probe_constants)
        ConstantProbeHook(vtable);
    if (g_settings.probe_draws)
        DrawProbeHook(vtable);
    g_hooked_vtable = vtable;
    Log("device hooks installed\n");
}

/* The button texture is created soon after the device, before the first frame. */
static DWORD WINAPI WaitForDevice(LPVOID unused)
{
    (void)unused;
    while (!g_hooked_vtable) {
        HookDevice();
        Sleep(1);
    }
    return 0;
}

static void StartDeviceWait(void)
{
    CloseHandle(CreateThread(NULL, 0, WaitForDevice, NULL, 0, NULL));
}

static const PatchEntry k_device_hooks_patches[] = {
    { SITE(ADDR_TEXTURE_SLEEP), HOLDS(0x6A, 0x0A, 0xFF, 0x15, 0xAC, 0x10, 0x75, 0x00), NOPS_OVER(TEXTURE_SLEEP_SIZE) },
};

const Feature k_device_hooks_feature = {
    .name = "background texture loading without pauses",
    PATCHES(k_device_hooks_patches),
    .finish = StartDeviceWait,
};

void DeviceHooksFrame(void)
{
    HookDevice();
}
