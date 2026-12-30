/* SPDX-License-Identifier: GPL-3.0-only */
/* Draws a few boxes on a floor with a camera like the game's, then the occlusion over them. Includes the implementation:
 * tests its static functions. Argument: a prefix for before.tga and after.tga. */
#undef NDEBUG
#include <assert.h>

#include "display/ambient_occlusion.c"
#include "support/image.h"

#define WIDTH 1280
#define HEIGHT 720
#define NEAR_PLANE 0.3f
#define FAR_PLANE 500.0f
#define SKY D3DCOLOR_ARGB(77, 120, 160, 220)

Settings g_settings = { .ambient_occlusion = 1 };

HRESULT WINAPI CompileShader(const char *source, UINT source_size, const D3DXMACRO *defines, ID3DXInclude *include,
                             const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                             ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    CompileShaderFn compile = (CompileShaderFn)(void *)GetProcAddress(LoadLibraryA("d3dx9_35.dll"), "D3DXCompileShader");

    assert(compile);
    return compile(source, source_size, defines, include, function, profile, flags, shader, errors, constants);
}

static void ReserveGameMemory(uintptr_t address)
{
    assert(VirtualAlloc((void *)(address & ~0xFFFFu), 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
}

/* --- Which part is the last solid one --- */

static void TestLastSolidPart(void)
{
    Material materials[] = { { .flags = 0x100 }, { .flags = 0x101 }, { .flags = 0x10A }, { .flags = 0x102 } };
    Material *pointers[] = { &materials[0], &materials[1], &materials[2], &materials[3], NULL };
    Scene scene = { .materials = pointers };
    Part solid = { .commands = "solid", .scene = &scene, .material_count = 1, .first_material = 0 };
    Part mixed = { .commands = "mixed", .scene = &scene, .material_count = 2, .first_material = 1 };
    Part glass = { .commands = "glass", .scene = &scene, .material_count = 2, .first_material = 3 };
    Part direct = { .commands = "direct" };
    Part *parts[] = { &solid, &mixed, &glass, &direct };

    assert(LastSolidPart(&(DrawList){ 4, parts }) == mixed.commands);
    assert(LastSolidPart(&(DrawList){ 1, parts }) == solid.commands);
    assert(!LastSolidPart(&(DrawList){ 2, parts + 2 }));
    assert(!LastSolidPart(&(DrawList){ 0, NULL }));
}

/* --- The scene --- */

typedef struct Point {
    float x, y, z;
    D3DCOLOR color;
} Point;

static void DrawFace(IDirect3DDevice9 *device, const float corners[4][3], D3DCOLOR color)
{
    Point points[4];
    int i;

    for (i = 0; i < 4; i++)
        points[i] = (Point){ corners[i][0], corners[i][1], corners[i][2], color };
    IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, points, sizeof points[0]);
}

static void DrawBox(IDirect3DDevice9 *device, float x, float y, float z, float w, float h, float d, int red, int green,
                    int blue)
{
    float l = x - w / 2, r = x + w / 2, t = y + h, n = z - d / 2, f = z + d / 2;
    const float front[4][3] = { { l, y, n }, { l, t, n }, { r, y, n }, { r, t, n } };
    const float top[4][3] = { { l, t, n }, { l, t, f }, { r, t, n }, { r, t, f } };
    const float left[4][3] = { { l, y, n }, { l, t, n }, { l, y, f }, { l, t, f } };
    const float right[4][3] = { { r, y, n }, { r, t, n }, { r, y, f }, { r, t, f } };

    DrawFace(device, front, D3DCOLOR_ARGB(77, red * 8 / 10, green * 8 / 10, blue * 8 / 10));
    DrawFace(device, top, D3DCOLOR_ARGB(77, red, green, blue));
    DrawFace(device, left, D3DCOLOR_ARGB(77, red * 7 / 10, green * 7 / 10, blue * 7 / 10));
    DrawFace(device, right, D3DCOLOR_ARGB(77, red * 7 / 10, green * 7 / 10, blue * 7 / 10));
}

static void DrawMinifig(IDirect3DDevice9 *device, float x, float z)
{
    DrawBox(device, x - 0.055f, 0, z, 0.1f, 0.2f, 0.1f, 60, 60, 160);
    DrawBox(device, x + 0.055f, 0, z, 0.1f, 0.2f, 0.1f, 60, 60, 160);
    DrawBox(device, x, 0.2f, z, 0.22f, 0.18f, 0.1f, 200, 60, 50);
    DrawBox(device, x - 0.15f, 0.2f, z - 0.03f, 0.06f, 0.16f, 0.08f, 200, 60, 50);
    DrawBox(device, x + 0.15f, 0.2f, z - 0.03f, 0.06f, 0.16f, 0.08f, 200, 60, 50);
    DrawBox(device, x, 0.4f, z, 0.13f, 0.12f, 0.13f, 240, 210, 60);
}

static void SetCamera(IDirect3DDevice9 *device)
{
    float y_scale = 1.0f / tanf(0.65625f / 2);
    float range = FAR_PLANE / (FAR_PLANE - NEAR_PLANE);
    float tilt = 0.32f;
    D3DMATRIX world = { .m = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
    D3DMATRIX view = { .m = { { 1, 0, 0, 0 },
                              { 0, cosf(tilt), -sinf(tilt), 0 },
                              { 0, sinf(tilt), cosf(tilt), 0 },
                              { 0, -0.25f, 4.5f, 1 } } };
    D3DMATRIX projection = { .m = { { y_scale * HEIGHT / WIDTH, 0, 0, 0 },
                                    { 0, y_scale, 0, 0 },
                                    { 0, 0, range, 1 },
                                    { 0, 0, -range * NEAR_PLANE, 0 } } };

    IDirect3DDevice9_SetTransform(device, D3DTS_WORLD, &world);
    IDirect3DDevice9_SetTransform(device, D3DTS_VIEW, &view);
    IDirect3DDevice9_SetTransform(device, D3DTS_PROJECTION, &projection);
    memcpy((void *)game_scene_projection, &projection, sizeof projection);
}

static void DrawScene(IDirect3DDevice9 *device)
{
    int i;

    IDirect3DDevice9_SetDepthStencilSurface(device, game_device.depth_surface);
    IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, SKY, 1.0f, 0);
    SetCamera(device);
    IDirect3DDevice9_SetFVF(device, D3DFVF_XYZ | D3DFVF_DIFFUSE);
    IDirect3DDevice9_SetRenderState(device, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
    DrawBox(device, 0, -0.1f, 10, 12, 0.1f, 24, 190, 190, 190);
    DrawBox(device, 0, 0, 1.6f, 3.4f, 0.9f, 0.6f, 170, 170, 180);
    DrawBox(device, -1.2f, 0, 0.6f, 0.5f, 0.35f, 0.5f, 90, 170, 90);
    DrawBox(device, 1.1f, 0, 0.5f, 0.8f, 0.12f, 0.8f, 200, 150, 90);
    for (i = 0; i < 4; i++)
        DrawBox(device, 0.85f + 0.17f * (float)i, 0.12f, 0.3f, 0.1f, 0.04f, 0.1f, 200, 150, 90);
    DrawMinifig(device, 0, 0);
    DrawMinifig(device, -0.6f, 0.9f);
    DrawBox(device, 3.5f, 0, 14, 1, 2, 1, 190, 120, 120);
}

/* --- Pixels --- */

static uint8_t *ReadPixels(IDirect3DDevice9 *device, IDirect3DSurface9 *target)
{
    uint8_t *pixels = malloc(WIDTH * HEIGHT * 4);
    IDirect3DSurface9 *copy;
    D3DLOCKED_RECT locked;
    int y;

    assert(pixels);
    assert(SUCCEEDED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, WIDTH, HEIGHT, D3DFMT_A8R8G8B8,
                                                                  D3DPOOL_SYSTEMMEM, &copy, NULL)));
    assert(SUCCEEDED(IDirect3DDevice9_GetRenderTargetData(device, target, copy)));
    assert(SUCCEEDED(IDirect3DSurface9_LockRect(copy, &locked, NULL, D3DLOCK_READONLY)));
    for (y = 0; y < HEIGHT; y++)
        SwapRedAndBlue((const uint8_t *)locked.pBits + y * locked.Pitch, pixels + y * WIDTH * 4, WIDTH);
    IDirect3DSurface9_UnlockRect(copy);
    IDirect3DSurface9_Release(copy);
    return pixels;
}

/* How bright the pixel is afterwards, 1 = unchanged. */
static double Light(const uint8_t *before, const uint8_t *after, int x, int y)
{
    size_t green = (size_t)(y * WIDTH + x) * 4 + 1;

    return (double)after[green] / before[green];
}

static void Project(float x, float y, float z, int *pixel_x, int *pixel_y)
{
    float tilt = 0.32f;
    float view_y = y * cosf(tilt) + z * sinf(tilt) - 0.25f;
    float view_z = -y * sinf(tilt) + z * cosf(tilt) + 4.5f;

    *pixel_x = (int)((x * game_scene_projection[0] / view_z * 0.5f + 0.5f) * WIDTH);
    *pixel_y = (int)((0.5f - view_y * game_scene_projection[5] / view_z * 0.5f) * HEIGHT);
}

static double LightAt(const uint8_t *before, const uint8_t *after, float x, float y, float z)
{
    int pixel_x, pixel_y;

    Project(x, y, z, &pixel_x, &pixel_y);
    return Light(before, after, pixel_x, pixel_y);
}

static void SavePicture(const char *prefix, const char *name, const uint8_t *pixels)
{
    char path[MAX_PATH];

    if (!prefix)
        return;
    snprintf(path, sizeof path, "%s%s", prefix, name);
    WriteTga(path, WIDTH, HEIGHT, pixels);
}

static void CheckPicture(const uint8_t *before, const uint8_t *after)
{
    int i;

    for (i = 0; i < WIDTH * HEIGHT; i++) {
        assert(after[i * 4 + 3] == before[i * 4 + 3]); /* glow */
        assert(after[i * 4 + 1] <= before[i * 4 + 1]);
    }
    printf("light: sky %.2f, open floor %.2f, far floor %.2f, floor at the wall %.2f, by the green box %.2f, box top %.2f\n",
           Light(before, after, WIDTH / 2, 5), LightAt(before, after, 0.5f, 0, -0.6f), LightAt(before, after, 2.8f, 0, 9),
           LightAt(before, after, 0.2f, 0, 1.27f), LightAt(before, after, -0.92f, 0, 0.5f),
           LightAt(before, after, -1.2f, 0.35f, 0.6f));
    assert(Light(before, after, WIDTH / 2, 5) == 1.0);
    assert(LightAt(before, after, 0.5f, 0, -0.6f) > 0.97);
    assert(LightAt(before, after, 2.8f, 0, 9) > 0.97);
    assert(LightAt(before, after, -1.2f, 0.35f, 0.6f) > 0.97);
    assert(LightAt(before, after, 0.2f, 0, 1.27f) < 0.85);
    assert(LightAt(before, after, -0.92f, 0, 0.5f) < 0.93);
}

/* --- The device --- */

static D3DPRESENT_PARAMETERS g_parameters = {
    .BackBufferWidth = WIDTH,
    .BackBufferHeight = HEIGHT,
    .BackBufferFormat = D3DFMT_A8R8G8B8,
    .BackBufferCount = 1,
    .SwapEffect = D3DSWAPEFFECT_DISCARD,
    .Windowed = TRUE,
    .EnableAutoDepthStencil = TRUE,
    .AutoDepthStencilFormat = D3DFMT_D24S8,
    .PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE,
};

static IDirect3DDevice9 *CreateDevice(void)
{
    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    HWND window = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    IDirect3DDevice9 *device = NULL;

    assert(d3d && window);
    if (FAILED(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_PUREDEVICE, /* as the game does */ &g_parameters, &device)))
        return NULL;
    return device;
}

static void DrawFrame(IDirect3DDevice9 *device, int with_occlusion)
{
    assert(SUCCEEDED(IDirect3DDevice9_BeginScene(device)));
    DrawScene(device);
    if (with_occlusion)
        DrawAmbientOcclusion();
    assert(SUCCEEDED(IDirect3DDevice9_EndScene(device)));
}

static void CheckStateRestored(IDirect3DDevice9 *device, IDirect3DSurface9 *target)
{
    IDirect3DSurface9 *surface;
    IDirect3DBaseTexture9 *texture;
    IDirect3DPixelShader9 *shader;
    D3DVIEWPORT9 viewport;
    DWORD value;

    IDirect3DDevice9_GetRenderTarget(device, 0, &surface);
    assert(surface == target);
    IDirect3DSurface9_Release(surface);
    IDirect3DDevice9_GetDepthStencilSurface(device, &surface);
    assert(surface == game_device.depth_surface);
    IDirect3DSurface9_Release(surface);
    IDirect3DDevice9_GetTexture(device, 0, &texture);
    assert(!texture);
    IDirect3DDevice9_GetPixelShader(device, &shader);
    assert(!shader);
    IDirect3DDevice9_GetViewport(device, &viewport);
    assert(viewport.Width == WIDTH && viewport.Height == HEIGHT);
    IDirect3DDevice9_GetRenderState(device, D3DRS_ZENABLE, &value);
    assert(value == D3DZB_TRUE);
    IDirect3DDevice9_GetRenderState(device, D3DRS_ALPHABLENDENABLE, &value);
    assert(!value);
    IDirect3DDevice9_GetRenderState(device, D3DRS_COLORWRITEENABLE, &value);
    assert(value == 0xF);
}

static void TestDrawing(IDirect3DDevice9 *device, const char *prefix)
{
    IDirect3DSurface9 *target;
    D3DSURFACE_DESC size;
    uint8_t *before;
    uint8_t *after;

    IDirect3DDevice9_GetRenderTarget(device, 0, &target);
    IDirect3DDevice9_GetDepthStencilSurface(device, &game_device.depth_surface);
    DrawFrame(device, 1); /* only replaces the depth buffer */
    IDirect3DSurface9_GetDesc(game_device.depth_surface, &size);
    assert(size.Format == FORMAT_INTZ && size.Width == WIDTH && size.Height == HEIGHT);
    before = ReadPixels(device, target);
    DrawFrame(device, 1);
    assert(!g_failed);
    CheckStateRestored(device, target);
    after = ReadPixels(device, target);
    SavePicture(prefix, "before.tga", before);
    SavePicture(prefix, "after.tga", after);
    CheckPicture(before, after);
    IDirect3DSurface9_Release(target);
    free(before);
    free(after);
}

/* Nothing of ours may be left, or the reset fails and the game with it. */
static void TestReset(IDirect3DDevice9 *device)
{
    ReleaseObjects();
    IDirect3DSurface9_Release(game_device.depth_surface);
    game_device.depth_surface = NULL;
    assert(SUCCEEDED(IDirect3DDevice9_Reset(device, &g_parameters)));
}

static void MeasureCost(IDirect3DDevice9 *device)
{
    IDirect3DQuery9 *done;
    double seconds[2];
    int with_occlusion;
    int i;

    assert(SUCCEEDED(IDirect3DDevice9_CreateQuery(device, D3DQUERYTYPE_EVENT, &done)));
    for (with_occlusion = 0; with_occlusion < 2; with_occlusion++) {
        double started = SecondsNow();

        for (i = 0; i < 300; i++)
            DrawFrame(device, with_occlusion);
        IDirect3DQuery9_Issue(done, D3DISSUE_END);
        while (IDirect3DQuery9_GetData(done, NULL, 0, D3DGETDATA_FLUSH) == S_FALSE)
            Sleep(0);
        seconds[with_occlusion] = SecondsNow() - started;
    }
    IDirect3DQuery9_Release(done);
    printf("cost at %dx%d: %.2f ms a frame\n", WIDTH, HEIGHT, (seconds[1] - seconds[0]) * 1000 / 300);
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : NULL;
    IDirect3DDevice9 *device;

    ReserveGameMemory((uintptr_t)&game_device);
    ReserveGameMemory((uintptr_t)game_scene_projection);
    TestLastSolidPart();
    device = CreateDevice();
    if (!device) {
        puts("ambient occlusion: no Direct3D device, drawing not tested");
        return 0;
    }
    game_device.device = device;
    game_device.viewport = (D3DVIEWPORT9){ .Width = WIDTH, .Height = HEIGHT, .MaxZ = 1.0f };
    TestDrawing(device, prefix);
    TestReset(device);
    TestDrawing(device, NULL);
    MeasureCost(device);
    puts("ambient occlusion tests passed");
    return 0;
}
