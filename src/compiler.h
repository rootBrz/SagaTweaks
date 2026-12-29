/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "common.h"
#include <d3dx9shader.h>

extern int g_fast_shader_compile;
extern int g_shader_cache;

int CompilerReady(void);
void CompilerInstall(void);
void CompilerPreload(void);   /* slow: call it last, off the game's thread */
HRESULT WINAPI CompilerHook(const char *, UINT, const D3DXMACRO *, ID3DXInclude *, const char *, const char *, DWORD,
                            ID3DXBuffer **, ID3DXBuffer **, ID3DXConstantTable **);
