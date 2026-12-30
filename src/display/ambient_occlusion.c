/* SPDX-License-Identifier: GPL-3.0-only */
#include "display/display.h"

#include "game/device.h"
#include "settings.h"
#include "shaders/shaders.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Shaders ===== */

/* Clip space covers the target; Direct3D 9 pixel centres are half a pixel off its texel centres. */
static const char k_vertex_shader[] =
    "float4 half_pixel : register(c0);\n"
    "void main(float3 position : POSITION, float2 uv : TEXCOORD0, out float4 clip : POSITION, out float2 at : TEXCOORD0)\n"
    "{\n"
    "    clip = float4(position.xy + half_pixel.xy, 0, 1);\n"
    "    at = uv;\n"
    "}\n";

/* What both pixel shaders share. lens: view units per clip unit at depth 1 (xy), then depth = z + w / view depth. */
#define PIXEL_SHADER_HEAD \
    "float4 lens : register(c0);\n" \
    "float4 screen : register(c1);\n" /* the scene's size, 1 / size */ \
    "sampler depth_map : register(s0);\n" \
    "float ViewDepth(float2 uv) { return lens.w / (tex2Dlod(depth_map, float4(uv, 0, 0)).r - lens.z); }\n"

/* Occlusion (r) and view depth (g) at half resolution. Distances are world units; a minifig is about 0.5 tall. */
static const char k_occlusion_shader[] = PIXEL_SHADER_HEAD
    "static const int SAMPLES = 12;\n"
    "static const float RADIUS = 0.3;\n"
    "static const float LARGEST_RADIUS = 0.12;\n" /* of the screen's height */
    "static const float BIAS = 0.12;\n"           /* hides the facets of round bricks */
    "static const float STRENGTH = 2.2;\n"
    "static const float FADE_START = 25;\n"       /* fog takes over in the distance */
    "static const float FADE_END = 45;\n"
    "float3 Position(float2 uv)\n"
    "{\n"
    "    uv = (floor(uv * screen.xy + 0.25) + 0.5) * screen.zw;\n"
    "    float depth = ViewDepth(uv);\n"
    "    return float3((uv * float2(2, -2) + float2(-1, 1)) * lens.xy * depth, depth);\n"
    "}\n"
    "float3 Shorter(float3 a, float3 b) { return abs(a.z) < abs(b.z) ? a : b; }\n"
    "float4 main(float2 uv : TEXCOORD0, float2 pixel : VPOS) : COLOR\n"
    "{\n"
    "    float3 here = Position(uv);\n"
    "    float2 right = float2(screen.z, 0);\n"
    "    float2 down = float2(0, screen.w);\n"
    "    float3 across = Shorter(Position(uv + right) - here, here - Position(uv - right));\n"
    "    float3 along = Shorter(Position(uv + down) - here, here - Position(uv - down));\n"
    "    float3 normal = normalize(cross(across, along));\n"
    "    float2 reach = RADIUS * 0.5 / (lens.xy * here.z);\n"
    "    float2 cell = fmod(floor(pixel), 4);\n"
    "    float turn = (cell.x + cell.y * 4) * (6.2831853 / 16);\n"
    "    float blocked = 0;\n"
    "    normal *= dot(normal, here) > 0 ? -1 : 1;\n"
    "    reach *= min(1, LARGEST_RADIUS / reach.y);\n"
    "    for (int i = 0; i < SAMPLES; i++) {\n"
    "        float angle = i * 2.3999632 + turn;\n"
    "        float2 offset = float2(cos(angle), sin(angle)) * ((i + 0.5) / SAMPLES);\n"
    "        float3 to = Position(uv + offset * reach) - here;\n"
    "        float squared = dot(to, to) + 1e-6;\n"
    "        blocked += saturate(1 - squared / (RADIUS * RADIUS)) * saturate(dot(to, normal) / sqrt(squared) - BIAS);\n"
    "    }\n"
    "    float light = saturate(1 - STRENGTH * blocked / SAMPLES);\n"
    "    light = lerp(light, 1, saturate((here.z - FADE_START) / (FADE_END - FADE_START)));\n"
    "    return float4(light, here.z, 0, 1);\n"
    "}\n";

/* Averages the 4x4 pixels of the pattern above, without crossing edges. The scene is multiplied with the result. */
static const char k_blend_shader[] = PIXEL_SHADER_HEAD
    "sampler occlusion_map : register(s1);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR\n"
    "{\n"
    "    float2 size = floor(screen.xy * 0.5);\n"
    "    float2 corner = floor(uv * size - 0.5) - 0.5;\n"
    "    float depth = ViewDepth(uv);\n"
    "    float2 sum = 0;\n"
    "    for (int y = 0; y < 4; y++) {\n"
    "        for (int x = 0; x < 4; x++) {\n"
    "            float2 near = tex2Dlod(occlusion_map, float4((corner + float2(x, y)) / size, 0, 0)).rg;\n"
    "            float weight = max(1e-4, 1 - abs(near.g - depth) / (depth * 0.03));\n"
    "            sum += float2(near.r, 1) * weight;\n"
    "        }\n"
    "    }\n"
    "    return float4((sum.x / sum.y).xxx, 1);\n"
    "}\n";

/* ===== Device objects ===== */

/* A depth buffer that shaders can read. Every Direct3D 10 class GPU has it, and so does DXVK. */
#define FORMAT_INTZ ((D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z'))

static IDirect3DVertexShader9 *g_vertex_shader;
static IDirect3DPixelShader9 *g_occlusion_shader;
static IDirect3DPixelShader9 *g_blend_shader;

/* These two do not survive a device reset. */
static IDirect3DTexture9 *g_occlusion_map;
static IDirect3DStateBlock9 *g_saved_state;

static int g_failed; /* until the next device reset */

static void Fail(const char *what)
{
    Log("ambient occlusion: %s, not drawn\n", what);
    g_failed = 1;
}

static ID3DXBuffer *Compile(const char *source, const char *profile)
{
    ID3DXBuffer *shader = NULL;
    ID3DXBuffer *errors = NULL;

    if (FAILED(CompileShader(source, strlen(source), NULL, NULL, "main", profile, 0, &shader, &errors, NULL)))
        Log("ambient occlusion: %s\n", errors ? (const char *)ID3DXBuffer_GetBufferPointer(errors) : "no compiler");
    if (errors)
        ID3DXBuffer_Release(errors);
    return shader;
}

static IDirect3DPixelShader9 *CreatePixelShader9(IDirect3DDevice9 *device, const char *source)
{
    ID3DXBuffer *code = Compile(source, "ps_3_0");
    IDirect3DPixelShader9 *shader = NULL;

    if (!code)
        return NULL;
    IDirect3DDevice9_CreatePixelShader(device, ID3DXBuffer_GetBufferPointer(code), &shader);
    ID3DXBuffer_Release(code);
    return shader;
}

static IDirect3DVertexShader9 *CreateVertexShader9(IDirect3DDevice9 *device)
{
    ID3DXBuffer *code = Compile(k_vertex_shader, "vs_3_0");
    IDirect3DVertexShader9 *shader = NULL;

    if (!code)
        return NULL;
    IDirect3DDevice9_CreateVertexShader(device, ID3DXBuffer_GetBufferPointer(code), &shader);
    ID3DXBuffer_Release(code);
    return shader;
}

static int CreateObjects(IDirect3DDevice9 *device, int width, int height)
{
    if (!g_vertex_shader)
        g_vertex_shader = CreateVertexShader9(device);
    if (!g_occlusion_shader)
        g_occlusion_shader = CreatePixelShader9(device, k_occlusion_shader);
    if (!g_blend_shader)
        g_blend_shader = CreatePixelShader9(device, k_blend_shader);
    if (!g_occlusion_map)
        IDirect3DDevice9_CreateTexture(device, width / 2, height / 2, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F,
                                       D3DPOOL_DEFAULT, &g_occlusion_map, NULL);
    if (!g_saved_state)
        IDirect3DDevice9_CreateStateBlock(device, D3DSBT_ALL, &g_saved_state);
    if (g_vertex_shader && g_occlusion_shader && g_blend_shader && g_occlusion_map && g_saved_state)
        return 1;
    Fail("shaders or targets not created");
    return 0;
}

/* The game binds this surface for every view and releases it before a device reset. */
static void ReplaceDepthSurface(IDirect3DDevice9 *device, const D3DSURFACE_DESC *stock)
{
    IDirect3DTexture9 *texture = NULL;
    IDirect3DSurface9 *surface = NULL;

    if (stock->MultiSampleType != D3DMULTISAMPLE_NONE) {
        Fail("FSAA is on");
        return;
    }
    if (FAILED(IDirect3DDevice9_CreateTexture(device, stock->Width, stock->Height, 1, D3DUSAGE_DEPTHSTENCIL,
                                              FORMAT_INTZ, D3DPOOL_DEFAULT, &texture, NULL))) {
        Fail("no readable depth buffer");
        return;
    }
    if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(texture, 0, &surface))) {
        IDirect3DSurface9_Release(game_device.depth_surface);
        game_device.depth_surface = surface;
        Log("ambient occlusion: %ux%u depth buffer\n", stock->Width, stock->Height);
    }
    IDirect3DTexture9_Release(texture); /* the surface keeps it */
}

/* The scene's depth, or NULL. The first call replaces the depth buffer, which the game binds from the next view on. */
static IDirect3DTexture9 *SceneDepth(IDirect3DDevice9 *device, D3DSURFACE_DESC *size)
{
    IDirect3DSurface9 *bound = NULL;
    IDirect3DTexture9 *texture = NULL;

    if (!game_device.depth_surface || FAILED(IDirect3DSurface9_GetDesc(game_device.depth_surface, size)))
        return NULL;
    if (size->Format != FORMAT_INTZ) {
        ReplaceDepthSurface(device, size);
        return NULL;
    }
    if (FAILED(IDirect3DDevice9_GetDepthStencilSurface(device, &bound)))
        return NULL;
    if (bound == game_device.depth_surface)
        IDirect3DSurface9_GetContainer(bound, &IID_IDirect3DTexture9, (void **)&texture);
    IDirect3DSurface9_Release(bound);
    return texture;
}

static void ReleaseObjects(void)
{
    if (g_occlusion_map)
        IDirect3DTexture9_Release(g_occlusion_map);
    if (g_saved_state)
        IDirect3DStateBlock9_Release(g_saved_state);
    g_occlusion_map = NULL;
    g_saved_state = NULL;
    g_failed = 0;
}

/* ===== Drawing ===== */

#define TARGETS 4

typedef struct Vertex {
    float x, y, z;
    float u, v;
} Vertex;

static const Vertex k_screen_quad[] = {
    { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f },
    { 1.0f, 1.0f, 0.0f, 1.0f, 0.0f },
    { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
    { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f },
};

static const DWORD k_render_states[][2] = {
    { D3DRS_ZENABLE, D3DZB_FALSE },
    { D3DRS_FILLMODE, D3DFILL_SOLID },
    { D3DRS_CULLMODE, D3DCULL_NONE },
    { D3DRS_ALPHATESTENABLE, FALSE },
    { D3DRS_STENCILENABLE, FALSE },
    { D3DRS_SCISSORTESTENABLE, FALSE },
    { D3DRS_FOGENABLE, FALSE },
    { D3DRS_CLIPPLANEENABLE, 0 },
    { D3DRS_SRGBWRITEENABLE, FALSE },
    { D3DRS_SEPARATEALPHABLENDENABLE, FALSE },
    { D3DRS_BLENDOP, D3DBLENDOP_ADD },
    { D3DRS_SRCBLEND, D3DBLEND_ZERO },
    { D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR },
    /* the scene's alpha holds its glow */
    { D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE },
};

static const DWORD k_sampler_states[][2] = {
    { D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP }, { D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP },
    { D3DSAMP_MAGFILTER, D3DTEXF_POINT },    { D3DSAMP_MINFILTER, D3DTEXF_POINT },
    { D3DSAMP_MIPFILTER, D3DTEXF_NONE },     { D3DSAMP_SRGBTEXTURE, FALSE },
};

static void SetStates(IDirect3DDevice9 *device)
{
    DWORD sampler;
    int i;

    for (i = 0; i < COUNT(k_render_states); i++)
        IDirect3DDevice9_SetRenderState(device, k_render_states[i][0], k_render_states[i][1]);
    for (sampler = 0; sampler < 2; sampler++)
        for (i = 0; i < COUNT(k_sampler_states); i++)
            IDirect3DDevice9_SetSamplerState(device, sampler, k_sampler_states[i][0], k_sampler_states[i][1]);
    IDirect3DDevice9_SetFVF(device, D3DFVF_XYZ | D3DFVF_TEX1);
    IDirect3DDevice9_SetStreamSourceFreq(device, 0, 1);
    IDirect3DDevice9_SetVertexShader(device, g_vertex_shader);
}

static void DrawPass(IDirect3DDevice9 *device, IDirect3DSurface9 *target, int width, int height,
                     IDirect3DPixelShader9 *shader, BOOL blend)
{
    float half_pixel[4] = { -1.0f / width, 1.0f / height };

    IDirect3DDevice9_SetRenderTarget(device, 0, target); /* the viewport becomes the whole target */
    IDirect3DDevice9_SetVertexShaderConstantF(device, 0, half_pixel, 1);
    IDirect3DDevice9_SetPixelShader(device, shader);
    IDirect3DDevice9_SetRenderState(device, D3DRS_ALPHABLENDENABLE, blend);
    IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, k_screen_quad, sizeof k_screen_quad[0]);
}

static void DrawPasses(IDirect3DDevice9 *device, IDirect3DSurface9 *scene, IDirect3DTexture9 *depth, int width,
                       int height)
{
    const float *projection = game_scene_projection;
    float constants[2][4] = {
        { 1.0f / projection[0], 1.0f / projection[5], projection[10], projection[14] },
        { (float)width, (float)height, 1.0f / width, 1.0f / height },
    };
    IDirect3DSurface9 *occlusion;

    if (FAILED(IDirect3DTexture9_GetSurfaceLevel(g_occlusion_map, 0, &occlusion)))
        return;
    SetStates(device);
    IDirect3DDevice9_SetPixelShaderConstantF(device, 0, constants[0], 2);
    IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)depth);
    IDirect3DDevice9_SetTexture(device, 1, NULL);
    DrawPass(device, occlusion, width / 2, height / 2, g_occlusion_shader, FALSE);
    IDirect3DDevice9_SetRenderTarget(device, 0, scene);
    IDirect3DDevice9_SetTexture(device, 1, (IDirect3DBaseTexture9 *)g_occlusion_map);
    DrawPass(device, scene, width, height, g_blend_shader, TRUE);
    IDirect3DSurface9_Release(occlusion);
}

/* The game caches what it has set, so everything is put back behind its back. */
static void DrawWithStateSaved(IDirect3DDevice9 *device, IDirect3DTexture9 *depth, int width, int height)
{
    IDirect3DSurface9 *targets[TARGETS] = { NULL };
    DWORD i;

    if (FAILED(IDirect3DStateBlock9_Capture(g_saved_state))) {
        Fail("device state not saved");
        return;
    }
    for (i = 0; i < TARGETS; i++)
        if (FAILED(IDirect3DDevice9_GetRenderTarget(device, i, &targets[i])))
            targets[i] = NULL;
    for (i = 1; i < TARGETS; i++)
        if (targets[i])
            IDirect3DDevice9_SetRenderTarget(device, i, NULL);
    IDirect3DDevice9_SetDepthStencilSurface(device, NULL);
    if (targets[0])
        DrawPasses(device, targets[0], depth, width, height);
    for (i = 0; i < TARGETS; i++) {
        if (!targets[i])
            continue;
        IDirect3DDevice9_SetRenderTarget(device, i, targets[i]);
        IDirect3DSurface9_Release(targets[i]);
    }
    IDirect3DStateBlock9_Apply(g_saved_state); /* unbinds the depth texture and restores the viewport */
    IDirect3DDevice9_SetDepthStencilSurface(device, game_device.depth_surface);
}

/* A perspective camera on the whole target; menus and split pictures are something else. */
static int IsSceneCamera(const D3DSURFACE_DESC *size)
{
    const float *projection = game_scene_projection;
    const D3DVIEWPORT9 *viewport = &game_device.viewport; /* GetViewport fails on the game's pure device */

    if (projection[0] <= 0.0f || projection[5] <= 0.0f || projection[11] != 1.0f || projection[14] >= 0.0f)
        return 0;
    return viewport->X == 0 && viewport->Y == 0 && viewport->Width >= size->Width && viewport->Height >= size->Height;
}

static void DrawAmbientOcclusion(void)
{
    IDirect3DDevice9 *device = game_device.device;
    IDirect3DTexture9 *depth;
    D3DSURFACE_DESC size;

    if (g_failed)
        return;
    depth = SceneDepth(device, &size);
    if (!depth)
        return;
    if (IsSceneCamera(&size) && CreateObjects(device, (int)size.Width, (int)size.Height))
        DrawWithStateSaved(device, depth, (int)size.Width, (int)size.Height);
    IDirect3DTexture9_Release(depth);
}

/* ===== When to draw ===== */

/* A view's draw lists are filled first and drawn at the end of the frame. A view is a list of parts in drawing order,
 * each with the materials of one sort key. */

typedef struct Material {
    uint8_t unknown_0[64];
    uint32_t flags;
} Material;
CHECK_FIELD(Material, flags, 64);

#define BLEND_MODE(material) ((material)->flags & 0xF)
enum { BLEND_NONE = 0, BLEND_ALPHA_TEST = 10 };

typedef struct Scene {
    uint8_t unknown_0[80];
    Material **materials;
} Scene;
CHECK_FIELD(Scene, materials, 80);

typedef struct Part {
    uint32_t sort_key;
    const void *commands;
    uint8_t unknown_8[20];
    const Scene *scene;
    uint16_t material_count;
    uint16_t first_material;
} Part;
CHECK_FIELD(Part, commands, 4);
CHECK_FIELD(Part, scene, 28);
CHECK_FIELD(Part, material_count, 32);
CHECK_FIELD(Part, first_material, 34);

typedef struct DrawList {
    int part_count;
    Part **parts;
} DrawList;

typedef struct View {
    int draw_list; /* -1 = empty */
    uint8_t unknown_4[532];
} View;
CHECK_SIZE(View, 536);

#define game_draw_lists ARRAY_AT(const DrawList *const, 0x00973F34)
#define game_views      ARRAY_AT(const View, 0x009640F0)

#define ADDR_END_VIEW      0x005F3950 /* returns the number of views */
#define ADDR_END_MAIN_VIEW 0x00492A8A /* the call for the world; the HUD and the menus are later views */
#define ADDR_DRAW_VIEW      0x005F02E0
#define ADDR_DRAW_VIEW_CALL 0x0060B3C8
#define ADDR_DRAW_PART      0x006033D0
#define ADDR_DRAW_PART_CALL 0x005F037D
#define ADDR_RELEASE_TARGETS      0x006E2170
#define ADDR_RELEASE_TARGETS_CALL 0x006DF14F /* before every device reset */

static int g_world_list = -1;
static const void *g_last_solid; /* commands of the part to draw the occlusion after */

static int IsSolid(const Part *part)
{
    int i;

    if (!part->scene || !part->scene->materials)
        return 0;
    for (i = 0; i < part->material_count; i++) {
        const Material *material = part->scene->materials[part->first_material + i];

        if (material && (BLEND_MODE(material) == BLEND_NONE || BLEND_MODE(material) == BLEND_ALPHA_TEST))
            return 1;
    }
    return 0;
}

/* Glass, glows and particles come after the solid parts and must not be darkened by what is behind them. */
static const void *LastSolidPart(const DrawList *list)
{
    int i;

    for (i = list->part_count - 1; i >= 0; i--)
        if (IsSolid(list->parts[i]))
            return list->parts[i]->commands;
    return NULL;
}

static int __cdecl EndMainView(void)
{
    int count = CDECL_FN(int, ADDR_END_VIEW, void)();

    g_world_list = game_views[count - 1].draw_list;
    return count;
}

static void __cdecl DrawView(int list)
{
    g_last_solid = NULL;
    if (g_settings.ambient_occlusion && list == g_world_list)
        g_last_solid = LastSolidPart(game_draw_lists[list]);
    if (list == g_world_list)
        g_world_list = -1; /* list numbers start over every frame */
    CDECL_FN(void, ADDR_DRAW_VIEW, int)(list);
}

static int __cdecl DrawPart(const void *commands)
{
    int result = CDECL_FN(int, ADDR_DRAW_PART, const void *)(commands);

    if (g_last_solid && commands == g_last_solid) {
        g_last_solid = NULL;
        DrawAmbientOcclusion();
    }
    return result;
}

static void THISCALL ReleaseTargets(GraphicsDevice *device)
{
    ReleaseObjects();
    THISCALL_FN(void, ADDR_RELEASE_TARGETS, GraphicsDevice *)(device);
}

int AmbientOcclusionReady(void)
{
    return IsCallTo(ADDR_END_MAIN_VIEW, ADDR_END_VIEW) && IsCallTo(ADDR_DRAW_VIEW_CALL, ADDR_DRAW_VIEW) &&
           IsCallTo(ADDR_DRAW_PART_CALL, ADDR_DRAW_PART) && IsCallTo(ADDR_RELEASE_TARGETS_CALL, ADDR_RELEASE_TARGETS);
}

void AmbientOcclusionInstall(void)
{
    PatchGroup group = { .name = "ambient occlusion" };

    PatchCall(&group, ADDR_END_MAIN_VIEW, EndMainView);
    PatchCall(&group, ADDR_DRAW_VIEW_CALL, DrawView);
    PatchCall(&group, ADDR_DRAW_PART_CALL, DrawPart);
    PatchCall(&group, ADDR_RELEASE_TARGETS_CALL, ReleaseTargets);
    FinishPatches(&group);
}
