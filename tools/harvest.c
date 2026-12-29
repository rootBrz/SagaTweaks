/* SPDX-License-Identifier: GPL-3.0-only */
/* Explicit offline cache generator. This file is linked into SagaHarvest.asi, never SagaTweaks.asi. */
#include "all.h"

#define ADDR_SCENE_LOAD 0x005EF7F0u
#define ADDR_SCENE_FREE 0x005EF880u
#define ADDR_NORMALIZE 0x00745410u
#define ADDR_SHADER_BUILD 0x00745760u
#define ADDR_SHADER_FREE 0x00744010u
#define ADDR_SHADER_MANAGER 0x0297CC6Cu
#define ARENA_SIZE (192u * 1024u * 1024u)
#define PATCH_WAIT_TRIES 120000

typedef void *(__cdecl *SceneLoadFn)(uint32_t *, uintptr_t, const char *);
typedef float *(__attribute__((thiscall)) *NormalizeFn)(void *, void *, void *);
typedef char (__attribute__((thiscall)) *BuildShaderFn)(void *, void **, char, void *, int);

typedef struct RenderConfig {
    uint8_t shadow, normal, motion, depth, targets;
} RenderConfig;

static const RenderConfig k_configs[] = {
    { 0, 0, 0, 0, 1 },
    { 0, 0, 0, 1, 3 },
    { 0, 0, 0, 1, 2 },
    { 0, 1, 0, 1, 3 },
    { 0, 0, 1, 1, 3 },
    { 1, 0, 0, 1, 1 },
};

static int SceneCleanupUnsupported(const char *path)
{
    /* These companion scenes build successfully, but sub_5EF880 expects live-game resource registration. */
    return !_stricmp(path, "CHARS\\DROIDTRIFIGHTER\\DROIDTRIFIGHTER_PC.GSC") ||
           !_stricmp(path, "CHARS\\VULTUREDROID\\VULTUREDROID_PC.GSC") ||
           !_stricmp(path, "LEVELS\\BONUS_GUNSHIP\\BONUS_GUNSHIP_B_PC.GSC");
}

static int HarvestScene(void **arena, const char *path, unsigned *materials, unsigned *builds, unsigned *failed_builds)
{
    SceneLoadFn load = (SceneLoadFn)ADDR_SCENE_LOAD;
    NormalizeFn normalize = (NormalizeFn)ADDR_NORMALIZE;
    BuildShaderFn build = (BuildShaderFn)ADDR_SHADER_BUILD;
    uint32_t current = (uint32_t)(uintptr_t)*arena;
    uint32_t end = current + ARENA_SIZE;
    void *scene = load(&current, end, path);
    void **mtls, *shader;
    void *filter[8] = { 0 };
    uint8_t state[68] = { 0 };
    int i, count;
    size_t c;

    if (!scene)
        return 0;
    mtls = *(void ***)((uint8_t *)scene + 12);
    count = *(int *)((uint8_t *)scene + 16);
    shader = calloc(1, 1240);
    if (!shader || !*(void **)ADDR_SHADER_MANAGER) {
        free(shader);
        ((void (__cdecl *)(void *))ADDR_SCENE_FREE)(scene);
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (!mtls[i])
            continue;
        (*materials)++;
        filter[0] = (uint8_t *)mtls[i] + 0xB4;
        for (c = 0; c < sizeof k_configs / sizeof k_configs[0]; c++) {
            char result;

            filter[3] = (void *)(uintptr_t)k_configs[c].shadow;
            filter[4] = (void *)(uintptr_t)k_configs[c].normal;
            filter[5] = (void *)(uintptr_t)k_configs[c].motion;
            filter[6] = (void *)(uintptr_t)k_configs[c].depth;
            filter[7] = (void *)(uintptr_t)k_configs[c].targets;
            normalize(*(void **)ADDR_SHADER_MANAGER, filter[0], state);
            result = build(*(void **)ADDR_SHADER_MANAGER, filter, (char)k_configs[c].shadow, shader, 0);
            if (result) {
                ((void (__cdecl *)(void *))ADDR_SHADER_FREE)(shader);
                (*builds)++;
            } else {
                (*failed_builds)++;
            }
            memset(shader, 0, 1240);
        }
    }
    free(shader);
    if (SceneCleanupUnsupported(path)) {
        void *fresh = malloc(ARENA_SIZE);

        if (!fresh) {
            Log("harvest: replacement arena allocation FAILED");
            ExitProcess(1);
        }
        *arena = fresh;   /* Retain the old arena: live-game resource pointers may still reference it. */
        Log("harvest: scene arena retired");
        return 1;
    }
    ((void (__cdecl *)(void *))ADDR_SCENE_FREE)(scene);
    return 1;
}

static void HarvestAll(void)
{
    char manifest[MAX_PATH], line[256], *slash;
    FILE *file;
    void *arena;
    unsigned scenes = 0, failed_scenes = 0, materials = 0, builds = 0, failed_builds = 0;
    int status;

    strcpy(manifest, g_ini_path);
    slash = strrchr(manifest, '\\');
    if (!slash)
        ExitProcess(1);
    strcpy(slash + 1, "shader_assets.txt");
    file = fopen(manifest, "r");
    if (!file) {
        Log("harvest: shader_assets.txt not found");
        ExitProcess(1);
    }
    arena = malloc(ARENA_SIZE);
    if (!arena) {
        fclose(file);
        Log("harvest: arena allocation FAILED");
        ExitProcess(1);
    }
    Log("harvest: begin");
    while (fgets(line, sizeof line, file)) {
        size_t len = strlen(line);
        char detail[320];

        while (len && (line[len - 1] == '\r' || line[len - 1] == '\n'))
            line[--len] = 0;
        if (!len)
            continue;
        scenes++;
        snprintf(detail, sizeof detail, "harvest: scene %u begin: %s", scenes, line);
        Log(detail);
        if (!HarvestScene(&arena, line, &materials, &builds, &failed_builds)) {
            failed_scenes++;
            snprintf(detail, sizeof detail, "harvest: scene load FAILED: %s", line);
            Log(detail);
        } else {
            snprintf(detail, sizeof detail, "harvest: scene %u end: %s", scenes, line);
            Log(detail);
        }
        if (!(scenes % 10)) {
            snprintf(detail, sizeof detail, "harvest: %u scenes, %u materials, %u successful builds, %u failed scenes, %u failed builds",
                     scenes, materials, builds, failed_scenes, failed_builds);
            Log(detail);
        }
    }
    fclose(file);
    free(arena);
    status = failed_scenes || failed_builds;
    {
        char summary[192];

        snprintf(summary, sizeof summary, "harvest: complete: %u scenes, %u materials, %u successful builds, %u failed scenes, %u failed builds",
                 scenes, materials, builds, failed_scenes, failed_builds);
        Log(summary);
    }
    ExitProcess(status);
}

static void __cdecl FrameHook(int game, int *out)
{
    static unsigned frame;

    if (++frame == 120)
        HarvestAll();
    ((FrameFn)ADDR_FRAME_FUNC)(game, out);
}

static DWORD WINAPI PatchThread(LPVOID param)
{
    static const uint8_t frame_call[] = { 0xE8, 0x8C, 0xE8, 0xFF, 0xFF };
    int tries;

    (void)param;
    for (tries = 0; tries < PATCH_WAIT_TRIES; tries++) {
        if (GetModuleHandleA("d3dx9_35.dll") && *(void **)ADDR_SHADER_MANAGER && CompilerReady() && ModsReady() &&
            Matches(ADDR_FRAME_CALL, frame_call, sizeof frame_call))
            break;
        Sleep(1);
    }
    if (tries == PATCH_WAIT_TRIES) {
        Log("harvest: expected game code or shader manager not found");
        return 0;
    }
    ModsInstall();
    CompilerInstall();
    CompilerPreload();
    Log(PatchCall(ADDR_FRAME_CALL, FrameHook) ? "harvest: frame hook installed" : "harvest: frame hook FAILED");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char path[MAX_PATH];
        char *slash;

        DisableThreadLibraryCalls(inst);
        if (GetModuleFileNameA(NULL, path, sizeof path) && (slash = strrchr(path, '\\'))) {
            strcpy(g_ini_path, path);
            strcpy(slash + 1, "SagaHarvest.log");
            g_log = fopen(path, "w");
            Log("SagaHarvest " SAGA_VERSION);
        }
        CloseHandle(CreateThread(NULL, 0, PatchThread, NULL, 0, NULL));
    }
    return TRUE;
}
