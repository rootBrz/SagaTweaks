/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include <d3dx9tex.h>

#include "areas/areas.h"
#include "settings.h"
#include "shaders/shaders.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_LOCK                0x004FFAA0
#define ADDR_LOAD_TEXTURE        0x00601E20
#define ADDR_BUILD_SHADER        0x00743DA0
#define ADDR_LIMITER             0x004FD050
#define LOCK_HEAD                10
#define LOAD_TEXTURE_HEAD        9
#define BUILD_SHADER_HEAD        15
#define LIMITER_HEAD             5

#define ADDR_AFTER_RENDER_LOCK   0x004FD0F6
static const uintptr_t k_after_texture_locks[] = { 0x00601FE6, 0x0060219B, 0x006022AB };

#define ADDR_AREA_LOAD_CALL      0x004930D1
#define ADDR_AREA_ACTIVATE_CALL  0x004930F0
#define ADDR_AREA_CLEANUP_CALL   0x00493C06
#define ADDR_PUSH_AREA_LOADER    0x00560A1A
#define ADDR_MAIN_FRAME          0x00492B40
#define ADDR_MAIN_FRAME_CALL     0x006DE196

#define ADDR_CREATE_VS           0x006E4870
#define ADDR_CREATE_VS_CALL      0x00743F47
#define ADDR_CREATE_PS           0x006E4770
#define ADDR_CREATE_PS_CALL      0x00743F81
#define ADDR_COMPILE             0x0074FB2C
#define ADDR_COMPILE_VS_CALL     0x00743E69
#define ADDR_COMPILE_PS_CALL     0x00743ED5

#define ADDR_TEXTURE_EX          0x006E5A30
#define ADDR_TEXTURE_EX_CALL     0x006020B6
#define ADDR_TEXTURE             0x006E59F0
#define ADDR_TEXTURE_CALL        0x005F8E7A
#define ADDR_CUBE_TEXTURE        0x006E5A90
#define ADDR_CUBE_TEXTURE_CALL   0x0060200D

#define SLOW_US 10000
#define MAX_SLOW_STACKS 20
#define STALL_MS 30

typedef struct DdsFile {
    uint8_t magic[4];
    uint8_t unknown_4[8];
    uint32_t height;
    uint32_t width;
    uint8_t unknown_20[8];
    uint32_t levels;
    uint8_t unknown_32[52];
    uint32_t fourcc;
    uint32_t bits;
} DdsFile;
CHECK_FIELD(DdsFile, height, 12);
CHECK_FIELD(DdsFile, levels, 28);
CHECK_FIELD(DdsFile, fourcc, 84);
CHECK_FIELD(DdsFile, bits, 88);

static void (__cdecl *g_lock)(int index);
static int (__cdecl *g_load_texture)(int a, int b, int c);
static int (__cdecl *g_build_shader)(int a, int b, int c, int d, int e, int f, int g, int h);
static double (__cdecl *g_limiter)(void);
static CompileShaderFn g_compile;

/* --- Locks, limiter --- */

static ProfileSlot LockSlot(uintptr_t caller)
{
    int i;

    if (caller == ADDR_AFTER_RENDER_LOCK)
        return PROFILE_LOCK_RENDER;
    for (i = 0; i < COUNT(k_after_texture_locks); i++)
        if (caller == k_after_texture_locks[i])
            return PROFILE_LOCK_TEXTURE;
    return PROFILE_LOCK_OTHER;
}

static void __cdecl LockHook(int index)
{
    ProfileSlot slot = LockSlot((uintptr_t)__builtin_return_address(0));
    LONGLONG started = ProfileStart();

    g_lock(index);
    ProfileStop(slot, started);
}

static double __cdecl LimiterHook(void)
{
    LONGLONG started = ProfileStart();
    double result = g_limiter();

    ProfileStop(PROFILE_LIMITER, started);
    return result;
}

/* --- Textures and shaders --- */

static void LogSlowStack(const char *what, LONGLONG started)
{
    static int logged;
    void *frames[6] = { 0 };
    DWORD time;

    if (!started || logged >= MAX_SLOW_STACKS)
        return;
    time = MicrosecondsSince(started);
    if (time < SLOW_US || !RtlCaptureStackBackTrace(0, COUNT(frames), frames, NULL))
        return;
    Log("%s stack: %.1f ms tid %lu | %p %p %p %p %p %p\n", what, time / 1000.0, GetCurrentThreadId(), frames[0],
        frames[1], frames[2], frames[3], frames[4], frames[5]);
    logged++;
}

static int __cdecl LoadTextureHook(int a, int b, int c)
{
    LONGLONG started = ProfileStart();
    int result = g_load_texture(a, b, c);

    ProfileStop(PROFILE_TEXTURE, started);
    LogSlowStack("texture", started);
    return result;
}

static int __cdecl BuildShaderHook(int record, int b, int c, int d, int e, int f, int g, int h)
{
    static int logged;
    LONGLONG started = ProfileStart();
    int result = g_build_shader(record, b, c, d, e, f, g, h);

    ProfileStop(PROFILE_SHADER, started);
    if (!logged)
        Log("shader record: %08x\n", (unsigned)record);
    logged = 1;
    LogSlowStack("shader", started);
    return result;
}

static int __cdecl CreateVsHook(int a, int b)
{
    LONGLONG started = ProfileStart();
    int result = CDECL_FN(int, ADDR_CREATE_VS, int, int)(a, b);

    ProfileStop(PROFILE_CREATE_VS, started);
    return result;
}

static int __cdecl CreatePsHook(int a, int b)
{
    LONGLONG started = ProfileStart();
    int result = CDECL_FN(int, ADDR_CREATE_PS, int, int)(a, b);

    ProfileStop(PROFILE_CREATE_PS, started);
    return result;
}

static HRESULT WINAPI CompileHook(const char *source, UINT source_size, const D3DXMACRO *defines, ID3DXInclude *include,
                                  const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                                  ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    LONGLONG started = ProfileStart();
    HRESULT result =
        g_compile(source, source_size, defines, include, function, profile, flags, shader, errors, constants);

    ProfileStop(PROFILE_COMPILE, started);
    return result;
}

static HRESULT __cdecl TextureExHook(const void *data, UINT size, UINT width, UINT height, UINT levels, DWORD usage,
                                     D3DFORMAT format, D3DPOOL pool, DWORD filter, DWORD mip_filter, D3DCOLOR color_key,
                                     D3DXIMAGE_INFO *info, PALETTEENTRY *palette, IDirect3DTexture9 **texture)
{
    static int logged;
    LONGLONG started = ProfileStart();
    HRESULT result;

    if (!logged)
        Log("texture API enter: %u %u %u %u\n", width, height, levels, (unsigned)format);
    logged = 1;
    result = CDECL_FN(HRESULT, ADDR_TEXTURE_EX, const void *, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, DWORD,
                      DWORD, D3DCOLOR, D3DXIMAGE_INFO *, PALETTEENTRY *, IDirect3DTexture9 **)(
        data, size, width, height, levels, usage, format, pool, filter, mip_filter, color_key, info, palette, texture);
    ProfileStop(PROFILE_TEXTURE_API, started);
    return result;
}

static HRESULT __cdecl TextureHook(const DdsFile *data, UINT size, IDirect3DTexture9 **texture)
{
    static int logged;
    LONGLONG started = ProfileStart();
    HRESULT result;

    if (!logged)
        Log("plain texture API enter: %p %u header %02x %02x %02x %02x dims %ux%u mips %u fourcc %08x bits %u\n",
            (const void *)data, size, data->magic[0], data->magic[1], data->magic[2], data->magic[3], data->width,
            data->height, data->levels, data->fourcc, data->bits);
    logged = 1;
    result = CDECL_FN(HRESULT, ADDR_TEXTURE, const void *, UINT, IDirect3DTexture9 **)(data, size, texture);
    ProfileStop(PROFILE_TEXTURE_API, started);
    return result;
}

static HRESULT __cdecl CubeTextureHook(const void *data, UINT size, IDirect3DCubeTexture9 **texture)
{
    LONGLONG started = ProfileStart();
    HRESULT result = CDECL_FN(HRESULT, ADDR_CUBE_TEXTURE, const void *, UINT, IDirect3DCubeTexture9 **)(data, size, texture);

    ProfileStop(PROFILE_TEXTURE_API, started);
    return result;
}

/* --- Areas --- */

static int __cdecl AreaLoadHook(void)
{
    const char *thread = GameOnWorkerThread() ? "worker" : "MAIN";
    int area = game_area_to_load;
    DWORD started = GetTickCount();
    int result;

    Log("area load begin: area %d %s tid %lu\n", area, thread, GetCurrentThreadId());
    result = g_settings.preload_areas ? LoadArea() : GameAreaLoad();
    Log("area load end: area %d %s %lu ms\n", area, thread, GetTickCount() - started);
    return result;
}

static int __cdecl AreaActivateHook(void)
{
    int area = game_loading_area ? game_loading_area->id : -1;
    DWORD started = GetTickCount();
    int result;

    Log("area activate begin: area %d tid %lu\n", area, GetCurrentThreadId());
    result = g_settings.preload_areas ? ActivateArea() : GameAreaActivate();
    Log("area activate end: area %d %lu ms\n", area, GetTickCount() - started);
    return result;
}

static int __cdecl AreaCleanupHook(void)
{
    DWORD started = GetTickCount();
    int result = g_settings.preload_areas ? CleanUpArea() : GameAreaCleanup();
    DWORD time = GetTickCount() - started;

    if (time > 1)
        Log("area cleanup: %lu ms tid %lu\n", time, GetCurrentThreadId());
    return result;
}

static int __cdecl MainFrameHook(int a, int b)
{
    DWORD started = GetTickCount();
    int result = CDECL_FN(int, ADDR_MAIN_FRAME, int, int)(a, b);
    DWORD time = GetTickCount() - started;

    if (time > STALL_MS)
        Log("main frame stall: %lu ms\n", time);
    return result;
}

/* --- Installation --- */

static int AreaCallsReady(void)
{
    return IsCallTo(ADDR_AREA_LOAD_CALL, ADDR_AREA_LOAD) && IsCallTo(ADDR_AREA_ACTIVATE_CALL, ADDR_AREA_ACTIVATE) &&
           IsCallTo(ADDR_AREA_CLEANUP_CALL, ADDR_AREA_CLEANUP) && IsCallTo(ADDR_MAIN_FRAME_CALL, ADDR_MAIN_FRAME) &&
           SITE_HOLDS(ADDR_PUSH_AREA_LOADER, 0x68, 0x30, 0x06, 0x56, 0x00);
}

static int GraphicsCallsReady(void)
{
    return IsCallTo(ADDR_CREATE_VS_CALL, ADDR_CREATE_VS) && IsCallTo(ADDR_CREATE_PS_CALL, ADDR_CREATE_PS) &&
           IsCallTo(ADDR_COMPILE_VS_CALL, ADDR_COMPILE) && IsCallTo(ADDR_COMPILE_PS_CALL, ADDR_COMPILE) &&
           IsCallTo(ADDR_TEXTURE_EX_CALL, ADDR_TEXTURE_EX) && IsCallTo(ADDR_TEXTURE_CALL, ADDR_TEXTURE) &&
           IsCallTo(ADDR_CUBE_TEXTURE_CALL, ADDR_CUBE_TEXTURE);
}

static int FunctionsReady(void)
{
    return SITE_HOLDS(ADDR_LOCK, 0x8B, 0x44, 0x24, 0x04, 0x8D, 0x48, 0xFF, 0x83, 0xF9, 0x0B) &&
           SITE_HOLDS(ADDR_LOAD_TEXTURE, 0x83, 0xEC, 0x30, 0xA1, 0x90, 0x4D, 0x85, 0x02, 0x53) &&
           SITE_HOLDS(ADDR_BUILD_SHADER, 0x83, 0xEC, 0x14, 0x8B, 0x44, 0x24, 0x30, 0x8B, 0x4C, 0x24, 0x28, 0x8B, 0x54,
                      0x24, 0x24) &&
           SITE_HOLDS(ADDR_LIMITER, 0x83, 0xEC, 0x20, 0x55, 0x57);
}

int ProfileHooksReady(void)
{
    return !g_settings.profile || (AreaCallsReady() && GraphicsCallsReady() && FunctionsReady());
}

static CompileShaderFn FindCompiler(void)
{
    HMODULE d3dx = GetModuleHandleA("d3dx9_35.dll");

    if (g_settings.fast_shader_compile || g_settings.shader_cache)
        return CompileShader;
    return d3dx ? (CompileShaderFn)(void *)GetProcAddress(d3dx, "D3DXCompileShader") : NULL;
}

void ProfileHooksInstall(void)
{
    PatchGroup group = { .name = "profiler" };

    if (!g_settings.profile)
        return;
    g_compile = FindCompiler();
    if (!g_compile) {
        Log("profiler FAILED: no shader compiler\n");
        return;
    }
    ProfileInit();
    HookFunction(&group, ADDR_LOCK, LockHook, LOCK_HEAD, &g_lock);
    HookFunction(&group, ADDR_LOAD_TEXTURE, LoadTextureHook, LOAD_TEXTURE_HEAD, &g_load_texture);
    HookFunction(&group, ADDR_BUILD_SHADER, BuildShaderHook, BUILD_SHADER_HEAD, &g_build_shader);
    HookFunction(&group, ADDR_LIMITER, LimiterHook, LIMITER_HEAD, &g_limiter);
    PatchCall(&group, ADDR_AREA_LOAD_CALL, AreaLoadHook);
    PatchValue(&group, ADDR_PUSH_AREA_LOADER + 1, (uint32_t)(uintptr_t)AreaLoadHook);
    PatchCall(&group, ADDR_AREA_ACTIVATE_CALL, AreaActivateHook);
    PatchCall(&group, ADDR_AREA_CLEANUP_CALL, AreaCleanupHook);
    PatchCall(&group, ADDR_MAIN_FRAME_CALL, MainFrameHook);
    PatchCall(&group, ADDR_CREATE_VS_CALL, CreateVsHook);
    PatchCall(&group, ADDR_CREATE_PS_CALL, CreatePsHook);
    PatchCall(&group, ADDR_COMPILE_VS_CALL, CompileHook);
    PatchCall(&group, ADDR_COMPILE_PS_CALL, CompileHook);
    PatchCall(&group, ADDR_TEXTURE_EX_CALL, TextureExHook);
    PatchCall(&group, ADDR_TEXTURE_CALL, TextureHook);
    PatchCall(&group, ADDR_CUBE_TEXTURE_CALL, CubeTextureHook);
    FinishPatches(&group);
}
