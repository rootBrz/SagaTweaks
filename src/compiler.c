/* SPDX-License-Identifier: GPL-3.0-only */
#include "all.h"
#include <d3dx9shader.h>

#define ADDR_COMPILE_VS 0x00743E69u
#define ADDR_COMPILE_PS 0x00743ED5u
#define CACHE_MAGIC "SAGASH02"
#define CACHE_MAX (4u * 1024u * 1024u)

int g_fast_shader_compile = 1;
int g_shader_cache = 1;

typedef HRESULT (WINAPI *Compile35Fn)(const char *, UINT, const D3DXMACRO *, ID3DXInclude *, const char *, const char *, DWORD,
                                      ID3DXBuffer **, ID3DXBuffer **, ID3DXConstantTable **);
typedef HRESULT (WINAPI *CreateBufferFn)(UINT, ID3DXBuffer **);
typedef HRESULT (WINAPI *GetConstantsFn)(const DWORD *, ID3DXConstantTable **);

typedef struct CacheHeader {
    char magic[8];
    uint32_t source_len, function_len, profile_len, flags, bytecode_len;
    uint32_t payload_lo, payload_hi;
} CacheHeader;

typedef struct CacheEntry {
    uint64_t hash;
    CacheHeader h;
    uint8_t *data;
} CacheEntry;

static Compile35Fn g_compile35;
static CreateBufferFn g_create_buffer;
static GetConstantsFn g_get_constants;
static char g_cache_dir[MAX_PATH];
static CacheEntry *g_entries;
static size_t g_entry_count, g_entry_cap;
static unsigned g_cache_hits, g_cache_stores;

static const uint8_t *EntryFunction(const CacheEntry *e) { return e->data + e->h.source_len; }
static const uint8_t *EntryProfile(const CacheEntry *e) { return EntryFunction(e) + e->h.function_len; }
static const uint8_t *EntryBytecode(const CacheEntry *e) { return EntryProfile(e) + e->h.profile_len; }

static void HashBytes(uint64_t *hash, const void *data, size_t len)
{
    const uint8_t *p = data;

    while (len--) {
        *hash ^= *p++;
        *hash *= 1099511628211ULL;
    }
}

static uint64_t CacheHashParts(const char *source, uint32_t source_len, const char *function, uint32_t function_len,
                               const char *profile, uint32_t profile_len, DWORD flags)
{
    uint64_t hash = 1469598103934665603ULL;

    HashBytes(&hash, &source_len, sizeof source_len);
    HashBytes(&hash, &function_len, sizeof function_len);
    HashBytes(&hash, &profile_len, sizeof profile_len);
    HashBytes(&hash, &flags, sizeof flags);
    HashBytes(&hash, source, source_len);
    HashBytes(&hash, function, function_len);
    HashBytes(&hash, profile, profile_len);
    return hash;
}

static uint64_t CacheHash(const char *source, UINT source_len, const char *function, const char *profile, DWORD flags)
{
    return CacheHashParts(source, source_len, function, (uint32_t)strlen(function), profile, (uint32_t)strlen(profile), flags);
}

static uint64_t PayloadHash(const void *data, size_t len)
{
    uint64_t hash = 1469598103934665603ULL;

    HashBytes(&hash, data, len);
    return hash;
}

static void SetPayloadHash(CacheHeader *h, const void *data, size_t len)
{
    uint64_t hash = PayloadHash(data, len);

    h->payload_lo = (uint32_t)hash;
    h->payload_hi = (uint32_t)(hash >> 32);
}

static int PayloadMatches(const CacheEntry *e)
{
    size_t total = e->h.source_len + e->h.function_len + e->h.profile_len + e->h.bytecode_len;
    uint64_t hash = PayloadHash(e->data, total);

    return e->h.payload_lo == (uint32_t)hash && e->h.payload_hi == (uint32_t)(hash >> 32);
}

static void CachePath(char *path, size_t size, uint64_t hash, int temp)
{
    if (strlen(g_cache_dir) + 40 >= size) {
        path[0] = 0;
        return;
    }
    if (temp)
        snprintf(path, size, "%s\\%016llx-%lu.tmp", g_cache_dir, (unsigned long long)hash, GetCurrentThreadId());
    else
        snprintf(path, size, "%s\\%016llx.bin", g_cache_dir, (unsigned long long)hash);
}

static int EntryMatches(const CacheEntry *e, uint64_t hash, const char *source, UINT source_len,
                        const char *function, const char *profile, DWORD flags)
{
    return e->hash == hash && e->h.source_len == source_len && e->h.flags == flags &&
           e->h.function_len == strlen(function) && e->h.profile_len == strlen(profile) &&
           !memcmp(e->data, source, source_len) && !memcmp(EntryFunction(e), function, e->h.function_len) &&
           !memcmp(EntryProfile(e), profile, e->h.profile_len);
}

static CacheEntry *FindEntry(uint64_t hash, const char *source, UINT source_len,
                             const char *function, const char *profile, DWORD flags)
{
    size_t i;

    for (i = 0; i < g_entry_count; i++)
        if (EntryMatches(&g_entries[i], hash, source, source_len, function, profile, flags))
            return &g_entries[i];
    return NULL;
}

static int AddEntry(CacheEntry *entry)
{
    size_t bytes = entry->h.source_len + entry->h.function_len + entry->h.profile_len + entry->h.bytecode_len;
    size_t i;
    void *grown;

    for (i = 0; i < g_entry_count; i++) {
        CacheEntry *old = &g_entries[i];

        if (old->hash == entry->hash && !memcmp(&old->h, &entry->h, sizeof entry->h) && !memcmp(old->data, entry->data, bytes)) {
            free(entry->data);
            return 0;
        }
    }
    if (g_entry_count == g_entry_cap) {
        size_t new_cap = g_entry_cap ? g_entry_cap * 2 : 128;

        grown = realloc(g_entries, new_cap * sizeof *g_entries);
        if (!grown) {
            free(entry->data);
            return 0;
        }
        g_entries = grown;
        g_entry_cap = new_cap;
    }
    g_entries[g_entry_count++] = *entry;
    return 1;
}

static int ReadEntry(const char *path, uint64_t hash, CacheEntry *entry)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got, size, total;
    uint64_t total64;
    int ok = 0;

    memset(entry, 0, sizeof *entry);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    size = GetFileSize(file, NULL);
    if (size < sizeof entry->h || size > CACHE_MAX ||
        !ReadFile(file, &entry->h, sizeof entry->h, &got, NULL) || got != sizeof entry->h ||
        memcmp(entry->h.magic, CACHE_MAGIC, 8))
        goto done;
    total64 = (uint64_t)entry->h.source_len + entry->h.function_len + entry->h.profile_len + entry->h.bytecode_len;
    if (!entry->h.bytecode_len || total64 > CACHE_MAX || total64 != size - sizeof entry->h)
        goto done;
    total = (DWORD)total64;
    entry->data = malloc(total);
    if (!entry->data || !ReadFile(file, entry->data, total, &got, NULL) || got != total)
        goto done;
    entry->hash = CacheHashParts((const char *)entry->data, entry->h.source_len, (const char *)EntryFunction(entry), entry->h.function_len,
                                 (const char *)EntryProfile(entry), entry->h.profile_len, entry->h.flags);
    if (entry->hash != hash || !PayloadMatches(entry))
        goto done;
    ok = 1;

done:
    CloseHandle(file);
    if (!ok) {
        free(entry->data);
        entry->data = NULL;
    }
    return ok;
}

static void Memorize(uint64_t hash, const char *source, UINT source_len, const char *function, const char *profile,
                     DWORD flags, ID3DXBuffer *shader)
{
    CacheEntry entry;
    uint32_t function_len = (uint32_t)strlen(function), profile_len = (uint32_t)strlen(profile);
    uint32_t bytecode_len = ID3DXBuffer_GetBufferSize(shader);
    uint64_t total64 = (uint64_t)source_len + function_len + profile_len + bytecode_len;
    uint32_t total;
    uint8_t *next;

    if (!total64 || total64 > CACHE_MAX)
        return;
    total = (uint32_t)total64;
    memset(&entry, 0, sizeof entry);
    entry.data = malloc(total);
    if (!entry.data)
        return;
    entry.hash = hash;
    memcpy(entry.h.magic, CACHE_MAGIC, 8);
    entry.h.source_len = source_len;
    entry.h.function_len = function_len;
    entry.h.profile_len = profile_len;
    entry.h.flags = flags;
    entry.h.bytecode_len = bytecode_len;
    next = entry.data;
    memcpy(next, source, source_len);
    next += source_len;
    memcpy(next, function, function_len);
    next += function_len;
    memcpy(next, profile, profile_len);
    next += profile_len;
    memcpy(next, ID3DXBuffer_GetBufferPointer(shader), bytecode_len);
    SetPayloadHash(&entry.h, entry.data, total);
    AddEntry(&entry);
}

static void PreloadCache(void)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA found;
    HANDLE search;
    unsigned count = 0;

    if (strlen(g_cache_dir) + 8 >= sizeof pattern)
        return;
    strcpy(pattern, g_cache_dir);
    strcat(pattern, "\\*.bin");
    search = FindFirstFileA(pattern, &found);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do {
        char path[MAX_PATH];
        uint64_t hash;
        CacheEntry entry;

        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        hash = strtoull(found.cFileName, NULL, 16);
        if (!hash || snprintf(path, sizeof path, "%s\\%s", g_cache_dir, found.cFileName) >= (int)sizeof path)
            continue;
        if (ReadEntry(path, hash, &entry))
            count += AddEntry(&entry);
    } while (FindNextFileA(search, &found));
    FindClose(search);
    {
        char line[80];

        snprintf(line, sizeof line, "shader cache preloaded: %u entries", count);
        Log(line);
    }
}

static HRESULT CreateFromEntry(const CacheEntry *entry, ID3DXBuffer **shader, ID3DXBuffer **errors,
                               ID3DXConstantTable **constants)
{
    HRESULT hr = g_create_buffer(entry->h.bytecode_len, shader);

    if (FAILED(hr))
        return hr;
    memcpy(ID3DXBuffer_GetBufferPointer(*shader), EntryBytecode(entry), entry->h.bytecode_len);
    if (constants) {
        hr = g_get_constants((const DWORD *)ID3DXBuffer_GetBufferPointer(*shader), constants);
        if (FAILED(hr)) {
            ID3DXBuffer_Release(*shader);
            *shader = NULL;
            return hr;
        }
    }
    if (errors)
        *errors = NULL;
    return S_OK;
}

static HRESULT LoadCache(uint64_t hash, const char *source, UINT source_len, const char *function, const char *profile,
                         DWORD flags, ID3DXBuffer **shader, ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    CacheEntry *entry = FindEntry(hash, source, source_len, function, profile, flags);

    if (!entry) {
        char path[MAX_PATH];
        CacheEntry loaded;

        CachePath(path, sizeof path, hash, 0);
        if (!path[0] || !ReadEntry(path, hash, &loaded))
            return E_FAIL;
        if (!EntryMatches(&loaded, hash, source, source_len, function, profile, flags)) {
            free(loaded.data);
            return E_FAIL;
        }
        AddEntry(&loaded);
        entry = FindEntry(hash, source, source_len, function, profile, flags);
        if (!entry)
            return E_FAIL;
    }
    return CreateFromEntry(entry, shader, errors, constants);
}

static void SaveCache(uint64_t hash, const char *source, UINT source_len, const char *function, const char *profile,
                      DWORD flags, ID3DXBuffer *shader)
{
    char path[MAX_PATH], temp[MAX_PATH];
    CacheHeader h;
    HANDLE file;
    DWORD written;
    const void *bytecode = ID3DXBuffer_GetBufferPointer(shader);
    uint32_t bytecode_len = ID3DXBuffer_GetBufferSize(shader);
    uint32_t function_len = (uint32_t)strlen(function), profile_len = (uint32_t)strlen(profile);
    uint64_t payload_hash = 1469598103934665603ULL;
    int ok;

    if (!bytecode || !bytecode_len || (uint64_t)sizeof h + source_len + function_len + profile_len + bytecode_len > CACHE_MAX)
        return;
    memcpy(h.magic, CACHE_MAGIC, 8);
    h.source_len = source_len;
    h.function_len = function_len;
    h.profile_len = profile_len;
    h.flags = flags;
    h.bytecode_len = bytecode_len;
    HashBytes(&payload_hash, source, source_len);
    HashBytes(&payload_hash, function, function_len);
    HashBytes(&payload_hash, profile, profile_len);
    HashBytes(&payload_hash, bytecode, bytecode_len);
    h.payload_lo = (uint32_t)payload_hash;
    h.payload_hi = (uint32_t)(payload_hash >> 32);
    CachePath(path, sizeof path, hash, 0);
    CachePath(temp, sizeof temp, hash, 1);
    if (!path[0] || !temp[0])
        return;
    file = CreateFileA(temp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return;
    ok = WriteFile(file, &h, sizeof h, &written, NULL) && written == sizeof h &&
         WriteFile(file, source, source_len, &written, NULL) && written == source_len &&
         WriteFile(file, function, function_len, &written, NULL) && written == function_len &&
         WriteFile(file, profile, profile_len, &written, NULL) && written == profile_len &&
         WriteFile(file, bytecode, bytecode_len, &written, NULL) && written == bytecode_len && CloseHandle(file);
    if (!ok) {
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        DeleteFileA(temp);
        return;
    }
    file = INVALID_HANDLE_VALUE;
    if (!MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temp);
        return;
    }
    Memorize(hash, source, source_len, function, profile, flags, shader);
}

HRESULT WINAPI CompilerHook(const char *source, UINT source_len, const D3DXMACRO *defines, ID3DXInclude *include,
                            const char *function, const char *profile, DWORD flags, ID3DXBuffer **shader,
                            ID3DXBuffer **errors, ID3DXConstantTable **constants)
{
    DWORD compile_flags = g_fast_shader_compile ? flags & ~D3DXSHADER_AVOID_FLOW_CONTROL : flags;
    uint64_t hash = 0;
    DWORD started;
    HRESULT result;

    /* Shader Model 3 supports flow control; avoiding it makes D3DX9_35 unroll large shaders. */
    if (g_shader_cache && !defines && !include && source && source_len && function && profile && shader) {
        char line[64];

        hash = CacheHash(source, source_len, function, profile, compile_flags);
        result = LoadCache(hash, source, source_len, function, profile, compile_flags, shader, errors, constants);
        if (SUCCEEDED(result)) {
            g_cache_hits++;
            if (g_cache_hits == 1 || !(g_cache_hits & 15)) {
                snprintf(line, sizeof line, "shader cache hits: %u", g_cache_hits);
                Log(line);
            }
            return S_OK;
        }
    }
    started = hash ? GetTickCount() : 0;
    if (hash) {
        char line[224];

        snprintf(line, sizeof line, "shader cache miss: %016llx %s/%s flags %08lx source %u bytes",
                 (unsigned long long)hash, function, profile, compile_flags, source_len);
        Log(line);
    }
    result = g_compile35(source, source_len, defines, include, function, profile, compile_flags, shader, errors, constants);
    if (hash) {
        char line[160];

        snprintf(line, sizeof line, "shader cache miss result: %016llx hr %08lx compile %lu ms",
                 (unsigned long long)hash, result, GetTickCount() - started);
        Log(line);
    }
    if (SUCCEEDED(result) && hash && shader && *shader) {
        char line[64];

        SaveCache(hash, source, source_len, function, profile, compile_flags, *shader);
        g_cache_stores++;
        if (g_cache_stores == 1 || !(g_cache_stores & 15)) {
            snprintf(line, sizeof line, "shader cache stores: %u", g_cache_stores);
            Log(line);
        }
    }
    return result;
}

int CompilerReady(void)
{
    return !(g_fast_shader_compile || g_shader_cache) ||
           (Matches(ADDR_COMPILE_VS, (const uint8_t[]){ 0xE8, 0xBE, 0xBC, 0x00, 0x00 }, 5) &&
            Matches(ADDR_COMPILE_PS, (const uint8_t[]){ 0xE8, 0x52, 0xBC, 0x00, 0x00 }, 5));
}

void CompilerInstall(void)
{
    HMODULE d3dx;
    char *slash;
    int ok;

    if (!g_fast_shader_compile && !g_shader_cache)
        return;
    d3dx = GetModuleHandleA("d3dx9_35.dll");
    if (!d3dx) {
        Log("D3DX9_35 not loaded; shader compile patch skipped");
        return;
    }
    g_compile35 = (Compile35Fn)(void *)GetProcAddress(d3dx, "D3DXCompileShader");
    g_create_buffer = (CreateBufferFn)(void *)GetProcAddress(d3dx, "D3DXCreateBuffer");
    g_get_constants = (GetConstantsFn)(void *)GetProcAddress(d3dx, "D3DXGetShaderConstantTable");
    if (!g_compile35 || !g_create_buffer || !g_get_constants) {
        Log("D3DX shader functions not found; shader compile patch skipped");
        return;
    }
    if (g_shader_cache) {
        if (!GetModuleFileNameA(NULL, g_cache_dir, sizeof g_cache_dir)) {
            Log("shader cache path unavailable; cache disabled");
            g_shader_cache = 0;
        }
        slash = g_shader_cache ? strrchr(g_cache_dir, '\\') : NULL;
        if (!slash) {
            Log("shader cache path unavailable; cache disabled");
            g_shader_cache = 0;
        } else {
            strcpy(slash + 1, "ShaderCache");
            CreateDirectoryA(g_cache_dir, NULL);
            PreloadCache();
        }
    }
    ok = PatchCall(ADDR_COMPILE_VS, CompilerHook);
    ok &= PatchCall(ADDR_COMPILE_PS, CompilerHook);
    Log(ok ? "D3DX9_35 flow control and persistent shader cache enabled" : "D3DX compiler patch FAILED");
}
