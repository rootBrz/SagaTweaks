/* SPDX-License-Identifier: GPL-3.0-only */
/* Patches functions made for the test, then plays the part of another mod. */
#undef NDEBUG
#include <assert.h>

#include "support/log.h"
#include "support/patch.h"

#define CODE_SIZE 5
#define LOG_FILE "build\\test_patch.log"

typedef int (__cdecl *AnswerFn)(void);

static AnswerFn g_original;

/* mov eax, answer; ret */
static uintptr_t MakeFunction(int answer)
{
    uint8_t *code = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);

    assert(code);
    code[0] = 0xB8;
    memcpy(code + 1, &answer, sizeof answer);
    code[5] = 0xC3;
    return (uintptr_t)code;
}

static int Call(uintptr_t function)
{
    return CDECL_FN(int, function, void)();
}

static int __cdecl AddOne(void)
{
    return g_original() + 1;
}

static void WriteJump(uintptr_t site, uintptr_t target)
{
    int32_t offset = (int32_t)(target - (site + 5));

    AT(uint8_t, site) = 0xE9;
    memcpy((void *)(site + 1), &offset, sizeof offset);
}

static int LogContains(const char *text)
{
    static char log[8192];
    FILE *file = fopen(LOG_FILE, "r");
    size_t size;

    assert(file);
    size = fread(log, 1, sizeof log - 1, file);
    log[size] = 0;
    fclose(file);
    return strstr(log, text) != NULL;
}

static void TestModules(void)
{
    char name[MAX_PATH];

    assert(ModuleNameAt((uintptr_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "Sleep"), name, sizeof name));
    assert(!_stricmp(name, "kernel32.dll") || !_stricmp(name, "kernelbase.dll"));
    assert(!ModuleNameAt(MakeFunction(0), name, sizeof name));
}

static void TestHook(uintptr_t function)
{
    PatchGroup group = { .name = "test hook" };

    HookFunction(&group, function, AddOne, CODE_SIZE, &g_original);
    assert(FinishPatches(&group));
    assert(Call(function) == 42);
    CheckPatches();
    assert(LogContains("0 of 1 changed"));
}

static void TestReplacedHook(uintptr_t function)
{
    uintptr_t foreign = MakeFunction(7);

    WriteJump(function, foreign);
    CheckPatches();
    assert(LogContains("test hook: the patch at"));
    assert(LogContains("1 of 1 changed"));
    assert(!LogContains("nothing lost"));

    WriteJump(foreign + 16, (uintptr_t)AddOne); /* now it calls on */
    assert(RefersTo(foreign, (uintptr_t)AddOne));
    CheckPatches();
    assert(LogContains("nothing lost"));
}

static void TestChangedSite(void)
{
    uintptr_t site = MakeFunction(1);

    assert(SITE_HOLDS(site, 0xB8, 0x01));
    WriteJump(site, (uintptr_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtClose"));
    assert(!SITE_HOLDS(site, 0xB8, 0x01));
    LogChangedSite("test site");
    assert(LogContains("is not stock (changed by: ntdll.dll)"));
}

static int g_prepared;
static int g_finished;

static int Refuse(void) { return 0; }
static int Prepare(void) { return ++g_prepared; }
static void Finish(void) { g_finished++; }

static void TestFeature(void)
{
    static const uint8_t answer_9[] = { 9 };
    uintptr_t sites[] = { MakeFunction(1), MakeFunction(1) };
    uintptr_t off_site = MakeFunction(2);
    uintptr_t hooked = MakeFunction(41);
    int off = 0;
    const PatchEntry patches[] = {
        { SITES(sites), HOLDS(0xB8, 0x01), .kind = PATCH_JUMP, .hook = (const void *)MakeFunction(5), .size = 6 },
        { SITE(off_site), HOLDS(0xCC), DATA(answer_9, 1), .setting = &off },
        { SITE(hooked), HOLDS(0xB8), DETOUR(AddOne, CODE_SIZE, &g_original) },
    };
    Feature feature = { .name = "test feature", PATCHES(patches), .prepare = Refuse, .finish = Finish };

    assert(FeatureReady(&feature)); /* the entry that is off would not match */
    InstallFeature(&feature);
    assert(Call(sites[0]) == 1 && !g_finished);

    feature.prepare = Prepare;
    feature.setting = &off;
    InstallFeature(&feature);
    assert(Call(sites[0]) == 1 && !g_prepared);

    feature.setting = NULL;
    InstallFeature(&feature);
    assert(Call(sites[0]) == 5 && Call(sites[1]) == 5 && Call(off_site) == 2 && Call(hooked) == 42);
    assert(g_prepared == 1 && g_finished == 1 && LogContains("test feature: patched"));

    assert(!FeatureReady(&feature)); /* the sites are not stock any more */
    feature.setting = &off;
    assert(FeatureReady(&feature));
}

static void TestStockCode(void)
{
    static const uint32_t variable = 7;
    uintptr_t site = MakeFunction(0);
    PatchEntry entry = { SITE(site), CALLS(0x1234) };
    Feature feature = { .name = "stock code", .patches = &entry, .patch_count = 1 };

    WriteJump(site, 0x1234);
    assert(!FeatureReady(&feature)); /* a jump is not a call */
    AT(uint8_t, site) = 0xE8;
    assert(FeatureReady(&feature));
    WriteJump(site, 0x1235);
    AT(uint8_t, site) = 0xE8;
    assert(!FeatureReady(&feature));

    entry = (PatchEntry){ SITE(site), READS(0xD9, 0x05, (uintptr_t)&variable) };
    memcpy((void *)site, (const uint8_t[]){ 0xD9, 0x05 }, 2);
    AT(uint32_t, site + 2) = (uint32_t)(uintptr_t)&variable;
    assert(FeatureReady(&feature));
    AT(uint32_t, site + 2) += 4;
    assert(!FeatureReady(&feature));
}

int main(void)
{
    uintptr_t function = MakeFunction(41);

    OpenLog(LOG_FILE);
    TestModules();
    TestHook(function);
    TestReplacedHook(function);
    TestChangedSite();
    TestFeature();
    TestStockCode();
    puts("patch tests passed");
    return 0;
}
