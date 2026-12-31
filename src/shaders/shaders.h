/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <d3dx9shader.h>

#include "support/common.h"
#include "support/patch.h"

typedef HRESULT (WINAPI *CompileShaderFn)(const char *source, UINT source_size, const D3DXMACRO *defines,
                                          ID3DXInclude *include, const char *function, const char *profile,
                                          DWORD flags, ID3DXBuffer **shader, ID3DXBuffer **errors,
                                          ID3DXConstantTable **constants);

extern const Feature k_shader_compiler_feature;

/* Reads the whole cache into memory. Slow (disk, virus scanner): call it last, off the game's thread. */
void PreloadShaders(void);

/* Stands in for D3DXCompileShader. */
HRESULT WINAPI CompileShader(const char *source, UINT source_size, const D3DXMACRO *defines, ID3DXInclude *include,
                             const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                             ID3DXBuffer **errors, ID3DXConstantTable **constants);

/* The source is not kept: it is 90 % of the cache, and the hash stands for it. */
typedef struct Shader {
    uint64_t hash;
    uint32_t source_size;
    uint32_t bytecode_size;
    const uint8_t *bytecode;
} Shader;

int FindShader(uint64_t hash, uint32_t source_size, Shader *found);
int HasShader(uint64_t hash);

/* The bytecode has to stay in memory. Returns 0 if the shader is already there or memory ran out. */
int AddShader(Shader shader);
int AddShaderCopy(Shader shader);

/* What a shader is compiled from. */
typedef struct ShaderKey {
    const char *source;
    uint32_t source_size;
    const char *function;
    uint32_t function_size;
    const char *profile;
    uint32_t profile_size;
    uint32_t flags;
    uint64_t hash;
} ShaderKey;

ShaderKey MakeShaderKey(const char *source, uint32_t source_size, const char *function, const char *profile,
                        uint32_t flags);

/* ShaderCache beside the game. Returns 0 if the game's path is unknown. */
int OpenCacheFolder(void);

/* These read into the memory cache and return the number of shaders added. */
unsigned LoadShaderPack(void);
unsigned LoadShaderFiles(void);

/* One shader, from its own file into the memory cache. */
int LoadShaderFile(const ShaderKey *key);

/* To its file and into the memory cache. */
void SaveShader(const ShaderKey *key, const void *bytecode, uint32_t bytecode_size);
