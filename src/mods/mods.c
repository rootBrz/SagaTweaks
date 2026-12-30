/* SPDX-License-Identifier: GPL-3.0-only */
#include "mods/mods.h"

#include "probes/probes.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Mod list ===== */

typedef char FolderName[MAX_PATH];

static char g_mods_folder[MAX_PATH];
static FolderName *g_mods; /* the first one wins */
static int g_mod_count;
static CRITICAL_SECTION g_mods_lock; /* files are opened on several threads */

static int PathInModsFolder(FolderName path, const char *name)
{
    return snprintf(path, MAX_PATH, "%s\\%s", g_mods_folder, name) < MAX_PATH;
}

static void SwapMods(int first, int second)
{
    FolderName name;

    memcpy(name, g_mods[first], sizeof name);
    memmove(g_mods[first], g_mods[second], sizeof name);
    memcpy(g_mods[second], name, sizeof name);
}

/* --- priority.ini: the folder names, one per line --- */

static void SavePriority(void)
{
    FolderName path;
    FILE *file = PathInModsFolder(path, "priority.ini") ? fopen(path, "w") : NULL;
    int i;

    if (!file) {
        Log("mod priority save FAILED\n");
        return;
    }
    for (i = 0; i < g_mod_count; i++)
        fprintf(file, "%s\n", g_mods[i]);
    fclose(file);
}

static int IndexOf(const char *name)
{
    int i;

    for (i = 0; i < g_mod_count; i++)
        if (!_stricmp(g_mods[i], name))
            return i;
    return -1;
}

static void ApplyPriority(void)
{
    FolderName path;
    FolderName name;
    FILE *file = PathInModsFolder(path, "priority.ini") ? fopen(path, "r") : NULL;
    int next = 0;

    if (!file)
        return;
    while (fgets(name, sizeof name, file)) {
        int index;

        name[strcspn(name, "\r\n")] = 0;
        index = IndexOf(name);
        if (index >= next)
            SwapMods(next++, index);
    }
    fclose(file);
}

/* --- The folders --- */

static int IsModFolder(const WIN32_FIND_DATAA *found)
{
    if (!(found->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    return strcmp(found->cFileName, ".") && strcmp(found->cFileName, "..");
}

static int AddMod(const char *name)
{
    FolderName *mods = realloc(g_mods, (size_t)(g_mod_count + 1) * sizeof *mods);

    if (!mods)
        return 0;
    g_mods = mods;
    strcpy(g_mods[g_mod_count++], name);
    return 1;
}

static int CompareNames(const void *first, const void *second)
{
    return _stricmp(first, second);
}

static void ScanMods(void)
{
    WIN32_FIND_DATAA found;
    FolderName pattern;
    HANDLE search;

    free(g_mods);
    g_mods = NULL;
    g_mod_count = 0;
    if (!PathInModsFolder(pattern, "*"))
        return;
    search = FindFirstFileA(pattern, &found);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do {
        if (IsModFolder(&found) && !AddMod(found.cFileName)) {
            Log("mod folder scan FAILED\n");
            break;
        }
    } while (FindNextFileA(search, &found));
    FindClose(search);
    if (g_mod_count > 1)
        qsort(g_mods, (size_t)g_mod_count, sizeof *g_mods, CompareNames);
    ApplyPriority();
}

int LoadModList(void)
{
    char path[MAX_PATH];
    char *slash = NULL;

    if (GetModuleFileNameA(NULL, path, sizeof path))
        slash = strrchr(path, '\\');
    if (!slash)
        return 0;
    strcpy(slash + 1, "mods");
    strcpy(g_mods_folder, path);
    InitializeCriticalSection(&g_mods_lock);
    ScanMods();
    return 1;
}

int ModCount(void)
{
    return g_mod_count;
}

static int IsMod(int index)
{
    return index >= 0 && index < g_mod_count;
}

const char *ModName(int index)
{
    return IsMod(index) ? g_mods[index] : "";
}

int MoveMod(int index, int step)
{
    int target = index + step;

    if (!step || !IsMod(index) || !IsMod(target))
        return index;
    EnterCriticalSection(&g_mods_lock);
    SwapMods(index, target);
    SavePriority();
    LeaveCriticalSection(&g_mods_lock);
    return target;
}

/* --- Lookup --- */

static int IsFile(const char *path)
{
    DWORD attributes = GetFileAttributesA(path);

    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static int FindInMod(const char *mod, const char *name, char path[MOD_FILE_PATH_SIZE])
{
    char candidate[MOD_FILE_PATH_SIZE];
    int length = snprintf(candidate, sizeof candidate, "%s\\%s\\%s", g_mods_folder, mod, name);

    if (length < 0 || length >= MOD_FILE_PATH_SIZE || !IsFile(candidate))
        return 0;
    strcpy(path, candidate);
    return 1;
}

int FindModFile(const char *name, char path[MOD_FILE_PATH_SIZE])
{
    int found = 0;
    int i;

    EnterCriticalSection(&g_mods_lock);
    for (i = 0; i < g_mod_count && !found; i++)
        found = FindInMod(g_mods[i], name, path);
    LeaveCriticalSection(&g_mods_lock);
    return found;
}

/* ===== Overrides ===== */

/* The last three look into the archive without the open function. */
#define ADDR_OPEN 0x004FA3F0
#define ADDR_SIZE 0x004FA690
#define ADDR_READ 0x004FD5D0
#define ADDR_WAV  0x0069A460
#define OPEN_HEAD 6
#define SIZE_HEAD 6
#define READ_HEAD 5
#define WAV_HEAD  8

#define MODE_READ 0
#define NO_ARCHIVE 0

typedef int (__cdecl *OpenFn)(const char *name, int mode, int archive, int flags);
typedef int (__cdecl *ReadFn)(const char *name, char *data, int capacity);
typedef int (__cdecl *SizeFn)(const char *name);
typedef int (THISCALL *OpenWavFn)(void *sound, int archive, const char *name, int format);

static OpenFn g_open;
static ReadFn g_read;
static SizeFn g_size;
static OpenWavFn g_open_wav;

static int IsOverridden(const char *name, char path[MOD_FILE_PATH_SIZE])
{
    if (!name || !FindModFile(name, path))
        return 0;
    Log("mod override: %s -> %s\n", name, path);
    return 1;
}

static int __cdecl OpenHook(const char *name, int mode, int archive, int flags)
{
    LONGLONG started = ProfileStart();
    char path[MOD_FILE_PATH_SIZE];
    int result;

    if (mode == MODE_READ && IsOverridden(name, path))
        result = g_open(path, mode, NO_ARCHIVE, flags);
    else
        result = g_open(name, mode, archive, flags);
    ProfileStop(PROFILE_FILE, started);
    return result;
}

static int __cdecl ReadHook(const char *name, char *data, int capacity)
{
    LONGLONG started = ProfileStart();
    char path[MOD_FILE_PATH_SIZE];
    int result = g_read(IsOverridden(name, path) ? path : name, data, capacity);

    ProfileStop(PROFILE_FILE, started);
    return result;
}

static int __cdecl SizeHook(const char *name)
{
    LONGLONG started = ProfileStart();
    char path[MOD_FILE_PATH_SIZE];
    int result = g_size(IsOverridden(name, path) ? path : name);

    ProfileStop(PROFILE_FILE, started);
    return result;
}

static int THISCALL OpenWavHook(void *sound, int archive, const char *name, int format)
{
    LONGLONG started = ProfileStart();
    char path[MOD_FILE_PATH_SIZE];
    int result;

    if (IsOverridden(name, path))
        result = g_open_wav(sound, NO_ARCHIVE, path, format);
    else
        result = g_open_wav(sound, archive, name, format);
    ProfileStop(PROFILE_WAV, started);
    return result;
}

int OverridesReady(void)
{
    return SITE_HOLDS(ADDR_OPEN, 0x81, 0xEC, 0x04, 0x01, 0x00, 0x00) &&
           SITE_HOLDS(ADDR_READ, 0xA1, 0x88, 0xEE, 0x91, 0x00) &&
           SITE_HOLDS(ADDR_SIZE, 0x51, 0xA1, 0x90, 0xEE, 0x91, 0x00) &&
           SITE_HOLDS(ADDR_WAV, 0x83, 0xEC, 0x20, 0x53, 0x8B, 0x5C, 0x24, 0x28);
}

void OverridesInstall(void)
{
    PatchGroup group = { .name = "mod file overrides" };

    if (!LoadModList()) {
        Log("mod overrides FAILED: game path unavailable\n");
        return;
    }
    HookFunction(&group, ADDR_OPEN, OpenHook, OPEN_HEAD, &g_open);
    HookFunction(&group, ADDR_READ, ReadHook, READ_HEAD, &g_read);
    HookFunction(&group, ADDR_SIZE, SizeHook, SIZE_HEAD, &g_size);
    HookFunction(&group, ADDR_WAV, OpenWavHook, WAV_HEAD, &g_open_wav);
    FinishPatches(&group);
}
