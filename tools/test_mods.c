/* SPDX-License-Identifier: GPL-3.0-only */
/* Includes the implementation: tests its static functions without game code. */
#undef NDEBUG
#include <assert.h>

#include "mods/mods.c"

#define NAME "CHARS\\CLONE.TXT"

static char g_opened[MOD_FILE_PATH_SIZE];
static int g_opened_archive;

static int __cdecl CaptureOpen(const char *name, int mode, int archive, int flags)
{
    (void)mode;
    (void)flags;
    strcpy(g_opened, name);
    g_opened_archive = archive;
    return 17;
}

static void MakeFolder(const char *name)
{
    char path[MAX_PATH];

    assert(PathInModsFolder(path, name));
    assert(CreateDirectoryA(path, NULL));
}

static void MakeFile(const char *name)
{
    char path[MAX_PATH];
    FILE *file;

    assert(PathInModsFolder(path, name));
    file = fopen(path, "w");
    assert(file);
    fclose(file);
}

static void MakeModsFolder(void)
{
    char temp[MAX_PATH];

    assert(GetTempPathA(sizeof temp, temp));
    assert(GetTempFileNameA(temp, "saga", 0, g_mods_folder));
    assert(DeleteFileA(g_mods_folder));
    assert(CreateDirectoryA(g_mods_folder, NULL));
    InitializeCriticalSection(&g_mods_lock);
    MakeFolder("Z Mod");
    MakeFolder("Z Mod\\CHARS");
    MakeFile("Z Mod\\" NAME);
    MakeFolder("A Mod");
    MakeFolder("A Mod\\CHARS");
    MakeFile("A Mod\\" NAME);
    MakeFolder("CHARS");
    MakeFile(NAME);
    MakeFile("CHARS\\ROOTONLY.TXT");
}

static int ComesFrom(const char *mod)
{
    char path[MOD_FILE_PATH_SIZE];

    return FindModFile(NAME, path) && strstr(path, mod);
}

static void CheckSavedOrder(const char *expected)
{
    char path[MAX_PATH];
    char saved[256] = "";
    FILE *file;

    assert(PathInModsFolder(path, "priority.ini"));
    file = fopen(path, "r");
    assert(file);
    assert(fread(saved, 1, sizeof saved - 1, file));
    fclose(file);
    assert(!strcmp(saved, expected));
}

static void TestPriority(void)
{
    ScanMods();
    assert(ModCount() == 3);
    assert(!strcmp(ModName(0), "A Mod"));
    assert(!strcmp(ModName(3), ""));
    assert(ComesFrom("A Mod"));
    assert(MoveMod(2, -1) == 1);
    assert(MoveMod(1, -1) == 0);
    assert(MoveMod(0, -1) == 0);
    assert(ComesFrom("Z Mod"));
    CheckSavedOrder("Z Mod\nA Mod\nCHARS\n");
    ScanMods();
    assert(!strcmp(ModName(0), "Z Mod"));
    assert(MoveMod(1, -1) == 0);
    assert(ComesFrom("A Mod"));
}

static void TestOpen(void)
{
    char path[MOD_FILE_PATH_SIZE];

    assert(!FindModFile("CHARS\\ROOTONLY.TXT", path)); /* only files inside a mod count */
    g_open = CaptureOpen;
    assert(OpenHook(NAME, MODE_READ, 73, 0) == 17);
    assert(g_opened_archive == NO_ARCHIVE && strstr(g_opened, "A Mod"));
    assert(OpenHook(NAME, 1, 73, 0) == 17); /* writing */
    assert(g_opened_archive == 73 && !strcmp(g_opened, NAME));
    assert(OpenHook("CHARS\\MISSING.TXT", MODE_READ, 73, 0) == 17);
    assert(!strcmp(g_opened, "CHARS\\MISSING.TXT"));
}

int main(void)
{
    MakeModsFolder();
    TestPriority();
    TestOpen();
    puts("mod tests passed");
    return 0;
}
