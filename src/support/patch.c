/* SPDX-License-Identifier: GPL-3.0-only */
#include "support/patch.h"

#include "support/log.h"

/* ===== Modules ===== */

#define CALL_OPCODE 0xE8
#define JUMP_OPCODE 0xE9
#define READABLE (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | \
                  PAGE_EXECUTE_WRITECOPY)

static HMODULE ModuleAt(uintptr_t address)
{
    HMODULE module = NULL;

    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)address, &module);
    return module;
}

int ModuleNameAt(uintptr_t address, char *name, int size)
{
    HMODULE module = ModuleAt(address);
    char path[MAX_PATH];
    const char *slash;

    if (!module || !GetModuleFileNameA(module, path, sizeof path))
        return 0;
    slash = strrchr(path, '\\');
    lstrcpynA(name, slash ? slash + 1 : path, size);
    return 1;
}

static int LeadsTo(const uint8_t *code, const uint8_t *end, uintptr_t target)
{
    uint32_t value;

    if (code + 4 > end)
        return 0;
    memcpy(&value, code, 4);
    if (value == target)
        return 1;
    if ((*code != CALL_OPCODE && *code != JUMP_OPCODE) || code + 5 > end)
        return 0;
    memcpy(&value, code + 1, 4);
    return (uintptr_t)code + 5 + value == target;
}

static int RangeRefersTo(const uint8_t *start, const uint8_t *end, uintptr_t target)
{
    const uint8_t *region = start;

    while (region < end) {
        MEMORY_BASIC_INFORMATION info;
        const uint8_t *region_end;
        const uint8_t *code;

        if (!VirtualQuery(region, &info, sizeof info))
            return 0;
        region_end = (const uint8_t *)info.BaseAddress + info.RegionSize;
        if (region_end > end)
            region_end = end;
        if (info.State == MEM_COMMIT && (info.Protect & READABLE) && !(info.Protect & PAGE_GUARD))
            for (code = region; code < region_end; code++)
                if (LeadsTo(code, region_end, target))
                    return 1;
        region = region_end;
    }
    return 0;
}

int RefersTo(uintptr_t code, uintptr_t target)
{
    const uint8_t *module;
    MEMORY_BASIC_INFORMATION info;

    if (!code) /* GetModuleHandleEx answers 0 with the exe */
        return 0;
    module = (const uint8_t *)ModuleAt(code);
    if (module) {
        const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)module;
        const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(module + dos->e_lfanew);

        return RangeRefersTo(module, module + nt->OptionalHeader.SizeOfImage, target);
    }
    if (!VirtualQuery((const void *)code, &info, sizeof info))
        return 0;
    return RangeRefersTo(info.BaseAddress, (const uint8_t *)info.BaseAddress + info.RegionSize, target);
}

/* ===== Patch ===== */

#define CALL_OPCODE 0xE8
#define JUMP_OPCODE 0xE9
#define NOP_OPCODE 0x90
#define BRANCH_SIZE 5
#define TRAMPOLINE_SIZE 32
#define MAX_PATCHES 512
#define MAX_PATCH_SIZE 32

typedef struct Patch {
    const char *name;
    uintptr_t address;
    uintptr_t hook; /* where a call or jump leads; 0 for values and code */
    size_t size;
    uint8_t bytes[MAX_PATCH_SIZE];
} Patch;

static Patch g_patches[MAX_PATCHES];
static int g_patch_count;
static SRWLOCK g_patches_lock = SRWLOCK_INIT; /* the grass patches are written by the game's thread */

static uintptr_t g_changed_site;

/* --- Checks --- */

static uintptr_t BranchTarget(uintptr_t site)
{
    int32_t offset;

    memcpy(&offset, (const void *)(site + 1), sizeof offset);
    return site + BRANCH_SIZE + offset;
}

static int IsBranch(uintptr_t site)
{
    uint8_t opcode = AT(const uint8_t, site);

    return opcode == CALL_OPCODE || opcode == JUMP_OPCODE;
}

static int Checked(uintptr_t site, int stock)
{
    if (!stock)
        g_changed_site = site;
    return stock;
}

int SiteHolds(uintptr_t address, const void *bytes, size_t size)
{
    return Checked(address, memcmp((const void *)address, bytes, size) == 0);
}

static int IsCall(uintptr_t site)
{
    return Checked(site, AT(const uint8_t, site) == CALL_OPCODE);
}

int IsCallTo(uintptr_t site, uintptr_t function)
{
    return IsCall(site) && Checked(site, BranchTarget(site) == function);
}

static void DescribeOwner(uintptr_t code, char *owner, int size)
{
    if (!code)
        lstrcpynA(owner, "unknown", size);
    else if (!ModuleNameAt(code, owner, size))
        snprintf(owner, (size_t)size, "code at 0x%08X, outside any DLL", (unsigned)code);
}

void LogChangedSite(const char *feature)
{
    char owner[MAX_PATH];

    DescribeOwner(IsBranch(g_changed_site) ? BranchTarget(g_changed_site) : 0, owner, sizeof owner);
    Log("%s: the code at 0x%08X is not stock (changed by: %s)\n", feature, (unsigned)g_changed_site, owner);
}

/* --- Writing --- */

/* A patch over an earlier one of this mod takes its place. */
static Patch *PatchRecord(uintptr_t address)
{
    int i;

    for (i = 0; i < g_patch_count; i++)
        if (g_patches[i].address == address)
            return &g_patches[i];
    return g_patch_count < MAX_PATCHES ? &g_patches[g_patch_count++] : NULL;
}

static void Remember(const char *name, uintptr_t address, const void *bytes, size_t size, const void *hook)
{
    Patch *patch;

    AcquireSRWLockExclusive(&g_patches_lock);
    patch = size <= MAX_PATCH_SIZE ? PatchRecord(address) : NULL;
    if (patch) {
        patch->name = name;
        patch->address = address;
        patch->hook = (uintptr_t)hook;
        patch->size = size;
        memcpy(patch->bytes, bytes, size);
    } else {
        Log("%s: the patch at 0x%08X will not be checked\n", name, (unsigned)address);
    }
    ReleaseSRWLockExclusive(&g_patches_lock);
}

static int WriteCode(uintptr_t address, const void *bytes, size_t size)
{
    DWORD protection;

    if (!VirtualProtect((void *)address, size, PAGE_EXECUTE_READWRITE, &protection))
        return 0;
    memcpy((void *)address, bytes, size);
    VirtualProtect((void *)address, size, protection, &protection);
    FlushInstructionCache(GetCurrentProcess(), (void *)address, size);
    return 1;
}

static void Write(PatchGroup *group, uintptr_t address, const void *bytes, size_t size, const void *hook)
{
    if (!WriteCode(address, bytes, size)) {
        group->failed_at = address;
        return;
    }
    group->written++;
    Remember(group->name, address, bytes, size, hook);
}

static void WriteBranch(PatchGroup *group, uint8_t opcode, uintptr_t site, const void *hook, size_t size)
{
    uint8_t code[MAX_PATCH_SIZE];
    int32_t offset = (int32_t)((uintptr_t)hook - (site + BRANCH_SIZE));

    memset(code, NOP_OPCODE, sizeof code);
    code[0] = opcode;
    memcpy(code + 1, &offset, sizeof offset);
    Write(group, site, code, size, hook);
}

void PatchBytes(PatchGroup *group, uintptr_t address, const void *bytes, size_t size)
{
    Write(group, address, bytes, size, NULL);
}

static void PatchNops(PatchGroup *group, uintptr_t address, size_t size)
{
    uint8_t code[MAX_PATCH_SIZE];

    memset(code, NOP_OPCODE, sizeof code);
    Write(group, address, code, size, NULL);
}

void PatchValue(PatchGroup *group, uintptr_t address, uint32_t value)
{
    Write(group, address, &value, sizeof value, NULL);
}

void PatchCall(PatchGroup *group, uintptr_t site, const void *hook)
{
    WriteBranch(group, CALL_OPCODE, site, hook, BRANCH_SIZE);
}

void PatchJump(PatchGroup *group, uintptr_t site, const void *hook, size_t size)
{
    WriteBranch(group, JUMP_OPCODE, site, hook, size);
}

/* The displaced instructions, then a jump back behind them. */
static void *MakeTrampoline(uintptr_t function, size_t size)
{
    uint8_t *code = VirtualAlloc(NULL, TRAMPOLINE_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    int32_t offset;

    if (!code)
        return NULL;
    offset = (int32_t)(function + size - ((uintptr_t)code + size + BRANCH_SIZE));
    memcpy(code, (const void *)function, size);
    code[size] = JUMP_OPCODE;
    memcpy(code + size + 1, &offset, sizeof offset);
    return code;
}

void HookFunction(PatchGroup *group, uintptr_t function, const void *hook, size_t size, void *original)
{
    void *trampoline = MakeTrampoline(function, size);

    if (!trampoline) {
        group->failed_at = function;
        return;
    }
    memcpy(original, &trampoline, sizeof trampoline);
    PatchJump(group, function, hook, size);
}

int FinishPatches(const PatchGroup *group)
{
    if (group->failed_at)
        Log("%s: patch FAILED at 0x%08X\n", group->name, (unsigned)group->failed_at);
    else
        Log("%s: patched\n", group->name);
    return !group->failed_at;
}

/* --- Features --- */

static int IsOn(const int *setting)
{
    return !setting || *setting;
}

static int FeatureIsOn(const Feature *feature)
{
    return IsOn(feature->setting) && (!feature->is_on || feature->is_on());
}

static int SiteCount(const PatchEntry *entry)
{
    return entry->sites ? entry->site_count : 1;
}

static uintptr_t SiteOf(const PatchEntry *entry, int index)
{
    return entry->sites ? entry->sites[index] : entry->site;
}

static int IsStock(const PatchEntry *entry, uintptr_t site)
{
    if (entry->stock && !SiteHolds(site, entry->stock, entry->stock_size))
        return 0;
    if (entry->called && !IsCallTo(site, entry->called))
        return 0;
    return !entry->variable || SiteHolds(site + entry->stock_size, &entry->variable, sizeof entry->variable);
}

static void WriteEntry(PatchGroup *group, const PatchEntry *entry, uintptr_t site)
{
    switch (entry->kind) {
    case PATCH_NOTHING:
        break;
    case PATCH_CALL:
        WriteBranch(group, CALL_OPCODE, site, entry->hook, entry->size);
        break;
    case PATCH_JUMP:
        PatchJump(group, site, entry->hook, entry->size);
        break;
    case PATCH_DETOUR:
        HookFunction(group, site, entry->hook, entry->size, entry->original);
        break;
    case PATCH_NOPS:
        PatchNops(group, site, entry->size);
        break;
    case PATCH_ADDRESS:
        PatchValue(group, site + entry->offset, (uint32_t)(uintptr_t)entry->hook);
        break;
    case PATCH_DATA:
        PatchBytes(group, site, entry->hook, entry->size);
        break;
    }
}

int FeatureReady(const Feature *feature)
{
    int i;
    int j;

    if (!FeatureIsOn(feature))
        return 1;
    for (i = 0; i < feature->patch_count; i++) {
        const PatchEntry *entry = &feature->patches[i];

        for (j = 0; IsOn(entry->setting) && j < SiteCount(entry); j++)
            if (!IsStock(entry, SiteOf(entry, j)))
                return 0;
    }
    return 1;
}

void InstallFeature(const Feature *feature)
{
    PatchGroup group = { .name = feature->name };
    int i;
    int j;

    if (!FeatureIsOn(feature) || (feature->prepare && !feature->prepare()))
        return;
    for (i = 0; i < feature->patch_count; i++) {
        const PatchEntry *entry = &feature->patches[i];

        for (j = 0; IsOn(entry->setting) && j < SiteCount(entry); j++)
            WriteEntry(&group, entry, SiteOf(entry, j));
    }
    if (group.written || group.failed_at)
        FinishPatches(&group);
    if (feature->finish)
        feature->finish();
}

void PatchVtableEntry(void **vtable, int index, const void *hook, void *original)
{
    DWORD protection;

    if (!VirtualProtect(&vtable[index], sizeof(void *), PAGE_READWRITE, &protection))
        return;
    memcpy(original, &vtable[index], sizeof(void *));
    vtable[index] = (void *)hook;
    VirtualProtect(&vtable[index], sizeof(void *), protection, &protection);
}

/* --- Hook detection --- */

static void ReportReplaced(const Patch *patch)
{
    uintptr_t now = patch->hook && IsBranch(patch->address) ? BranchTarget(patch->address) : 0;
    char owner[MAX_PATH];

    DescribeOwner(now, owner, sizeof owner);
    Log("%s: the patch at 0x%08X was changed by %s\n", patch->name, (unsigned)patch->address, owner);
    if (now && now != patch->hook && RefersTo(now, patch->hook))
        Log("  it keeps this mod's hook to call on to: nothing lost\n");
}

void CheckPatches(void)
{
    int replaced = 0;
    int i;

    AcquireSRWLockShared(&g_patches_lock);
    for (i = 0; i < g_patch_count; i++) {
        const Patch *patch = &g_patches[i];

        if (!memcmp(patch->bytes, (const void *)patch->address, patch->size))
            continue;
        ReportReplaced(patch);
        replaced++;
    }
    Log("patches checked: %d of %d changed by other mods\n", replaced, g_patch_count);
    ReleaseSRWLockShared(&g_patches_lock);
}
