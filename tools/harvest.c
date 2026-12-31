/* SPDX-License-Identifier: GPL-3.0-only */
/* Offline generator of the shader cache: builds SagaHarvest.asi, which is never part of SagaTweaks.asi. */
#include "game/area.h"
#include "mods/mods.h"
#include "settings.h"
#include "shaders/shaders.h"
#include "support/log.h"
#include "support/patch.h"

#define ARENA_SIZE (192u * 1024u * 1024u)
#define DECRYPTION_TRIES 120000
#define FRAMES_BEFORE_HARVEST 120

typedef struct Material {
    uint8_t unknown_0[0xB4];
    uint8_t shader_record[1];
} Material;
CHECK_FIELD(Material, shader_record, 0xB4);

typedef struct Scene {
    uint8_t unknown_0[12];
    Material **materials;
    int material_count;
} Scene;
CHECK_FIELD(Scene, materials, 12);
CHECK_FIELD(Scene, material_count, 16);

/* What the renderer asks for beside the material. */
typedef struct ShaderRequest {
    void *record;
    uint32_t unknown_4[2];
    uint32_t shadow;
    uint32_t normal;
    uint32_t motion;
    uint32_t depth;
    uint32_t targets;
} ShaderRequest;
CHECK_FIELD(ShaderRequest, shadow, 12);
CHECK_SIZE(ShaderRequest, 32);

typedef struct ShaderManager ShaderManager;
typedef struct GameShader {
    uint8_t unknown_0[1240];
} GameShader;

#define game_shader_manager AT(ShaderManager *, 0x0297CC6C)

static Scene *GameLoadScene(uint32_t *arena, uint32_t arena_end, const char *path)
{
    return CDECL_FN(Scene *, 0x005EF7F0, uint32_t *, uint32_t, const char *)(arena, arena_end, path);
}

static void GameFreeScene(Scene *scene)
{
    CDECL_FN(void, 0x005EF880, Scene *)(scene);
}

static void GameNormalizeRecord(void *record, void *state)
{
    THISCALL_FN(float *, 0x00745410, ShaderManager *, void *, void *)(game_shader_manager, record, state);
}

static int GameBuildShader(ShaderRequest *request, GameShader *shader)
{
    return THISCALL_FN(char, 0x00745760, ShaderManager *, ShaderRequest *, char, GameShader *, int)(
        game_shader_manager, request, (char)request->shadow, shader, 0);
}

static void GameFreeShader(GameShader *shader)
{
    CDECL_FN(void, 0x00744010, GameShader *)(shader);
}

/* Every combination the renderer uses. */
static const ShaderRequest k_requests[] = {
    { .targets = 1 },
    { .depth = 1, .targets = 3 },
    { .depth = 1, .targets = 2 },
    { .normal = 1, .depth = 1, .targets = 3 },
    { .motion = 1, .depth = 1, .targets = 3 },
    { .shadow = 1, .depth = 1, .targets = 1 },
};

/* The Settings of the mod: only the shader options count here. */
Settings g_settings = { .fast_shader_compile = 1, .shader_cache = 1 };

typedef struct Totals {
    unsigned scenes;
    unsigned failed_scenes;
    unsigned materials;
    unsigned builds;
    unsigned failed_builds;
} Totals;

static Totals g_totals;
static void *g_arena;
static char g_manifest_path[MAX_PATH];

static void Fail(const char *reason)
{
    Log("harvest: %s\n", reason);
    ExitProcess(1);
}

/* These build, but freeing them expects resources that only the running game has registered. */
static int CannotBeFreed(const char *path)
{
    return !_stricmp(path, "CHARS\\DROIDTRIFIGHTER\\DROIDTRIFIGHTER_PC.GSC") ||
           !_stricmp(path, "CHARS\\VULTUREDROID\\VULTUREDROID_PC.GSC") ||
           !_stricmp(path, "LEVELS\\BONUS_GUNSHIP\\BONUS_GUNSHIP_B_PC.GSC");
}

static void BuildShader(Material *material, const ShaderRequest *settings, GameShader *shader)
{
    uint8_t state[68] = { 0 };
    ShaderRequest request = *settings;

    request.record = material->shader_record;
    GameNormalizeRecord(request.record, state);
    if (GameBuildShader(&request, shader)) {
        GameFreeShader(shader);
        g_totals.builds++;
    } else {
        g_totals.failed_builds++;
    }
    memset(shader, 0, sizeof *shader);
}

static void BuildShaders(const Scene *scene, GameShader *shader)
{
    int material;
    int request;

    for (material = 0; material < scene->material_count; material++) {
        if (!scene->materials[material])
            continue;
        g_totals.materials++;
        for (request = 0; request < COUNT(k_requests); request++)
            BuildShader(scene->materials[material], &k_requests[request], shader);
    }
}

/* The old arena stays: the game may still point into it. */
static void ReplaceArena(void)
{
    g_arena = malloc(ARENA_SIZE);
    if (!g_arena)
        Fail("replacement arena allocation FAILED");
    Log("harvest: scene arena retired\n");
}

static int HarvestScene(const char *path)
{
    uint32_t arena = (uint32_t)(uintptr_t)g_arena;
    Scene *scene = GameLoadScene(&arena, arena + ARENA_SIZE, path);
    GameShader *shader;

    if (!scene)
        return 0;
    shader = game_shader_manager ? calloc(1, sizeof *shader) : NULL;
    if (!shader) {
        GameFreeScene(scene);
        return 0;
    }
    BuildShaders(scene, shader);
    free(shader);
    if (CannotBeFreed(path))
        ReplaceArena();
    else
        GameFreeScene(scene);
    return 1;
}

static void LogTotals(const char *label)
{
    Log("harvest: %s%u scenes, %u materials, %u successful builds, %u failed scenes, %u failed builds\n", label,
        g_totals.scenes, g_totals.materials, g_totals.builds, g_totals.failed_scenes, g_totals.failed_builds);
}

static void HarvestLine(const char *path)
{
    g_totals.scenes++;
    Log("harvest: scene %u begin: %s\n", g_totals.scenes, path);
    if (HarvestScene(path)) {
        Log("harvest: scene %u end: %s\n", g_totals.scenes, path);
    } else {
        g_totals.failed_scenes++;
        Log("harvest: scene load FAILED: %s\n", path);
    }
    if (g_totals.scenes % 10 == 0)
        LogTotals("");
}

static void HarvestAll(void)
{
    FILE *manifest = fopen(g_manifest_path, "r");
    char path[256];

    if (!manifest)
        Fail("shader_assets.txt not found");
    g_arena = malloc(ARENA_SIZE);
    if (!g_arena)
        Fail("arena allocation FAILED");
    Log("harvest: begin\n");
    while (fgets(path, sizeof path, manifest)) {
        path[strcspn(path, "\r\n")] = 0;
        if (path[0])
            HarvestLine(path);
    }
    fclose(manifest);
    LogTotals("complete: ");
    ExitProcess(g_totals.failed_scenes || g_totals.failed_builds);
}

static void __cdecl FrameHook(Area *area, int *out)
{
    static int frames;

    if (++frames == FRAMES_BEFORE_HARVEST)
        HarvestAll();
    GameFrame(area, out);
}

static int IsReady(void)
{
    return GetModuleHandleA("d3dx9_35.dll") && game_shader_manager && FeatureReady(&k_shader_compiler_feature) &&
           FeatureReady(&k_overrides_feature) && IsCallTo(ADDR_FRAME_CALL, ADDR_FRAME);
}

static DWORD WINAPI PatchGame(LPVOID unused)
{
    PatchGroup group = { .name = "harvest: frame hook" };
    int tries;

    (void)unused;
    for (tries = 0; !IsReady(); tries++) {
        if (tries == DECRYPTION_TRIES) {
            Log("harvest: expected game code or shader manager not found\n");
            return 0;
        }
        Sleep(1);
    }
    InstallFeature(&k_overrides_feature);
    InstallFeature(&k_shader_compiler_feature);
    PreloadShaders();
    PatchCall(&group, ADDR_FRAME_CALL, FrameHook);
    FinishPatches(&group);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    char path[MAX_PATH];
    char *slash = NULL;

    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(module);
    if (GetModuleFileNameA(NULL, path, sizeof path))
        slash = strrchr(path, '\\');
    if (!slash)
        return TRUE;
    strcpy(slash + 1, "shader_assets.txt");
    strcpy(g_manifest_path, path);
    strcpy(slash + 1, "SagaHarvest.log");
    OpenLog(path);
    Log("SagaHarvest " SAGA_VERSION "\n");
    CloseHandle(CreateThread(NULL, 0, PatchGame, NULL, 0, NULL));
    return TRUE;
}
