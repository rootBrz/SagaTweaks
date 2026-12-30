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

int main(void)
{
    uintptr_t function = MakeFunction(41);

    OpenLog(LOG_FILE);
    TestModules();
    TestHook(function);
    TestReplacedHook(function);
    TestChangedSite();
    puts("patch tests passed");
    return 0;
}
