/* SPDX-License-Identifier: GPL-3.0-only */
#include "shaders/shaders.h"

#include "settings.h"
#include "support/log.h"
#include "support/patch.h"

#define ADDR_COMPILE         0x0074FB2C
#define ADDR_COMPILE_VS_CALL 0x00743E69
#define ADDR_COMPILE_PS_CALL 0x00743ED5

typedef HRESULT (WINAPI *CreateBufferFn)(UINT size, ID3DXBuffer **buffer);
typedef HRESULT (WINAPI *GetConstantsFn)(const DWORD *bytecode, ID3DXConstantTable **constants);

static CompileShaderFn g_compile;
static CreateBufferFn g_create_buffer;
static GetConstantsFn g_get_constants;
static volatile LONG g_loading_pack; /* a shader not found yet may still come from it */

/* --- From the cache --- */

static HRESULT CreateFromBytecode(const Shader *cached, ID3DXBuffer **shader, ID3DXConstantTable **constants)
{
    HRESULT result = g_create_buffer(cached->bytecode_size, shader);
    void *bytecode;

    if (FAILED(result))
        return result;
    bytecode = ID3DXBuffer_GetBufferPointer(*shader);
    memcpy(bytecode, cached->bytecode, cached->bytecode_size);
    if (!constants)
        return S_OK;
    result = g_get_constants(bytecode, constants);
    if (FAILED(result)) {
        ID3DXBuffer_Release(*shader);
        *shader = NULL;
    }
    return result;
}

static int CreateFromMemory(const ShaderKey *key, ID3DXBuffer **shader, ID3DXConstantTable **constants)
{
    Shader cached;

    return FindShader(key->hash, key->source_size, &cached) && SUCCEEDED(CreateFromBytecode(&cached, shader, constants));
}

static int CreateFromCache(const ShaderKey *key, ID3DXBuffer **shader, ID3DXConstantTable **constants)
{
    int created = CreateFromMemory(key, shader, constants);

    while (!created && g_loading_pack) { /* waiting is shorter than compiling */
        Sleep(1);
        created = CreateFromMemory(key, shader, constants);
    }
    return created || (LoadShaderFile(key) && CreateFromMemory(key, shader, constants));
}

/* --- The hook --- */

static int IsRoundCount(unsigned count)
{
    return count == 1 || count % 16 == 0;
}

static void CountHit(void)
{
    static unsigned hits;

    if (IsRoundCount(++hits))
        Log("shader cache hits: %u\n", hits);
}

static void CountStore(void)
{
    static unsigned stores;

    if (IsRoundCount(++stores))
        Log("shader cache stores: %u\n", stores);
}

static HRESULT CompileAndSave(const ShaderKey *key, ID3DXBuffer **shader, ID3DXBuffer **errors,
                              ID3DXConstantTable **constants)
{
    DWORD started = GetTickCount();
    HRESULT result;

    Log("shader cache miss: %016llx %s/%s flags %08lx source %u bytes\n", (unsigned long long)key->hash, key->function,
        key->profile, (unsigned long)key->flags, (unsigned)key->source_size);
    result = g_compile(key->source, key->source_size, NULL, NULL, key->function, key->profile, key->flags, shader,
                       errors, constants);
    Log("shader cache miss result: %016llx hr %08lx compile %lu ms\n", (unsigned long long)key->hash, result,
        GetTickCount() - started);
    if (SUCCEEDED(result) && *shader) {
        SaveShader(key, ID3DXBuffer_GetBufferPointer(*shader), ID3DXBuffer_GetBufferSize(*shader));
        CountStore();
    }
    return result;
}

static int IsCacheable(const char *source, UINT source_size, const D3DXMACRO *defines, const ID3DXInclude *include,
                       const char *function, const char *profile)
{
    if (!g_settings.shader_cache || defines || include)
        return 0;
    return source && source_size && function && profile;
}

HRESULT WINAPI CompileShader(const char *source, UINT source_size, const D3DXMACRO *defines, ID3DXInclude *include,
                             const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                             ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    ShaderKey key;

    if (!g_compile)
        return E_FAIL;
    /* Shader model 3 has flow control; avoiding it makes the compiler unroll large shaders. */
    if (g_settings.fast_shader_compile)
        flags &= ~D3DXSHADER_AVOID_FLOW_CONTROL;
    if (!shader || !IsCacheable(source, source_size, defines, include, function, profile))
        return g_compile(source, source_size, defines, include, function, profile, flags, shader, errors, constants);

    key = MakeShaderKey(source, source_size, function, profile, flags);
    if (!CreateFromCache(&key, shader, constants))
        return CompileAndSave(&key, shader, errors, constants);
    if (errors)
        *errors = NULL;
    CountHit();
    return S_OK;
}

/* --- Installation --- */

static int IsWanted(void)
{
    return g_settings.fast_shader_compile || g_settings.shader_cache;
}

static int LoadCompiler(void)
{
    HMODULE d3dx = GetModuleHandleA("d3dx9_35.dll");

    if (!d3dx) {
        Log("D3DX9_35 not loaded; shader compile patch skipped\n");
        return 0;
    }
    g_compile = (CompileShaderFn)(void *)GetProcAddress(d3dx, "D3DXCompileShader");
    g_create_buffer = (CreateBufferFn)(void *)GetProcAddress(d3dx, "D3DXCreateBuffer");
    g_get_constants = (GetConstantsFn)(void *)GetProcAddress(d3dx, "D3DXGetShaderConstantTable");
    if (g_compile && g_create_buffer && g_get_constants)
        return 1;
    Log("D3DX shader functions not found; shader compile patch skipped\n");
    return 0;
}

static void OpenCache(void)
{
    if (!g_settings.shader_cache)
        return;
    if (OpenCacheFolder()) {
        g_loading_pack = 1;
        return;
    }
    Log("shader cache path unavailable; cache disabled\n");
    g_settings.shader_cache = 0;
}

static int PrepareCompiler(void)
{
    if (!LoadCompiler())
        return 0;
    OpenCache();
    return 1;
}

static const PatchEntry k_shader_compiler_patches[] = {
    { SITE(ADDR_COMPILE_VS_CALL), CALLS(ADDR_COMPILE), CALL_TO(CompileShader) },
    { SITE(ADDR_COMPILE_PS_CALL), CALLS(ADDR_COMPILE), CALL_TO(CompileShader) },
};

const Feature k_shader_compiler_feature = {
    .name = "shader compiler and cache",
    .is_on = IsWanted,
    PATCHES(k_shader_compiler_patches),
    .prepare = PrepareCompiler,
};

void PreloadShaders(void)
{
    DWORD started = GetTickCount();
    DWORD pack_loaded;
    unsigned packed;
    unsigned files;

    if (!g_loading_pack)
        return;
    packed = LoadShaderPack();
    g_loading_pack = 0;
    pack_loaded = GetTickCount();
    files = LoadShaderFiles();
    Log("shader cache preloaded: %u from the pack in %lu ms, %u from files in %lu ms\n", packed, pack_loaded - started,
        files, GetTickCount() - pack_loaded);
}
