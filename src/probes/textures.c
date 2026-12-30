/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "support/image.h"
#include "support/log.h"

#define MAX_TEXTURES 4096
#define SMALLEST_WIDTH 32
#define LARGEST_SIDE 1024
#define FRAMES_BEFORE_DUMP 600

static IDirect3DTexture9 *g_textures[MAX_TEXTURES];
static int g_texture_count;

void RememberTexture(IDirect3DTexture9 *texture, DWORD usage)
{
    if (g_texture_count < MAX_TEXTURES && !(usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)))
        g_textures[g_texture_count++] = texture;
}

static void ReadArgb(const D3DLOCKED_RECT *locked, int width, int height, int has_alpha, uint8_t *rgba)
{
    int y;
    int i;

    for (y = 0; y < height; y++)
        SwapRedAndBlue((const uint8_t *)locked->pBits + y * locked->Pitch, rgba + (size_t)y * width * 4, width);
    if (has_alpha)
        return;
    for (i = 0; i < width * height; i++)
        rgba[i * 4 + 3] = 255;
}

static int ReadPixels(const D3DLOCKED_RECT *locked, const D3DSURFACE_DESC *surface, uint8_t *rgba)
{
    int width = (int)surface->Width;
    int height = (int)surface->Height;

    switch (surface->Format) {
    case D3DFMT_A8R8G8B8:
        ReadArgb(locked, width, height, 1, rgba);
        return 1;
    case D3DFMT_X8R8G8B8:
        ReadArgb(locked, width, height, 0, rgba);
        return 1;
    case D3DFMT_DXT1:
        DecodeDxt(locked->pBits, locked->Pitch, DXT1, width, height, rgba);
        return 1;
    case D3DFMT_DXT3:
        DecodeDxt(locked->pBits, locked->Pitch, DXT3, width, height, rgba);
        return 1;
    case D3DFMT_DXT5:
        DecodeDxt(locked->pBits, locked->Pitch, DXT5, width, height, rgba);
        return 1;
    default:
        return 0;
    }
}

static void WriteTexture(int index, const D3DSURFACE_DESC *surface, const uint8_t *rgba)
{
    char folder[MAX_PATH];
    char path[MAX_PATH];

    GetModuleFileNameA(NULL, folder, sizeof folder);
    strrchr(folder, '\\')[1] = 0;
    snprintf(path, sizeof path, "%.200sdump_%04d_%ux%u_f%d.tga", folder, index, surface->Width, surface->Height,
             (int)surface->Format);
    WriteTga(path, (int)surface->Width, (int)surface->Height, rgba);
}

static void DumpTexture(int index)
{
    IDirect3DTexture9 *texture = g_textures[index];
    D3DSURFACE_DESC surface;
    D3DLOCKED_RECT locked;
    uint8_t *rgba;

    if (FAILED(IDirect3DTexture9_GetLevelDesc(texture, 0, &surface)))
        return;
    if (surface.Width > LARGEST_SIDE || surface.Height > LARGEST_SIDE || surface.Width < SMALLEST_WIDTH)
        return;
    if (FAILED(IDirect3DTexture9_LockRect(texture, 0, &locked, NULL, D3DLOCK_READONLY)))
        return;
    rgba = calloc((size_t)surface.Width * surface.Height, 4);
    if (rgba && ReadPixels(&locked, &surface, rgba))
        WriteTexture(index, &surface, rgba);
    free(rgba);
    IDirect3DTexture9_UnlockRect(texture, 0);
}

/* DumpTextures=1: every texture as a TGA file next to the game, some frames into the first level. */
void TextureDumpFrame(int in_level)
{
    static int frames;
    int i;

    if (!in_level || ++frames != FRAMES_BEFORE_DUMP)
        return;
    for (i = 0; i < g_texture_count; i++)
        DumpTexture(i);
    Log("textures dumped\n");
}
