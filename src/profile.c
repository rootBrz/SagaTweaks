/* SPDX-License-Identifier: GPL-3.0-only */
/* Opt-in QPC profiler. Per-thread counters avoid adding a shared lock to the measured paths. */
#include "all.h"
#include <d3dx9shader.h>
#include <d3dx9tex.h>

#define ADDR_LOCK_ENTER 0x004FFAA0u
#define ADDR_TEXTURE_LOAD 0x00601E20u
#define ADDR_SHADER_BUILD 0x00743DA0u
#define ADDR_LIMITER 0x004FD050u

int g_profile;

typedef void (__cdecl *VoidIntFn)(int);
typedef int (__cdecl *TextureLoadFn)(int, int, int);
typedef int (__cdecl *AreaLoadFn)(void);
typedef int (__cdecl *MainFrameFn)(int, int);
typedef int (__cdecl *ShaderBuildFn)(int, int, int, int, int, int, int, int);
typedef double (__cdecl *LimiterFn)(void);

typedef struct ProfileThread ProfileThread;
struct ProfileThread {
    ProfileThread *next;
    DWORD id;
    DWORD calls[PROFILE_COUNT], total_us[PROFILE_COUNT], max_us[PROFILE_COUNT];
};

static const char *const k_names[PROFILE_COUNT] = {
    "game update", "limiter/render", "render lock", "texture lock", "other lock", "texture load", "shader build",
    "file I/O", "WAV I/O", "prompt HID", "Present", "D3DX compile", "Create VS", "Create PS", "Texture API"
};

static VoidIntFn g_orig_lock;
static VoidIntFn g_orig_leave;
static TextureLoadFn g_orig_texture;
static ShaderBuildFn g_orig_shader;
static LimiterFn g_orig_limiter;
typedef int (__cdecl *CreateShaderFn)(int, int);
typedef HRESULT (WINAPI *Compile35Fn)(const char *, UINT, const D3DXMACRO *, ID3DXInclude *, const char *, const char *, DWORD,
                                      ID3DXBuffer **, ID3DXBuffer **, ID3DXConstantTable **);
static CreateShaderFn g_orig_create_vs, g_orig_create_ps;
static Compile35Fn g_d3dx_compile;
typedef HRESULT (__cdecl *TextureExFn)(const void *, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                      DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO *, PALETTEENTRY *, IDirect3DTexture9 **);
static TextureExFn g_texture_ex;
typedef HRESULT (__cdecl *TextureFn)(const void *, UINT, IDirect3DTexture9 **);
typedef HRESULT (__cdecl *CubeTextureFn)(const void *, UINT, IDirect3DCubeTexture9 **);
static TextureFn g_texture_plain;
static CubeTextureFn g_texture_cube;
static CRITICAL_SECTION g_profile_lock;
static ProfileThread *g_threads;
static LARGE_INTEGER g_freq;
static __thread ProfileThread *g_thread;

static ProfileThread *ThreadStats(void)
{
    ProfileThread *t = g_thread;

    if (t)
        return t;
    t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    t->id = GetCurrentThreadId();
    EnterCriticalSection(&g_profile_lock);
    t->next = g_threads;
    g_threads = t;
    LeaveCriticalSection(&g_profile_lock);
    g_thread = t;
    return t;
}

LONGLONG ProfileStart(int slot)
{
    LARGE_INTEGER now;

    (void)slot;
    if (!g_profile || !g_freq.QuadPart || !ThreadStats())
        return 0;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

void ProfileStop(int slot, LONGLONG start)
{
    LARGE_INTEGER now;
    DWORD us;
    ProfileThread *t = g_thread;

    if (!start || !t)
        return;
    QueryPerformanceCounter(&now);
    us = (DWORD)((now.QuadPart - start) * 1000000.0 / (double)g_freq.QuadPart);
    t->calls[slot]++;
    t->total_us[slot] += us;
    if (t->max_us[slot] < us)
        t->max_us[slot] = us;
}

static void __cdecl ProfileLockEnter(int index)
{
    static const uintptr_t texture_sites[] = { 0x00601FE6u, 0x0060219Bu, 0x006022ABu };
    uintptr_t return_address = (uintptr_t)__builtin_return_address(0);
    int slot = PROFILE_LOCK_OTHER;
    LONGLONG start;
    size_t i;

    if (return_address == 0x004FD0F6u)
        slot = PROFILE_LOCK_RENDER;
    else
        for (i = 0; i < sizeof texture_sites / sizeof texture_sites[0]; i++)
            if (return_address == texture_sites[i])
                slot = PROFILE_LOCK_TEXTURE;
    start = ProfileStart(slot);
    g_orig_lock(index);
    ProfileStop(slot, start);
}

static void __cdecl ProfileLockLeave(int index)
{
    g_orig_leave(index);
}

static void LogSlowStack(const char *kind, LONGLONG start)
{
    LARGE_INTEGER now;
    DWORD us;
    void *frames[8];
    WORD count;
    char line[240];
    static int logged;

    if (!start || logged >= 20)
        return;
    QueryPerformanceCounter(&now);
    us = (DWORD)((now.QuadPart - start) * 1000000.0 / (double)g_freq.QuadPart);
    if (us < 10000)
        return;
    count = RtlCaptureStackBackTrace(0, 8, frames, NULL);
    if (!count)
        return;
    snprintf(line, sizeof line, "%s stack: %.1f ms tid %lu | %08x %08x %08x %08x %08x %08x",
             kind, us / 1000.0, GetCurrentThreadId(), (uintptr_t)frames[0], (uintptr_t)frames[1], (uintptr_t)frames[2],
             (uintptr_t)frames[3], (uintptr_t)frames[4], (uintptr_t)frames[5]);
    Log(line);
    logged++;
}

static int __cdecl ProfileTextureLoad(int a1, int a2, int a3)
{
    LONGLONG start = ProfileStart(PROFILE_TEXTURE);
    int result = g_orig_texture(a1, a2, a3);

    ProfileStop(PROFILE_TEXTURE, start);
    LogSlowStack("texture", start);
    return result;
}

static int __cdecl ProfileAreaLoad(void)
{
    BOOL worker = ((BOOL (__cdecl *)(void))0x004FF0A0u)();
    int area = *(const int *)0x0093D848u;
    DWORD started = GetTickCount();
    int result;
    char line[160];

    snprintf(line, sizeof line, "area load begin: area %d %s tid %lu", area, worker ? "worker" : "MAIN", GetCurrentThreadId());
    Log(line);
    result = g_preload_all ? AreaLoad() : ((AreaLoadFn)0x00560630u)();
    snprintf(line, sizeof line, "area load end: area %d %s %lu ms", area, worker ? "worker" : "MAIN", GetTickCount() - started);
    Log(line);
    return result;
}

static int __cdecl ProfileAreaActivate(void)
{
    const uint8_t *scene = *(const uint8_t **)0x00802C58u;
    int area = scene ? *(const int *)(scene + 0x11C) : -1;
    DWORD started = GetTickCount();
    int result;
    char line[128];

    snprintf(line, sizeof line, "area activate begin: area %d tid %lu", area, GetCurrentThreadId());
    Log(line);
    result = g_preload_all ? AreaActivate() : ((AreaLoadFn)0x00560AA0u)();
    snprintf(line, sizeof line, "area activate end: area %d %lu ms", area, GetTickCount() - started);
    Log(line);
    return result;
}

static int __cdecl ProfileAreaCleanup(void)
{
    DWORD started = GetTickCount();
    int result = g_preload_all ? AreaCleanup() : ((AreaLoadFn)0x005605B0u)();
    DWORD elapsed = GetTickCount() - started;

    if (elapsed > 1) {
        char line[96];

        snprintf(line, sizeof line, "area cleanup: %lu ms tid %lu", elapsed, GetCurrentThreadId());
        Log(line);
    }
    return result;
}

static int __cdecl ProfileMainFrame(int a1, int a2)
{
    DWORD started = GetTickCount();
    int result = ((MainFrameFn)0x00492B40u)(a1, a2);
    DWORD elapsed = GetTickCount() - started;

    if (elapsed > 30) {
        char line[96];

        snprintf(line, sizeof line, "main frame stall: %lu ms", elapsed);
        Log(line);
    }
    return result;
}

static int __cdecl ProfileShaderBuild(int a1, int a2, int a3, int a4, int a5, int a6, int a7, int a8)
{
    LONGLONG start = ProfileStart(PROFILE_SHADER);
    int result = g_orig_shader(a1, a2, a3, a4, a5, a6, a7, a8);

    ProfileStop(PROFILE_SHADER, start);
    {
        static int logged;
        char line[96];

        if (!logged++) {
            snprintf(line, sizeof line, "shader record: %08x", a1);
            Log(line);
        }
    }
    LogSlowStack("shader", start);
    return result;
}

static int __cdecl ProfileCreateVS(int a1, int a2)
{
    LONGLONG start = ProfileStart(PROFILE_VS_CREATE);
    int result = g_orig_create_vs(a1, a2);

    ProfileStop(PROFILE_VS_CREATE, start);
    return result;
}

static int __cdecl ProfileCreatePS(int a1, int a2)
{
    LONGLONG start = ProfileStart(PROFILE_PS_CREATE);
    int result = g_orig_create_ps(a1, a2);

    ProfileStop(PROFILE_PS_CREATE, start);
    return result;
}

static HRESULT WINAPI ProfileD3DXCompile(const char *source, UINT source_len, const D3DXMACRO *defines, ID3DXInclude *include,
                                         const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                                         ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    LONGLONG start = ProfileStart(PROFILE_D3DX);
    HRESULT result = g_d3dx_compile(source, source_len, defines, include, function, profile, flags, shader, errors, constants);

    ProfileStop(PROFILE_D3DX, start);
    return result;
}

static HRESULT __cdecl ProfileTextureEx(const void *data, UINT size, UINT w, UINT h, UINT levels, DWORD usage,
                                       D3DFORMAT format, D3DPOOL pool, DWORD filter, DWORD mip, D3DCOLOR colorkey,
                                       D3DXIMAGE_INFO *info, PALETTEENTRY *palette, IDirect3DTexture9 **out)
{
    LONGLONG start = ProfileStart(PROFILE_TEXTURE_API);
    HRESULT result;

    {
        static int logged;
        char line[128];

        if (!logged++) {
            snprintf(line, sizeof line, "texture API enter: %u %u %u %u", w, h, levels, (unsigned)format);
            Log(line);
        }
    }
    result = g_texture_ex(data, size, w, h, levels, usage, format, pool, filter, mip, colorkey, info, palette, out);
    ProfileStop(PROFILE_TEXTURE_API, start);
    return result;
}

static HRESULT __cdecl ProfileTexturePlain(const void *data, UINT size, IDirect3DTexture9 **out)
{
    LONGLONG start = ProfileStart(PROFILE_TEXTURE_API);
    HRESULT result;
    static int logged;
    char line[96];

    if (!logged++) {
        snprintf(line, sizeof line, "plain texture API enter: %p %u header %02x %02x %02x %02x dims %ux%u mips %u fourcc %08x bits %u", data, size,
                 ((const uint8_t *)data)[0], ((const uint8_t *)data)[1], ((const uint8_t *)data)[2], ((const uint8_t *)data)[3],
                 *(const uint32_t *)((const uint8_t *)data + 16), *(const uint32_t *)((const uint8_t *)data + 12),
                 *(const uint32_t *)((const uint8_t *)data + 28), *(const uint32_t *)((const uint8_t *)data + 84),
                 *(const uint32_t *)((const uint8_t *)data + 88));
        Log(line);
    }
    result = g_texture_plain(data, size, out);

    ProfileStop(PROFILE_TEXTURE_API, start);
    return result;
}

static HRESULT __cdecl ProfileTextureCube(const void *data, UINT size, IDirect3DCubeTexture9 **out)
{
    LONGLONG start = ProfileStart(PROFILE_TEXTURE_API);
    HRESULT result = g_texture_cube(data, size, out);

    ProfileStop(PROFILE_TEXTURE_API, start);
    return result;
}

static double __cdecl ProfileLimiter(void)
{
    LONGLONG start = ProfileStart(PROFILE_LIMITER);
    double result = g_orig_limiter();

    ProfileStop(PROFILE_LIMITER, start);
    return result;
}

int ProfileReady(void)
{
    return !g_profile ||
           (Matches(0x004930D1u, (const uint8_t[]){ 0xE8, 0x5A, 0xD5, 0x0C, 0x00 }, 5) &&
            Matches(0x006DE196u, (const uint8_t[]){ 0xE8, 0xA5, 0x49, 0xDB, 0xFF }, 5) &&
            Matches(0x00493C06u, (const uint8_t[]){ 0xE8, 0xA5, 0xC9, 0x0C, 0x00 }, 5) &&
            Matches(0x00560A1Au, (const uint8_t[]){ 0x68, 0x30, 0x06, 0x56, 0x00 }, 5) &&
            Matches(0x004930F0u, (const uint8_t[]){ 0xE8, 0xAB, 0xD9, 0x0C, 0x00 }, 5) &&
            Matches(ADDR_LOCK_ENTER, (const uint8_t[]){ 0x8B, 0x44, 0x24, 0x04, 0x8D, 0x48, 0xFF, 0x83, 0xF9, 0x0B }, 10) &&
            Matches(0x004FFAC0u, (const uint8_t[]){ 0x8B, 0x44, 0x24, 0x04, 0x8D, 0x48, 0xFF, 0x83, 0xF9, 0x0B, 0x77, 0x11 }, 12) &&
            Matches(ADDR_TEXTURE_LOAD, (const uint8_t[]){ 0x83, 0xEC, 0x30, 0xA1, 0x90, 0x4D, 0x85, 0x02, 0x53 }, 9) &&
            Matches(ADDR_SHADER_BUILD, (const uint8_t[]){ 0x83, 0xEC, 0x14, 0x8B, 0x44, 0x24, 0x30, 0x8B, 0x4C, 0x24, 0x28, 0x8B, 0x54, 0x24, 0x24 }, 15) &&
            Matches(ADDR_LIMITER, (const uint8_t[]){ 0x83, 0xEC, 0x20, 0x55, 0x57 }, 5) &&
            Matches(0x00743F47u, (const uint8_t[]){ 0xE8, 0x24, 0x09, 0xFA, 0xFF }, 5) &&
            Matches(0x00743F81u, (const uint8_t[]){ 0xE8, 0xEA, 0x07, 0xFA, 0xFF }, 5) &&
            Matches(0x00743E69u, (const uint8_t[]){ 0xE8, 0xBE, 0xBC, 0x00, 0x00 }, 5) && Matches(0x00743ED5u, (const uint8_t[]){ 0xE8, 0x52, 0xBC, 0x00, 0x00 }, 5) &&
            Matches(0x006020B6u, (const uint8_t[]){ 0xE8, 0x75, 0x39, 0x0E, 0x00 }, 5) &&
            Matches(0x005F8E7Au, (const uint8_t[]){ 0xE8, 0x71, 0xCB, 0x0E, 0x00 }, 5) &&
            Matches(0x0060200Du, (const uint8_t[]){ 0xE8, 0x7E, 0x3A, 0x0E, 0x00 }, 5));
}

void ProfileInstall(void)
{
    int ok;

    if (!g_profile)
        return;
    InitializeCriticalSection(&g_profile_lock);
    QueryPerformanceFrequency(&g_freq);
    g_orig_lock = MakeTrampoline((const void *)ADDR_LOCK_ENTER, 10, ADDR_LOCK_ENTER + 10);
    g_orig_leave = MakeTrampoline((const void *)0x004FFAC0u, 12, 0x004FFACCu);
    g_orig_texture = MakeTrampoline((const void *)ADDR_TEXTURE_LOAD, 9, ADDR_TEXTURE_LOAD + 9);
    g_orig_shader = MakeTrampoline((const void *)ADDR_SHADER_BUILD, 15, ADDR_SHADER_BUILD + 15);
    g_orig_limiter = MakeTrampoline((const void *)ADDR_LIMITER, 5, ADDR_LIMITER + 5);
    g_orig_create_vs = (CreateShaderFn)0x006E4870u;
    g_orig_create_ps = (CreateShaderFn)0x006E4770u;
    g_texture_ex = (TextureExFn)0x006E5A30u;
    g_texture_plain = (TextureFn)0x006E59F0u;
    g_texture_cube = (CubeTextureFn)0x006E5A90u;
    {
        HMODULE d3dx;

        if (g_fast_shader_compile || g_shader_cache) {
            g_d3dx_compile = CompilerHook;
        } else {
            d3dx = GetModuleHandleA("d3dx9_35.dll");
            if (d3dx)
                g_d3dx_compile = (Compile35Fn)(void *)GetProcAddress(d3dx, "D3DXCompileShader");
        }
    }
    ok = g_orig_lock && g_orig_leave && g_orig_texture && g_orig_shader && g_orig_limiter && g_orig_create_vs && g_orig_create_ps && g_d3dx_compile;
    if (ok) {
        ok = PatchJmp(ADDR_LOCK_ENTER, ProfileLockEnter, 10);
        ok &= PatchJmp(0x004FFAC0u, ProfileLockLeave, 12);
        ok &= PatchJmp(ADDR_TEXTURE_LOAD, ProfileTextureLoad, 9);
        ok &= PatchCall(0x004930D1u, ProfileAreaLoad);
        ok &= PatchPtr(0x00560A1Bu, ProfileAreaLoad);
        ok &= PatchCall(0x004930F0u, ProfileAreaActivate);
        ok &= PatchCall(0x006DE196u, ProfileMainFrame);
        ok &= PatchCall(0x00493C06u, ProfileAreaCleanup);
        ok &= PatchJmp(ADDR_SHADER_BUILD, ProfileShaderBuild, 15);
        ok &= PatchJmp(ADDR_LIMITER, ProfileLimiter, 5);
        ok &= PatchCall(0x00743F47u, ProfileCreateVS);
        ok &= PatchCall(0x00743F81u, ProfileCreatePS);
        ok &= PatchCall(0x00743E69u, ProfileD3DXCompile) && PatchCall(0x00743ED5u, ProfileD3DXCompile);
        ok &= PatchCall(0x006020B6u, ProfileTextureEx);
        ok &= PatchCall(0x005F8E7Au, ProfileTexturePlain);
        ok &= PatchCall(0x0060200Du, ProfileTextureCube);
    }
    Log(ok ? "hotpath profiler installed" : "hotpath profiler patch FAILED");
}

void ProfileFrame(void)
{
    static DWORD last;
    DWORD now = GetTickCount();
    ProfileThread *t;
    unsigned calls[PROFILE_COUNT] = { 0 }, total[PROFILE_COUNT] = { 0 }, maximum[PROFILE_COUNT] = { 0 };
    int i;

    if (!g_profile || now - last < 1000)
        return;
    last = now;
    EnterCriticalSection(&g_profile_lock);
    for (t = g_threads; t; t = t->next)
        for (i = 0; i < PROFILE_COUNT; i++) {
            unsigned max = (unsigned)InterlockedExchange((volatile LONG *)&t->max_us[i], 0);

            calls[i] += (unsigned)InterlockedExchange((volatile LONG *)&t->calls[i], 0);
            total[i] += (unsigned)InterlockedExchange((volatile LONG *)&t->total_us[i], 0);
            if (maximum[i] < max)
                maximum[i] = max;
        }
    LeaveCriticalSection(&g_profile_lock);
    for (i = 0; i < PROFILE_COUNT; i++)
        if (calls[i] || maximum[i]) {
            char line[192];

            snprintf(line, sizeof line, "profile %-13s calls %5u total %8.1f ms max %7.1f ms",
                     k_names[i], calls[i], total[i] / 1000.0, maximum[i] / 1000.0);
            Log(line);
        }
}
