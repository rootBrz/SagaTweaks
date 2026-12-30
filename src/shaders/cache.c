/* SPDX-License-Identifier: GPL-3.0-only */
#include "shaders/shaders.h"

#include "support/log.h"

/* ===== Memory cache ===== */

static Shader *g_shaders;
static size_t g_count;
static size_t g_capacity;
static SRWLOCK g_lock = SRWLOCK_INIT; /* the preload adds shaders while the game compiles */

static const Shader *Find(uint64_t hash, uint32_t source_size)
{
    size_t i;

    for (i = 0; i < g_count; i++)
        if (g_shaders[i].hash == hash && g_shaders[i].source_size == source_size)
            return &g_shaders[i];
    return NULL;
}

int FindShader(uint64_t hash, uint32_t source_size, Shader *found)
{
    const Shader *shader;

    AcquireSRWLockShared(&g_lock);
    shader = Find(hash, source_size);
    if (shader)
        *found = *shader;
    ReleaseSRWLockShared(&g_lock);
    return shader != NULL;
}

int HasShader(uint64_t hash)
{
    int found = 0;
    size_t i;

    AcquireSRWLockShared(&g_lock);
    for (i = 0; i < g_count && !found; i++)
        found = g_shaders[i].hash == hash;
    ReleaseSRWLockShared(&g_lock);
    return found;
}

static int MakeRoom(void)
{
    size_t capacity = g_capacity ? g_capacity * 2 : 128;
    Shader *shaders;

    if (g_count < g_capacity)
        return 1;
    shaders = realloc(g_shaders, capacity * sizeof *shaders);
    if (!shaders)
        return 0;
    g_shaders = shaders;
    g_capacity = capacity;
    return 1;
}

int AddShader(Shader shader)
{
    int added;

    AcquireSRWLockExclusive(&g_lock);
    added = !Find(shader.hash, shader.source_size) && MakeRoom();
    if (added)
        g_shaders[g_count++] = shader;
    ReleaseSRWLockExclusive(&g_lock);
    return added;
}

int AddShaderCopy(Shader shader)
{
    uint8_t *copy = malloc(shader.bytecode_size);

    if (!copy)
        return 0;
    memcpy(copy, shader.bytecode, shader.bytecode_size);
    shader.bytecode = copy;
    if (AddShader(shader))
        return 1;
    free(copy);
    return 0;
}

/* ===== Cache files ===== */

#define FILE_MAGIC "SAGASH02"
#define MAX_FILE_SIZE (4u * 1024u * 1024u)
#define PACK_MAGIC "SAGAPK01"
#define MAX_PACK_SIZE (256u * 1024u * 1024u)
#define MAGIC_SIZE 8

#define HASH_START 1469598103934665603ULL
#define HASH_PRIME 1099511628211ULL

/* <hash>.bin: this, then source, function, profile and bytecode. */
typedef struct FileHeader {
    char magic[MAGIC_SIZE];
    uint32_t source_size;
    uint32_t function_size;
    uint32_t profile_size;
    uint32_t flags;
    uint32_t bytecode_size;
    uint32_t check_low; /* hash of everything behind the header */
    uint32_t check_high;
} FileHeader;
CHECK_SIZE(FileHeader, 36);

/* shaders.pack: the magic, then these, each followed by its bytecode (tools/pack_shaders.py). */
typedef struct PackRecord {
    uint64_t hash;
    uint64_t check; /* hash of the bytecode */
    uint32_t source_size;
    uint32_t bytecode_size;
} PackRecord;
CHECK_SIZE(PackRecord, 24);

typedef struct ShaderFile {
    FileHeader header;
    uint8_t *data;
    ShaderKey key;
    const uint8_t *bytecode;
} ShaderFile;

static char g_folder[MAX_PATH];

/* --- Hashes --- */

static uint64_t Hash(uint64_t hash, const void *data, size_t size)
{
    const uint8_t *byte = data;

    while (size--) {
        hash ^= *byte++;
        hash *= HASH_PRIME;
    }
    return hash;
}

static uint64_t HashParts(uint64_t hash, const ShaderKey *key)
{
    hash = Hash(hash, key->source, key->source_size);
    hash = Hash(hash, key->function, key->function_size);
    return Hash(hash, key->profile, key->profile_size);
}

static uint64_t KeyHash(const ShaderKey *key)
{
    uint64_t hash = HASH_START;

    hash = Hash(hash, &key->source_size, sizeof key->source_size);
    hash = Hash(hash, &key->function_size, sizeof key->function_size);
    hash = Hash(hash, &key->profile_size, sizeof key->profile_size);
    hash = Hash(hash, &key->flags, sizeof key->flags);
    return HashParts(hash, key);
}

ShaderKey MakeShaderKey(const char *source, uint32_t source_size, const char *function, const char *profile,
                        uint32_t flags)
{
    ShaderKey key = {
        .source = source,
        .source_size = source_size,
        .function = function,
        .function_size = (uint32_t)strlen(function),
        .profile = profile,
        .profile_size = (uint32_t)strlen(profile),
        .flags = flags,
    };

    key.hash = KeyHash(&key);
    return key;
}

static int IsSameKey(const ShaderKey *first, const ShaderKey *second)
{
    if (first->hash != second->hash || first->flags != second->flags)
        return 0;
    if (first->source_size != second->source_size || first->function_size != second->function_size ||
        first->profile_size != second->profile_size)
        return 0;
    return !memcmp(first->source, second->source, first->source_size) &&
           !memcmp(first->function, second->function, first->function_size) &&
           !memcmp(first->profile, second->profile, first->profile_size);
}

/* --- Paths --- */

int OpenCacheFolder(void)
{
    char *slash = NULL;

    if (GetModuleFileNameA(NULL, g_folder, sizeof g_folder))
        slash = strrchr(g_folder, '\\');
    if (!slash)
        return 0;
    strcpy(slash + 1, "ShaderCache");
    CreateDirectoryA(g_folder, NULL);
    return 1;
}

static int PathInFolder(char path[MAX_PATH], const char *name)
{
    return snprintf(path, MAX_PATH, "%s\\%s", g_folder, name) < MAX_PATH;
}

static int ShaderPath(char path[MAX_PATH], uint64_t hash)
{
    return snprintf(path, MAX_PATH, "%s\\%08x%08x.bin", g_folder, (unsigned)(hash >> 32), (unsigned)hash) < MAX_PATH;
}

static int TemporaryPath(char path[MAX_PATH], uint64_t hash)
{
    return snprintf(path, MAX_PATH, "%s\\%08x%08x-%lu.tmp", g_folder, (unsigned)(hash >> 32), (unsigned)hash,
                    GetCurrentThreadId()) < MAX_PATH;
}

/* --- Reading --- */

static int ReadExactly(HANDLE file, void *data, DWORD size)
{
    DWORD read;

    return ReadFile(file, data, size, &read, NULL) && read == size;
}

static uint64_t DataSize(const FileHeader *header)
{
    return (uint64_t)header->source_size + header->function_size + header->profile_size + header->bytecode_size;
}

static int ReadHeader(HANDLE file, FileHeader *header)
{
    DWORD size = GetFileSize(file, NULL);

    if (size < sizeof *header || size > MAX_FILE_SIZE)
        return 0;
    if (!ReadExactly(file, header, sizeof *header) || memcmp(header->magic, FILE_MAGIC, MAGIC_SIZE))
        return 0;
    return header->bytecode_size && DataSize(header) == size - sizeof *header;
}

static void LocateParts(ShaderFile *shader)
{
    const FileHeader *header = &shader->header;
    ShaderKey *key = &shader->key;

    key->source = (const char *)shader->data;
    key->source_size = header->source_size;
    key->function = key->source + key->source_size;
    key->function_size = header->function_size;
    key->profile = key->function + key->function_size;
    key->profile_size = header->profile_size;
    key->flags = header->flags;
    key->hash = KeyHash(key);
    shader->bytecode = (const uint8_t *)key->profile + key->profile_size;
}

static int IsIntact(const ShaderFile *shader)
{
    uint64_t check = Hash(HASH_START, shader->data, (size_t)DataSize(&shader->header));

    return shader->header.check_low == (uint32_t)check && shader->header.check_high == (uint32_t)(check >> 32);
}

static int ReadShaderData(HANDLE file, uint64_t hash, ShaderFile *shader)
{
    DWORD size = (DWORD)DataSize(&shader->header);

    shader->data = malloc(size);
    if (shader->data && ReadExactly(file, shader->data, size)) {
        LocateParts(shader);
        if (shader->key.hash == hash && IsIntact(shader))
            return 1;
    }
    free(shader->data);
    shader->data = NULL;
    return 0;
}

/* On success the caller frees shader->data. */
static int ReadShaderFile(const char *path, uint64_t hash, ShaderFile *shader)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    int read;

    memset(shader, 0, sizeof *shader);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    read = ReadHeader(file, &shader->header) && ReadShaderData(file, hash, shader);
    CloseHandle(file);
    return read;
}

static int AddFromFile(const ShaderFile *shader)
{
    return AddShaderCopy((Shader){
        .hash = shader->key.hash,
        .source_size = shader->key.source_size,
        .bytecode_size = shader->header.bytecode_size,
        .bytecode = shader->bytecode,
    });
}

int LoadShaderFile(const ShaderKey *key)
{
    char path[MAX_PATH];
    ShaderFile shader;
    int matches;

    if (!ShaderPath(path, key->hash) || !ReadShaderFile(path, key->hash, &shader))
        return 0;
    matches = IsSameKey(&shader.key, key);
    if (matches)
        AddFromFile(&shader);
    free(shader.data);
    return matches;
}

/* Files of older versions that are in the pack as well are not opened. */
static int LoadFoundFile(const WIN32_FIND_DATAA *found)
{
    uint64_t hash = strtoull(found->cFileName, NULL, 16);
    char path[MAX_PATH];
    ShaderFile shader;
    int added;

    if ((found->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !hash || !PathInFolder(path, found->cFileName))
        return 0;
    if (HasShader(hash) || !ReadShaderFile(path, hash, &shader))
        return 0;
    added = AddFromFile(&shader);
    free(shader.data);
    return added;
}

unsigned LoadShaderFiles(void)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA found;
    HANDLE search;
    unsigned count = 0;

    if (!PathInFolder(pattern, "*.bin"))
        return 0;
    search = FindFirstFileA(pattern, &found);
    if (search == INVALID_HANDLE_VALUE)
        return 0;
    do {
        count += LoadFoundFile(&found);
    } while (FindNextFileA(search, &found));
    FindClose(search);
    return count;
}

/* --- The pack --- */

static uint8_t *ReadPack(HANDLE file, DWORD size)
{
    uint8_t *data;

    if (size <= MAGIC_SIZE || size > MAX_PACK_SIZE)
        return NULL;
    data = malloc(size);
    if (data && ReadExactly(file, data, size) && !memcmp(data, PACK_MAGIC, MAGIC_SIZE))
        return data;
    free(data);
    return NULL;
}

/* The shaders point into data. */
static unsigned AddPackedShaders(const uint8_t *data, DWORD size)
{
    size_t position = MAGIC_SIZE;
    unsigned count = 0;

    while (size - position >= sizeof(PackRecord)) {
        const uint8_t *bytecode;
        PackRecord record;

        memcpy(&record, data + position, sizeof record);
        position += sizeof record;
        if (!record.bytecode_size || record.bytecode_size > size - position)
            break;
        bytecode = data + position;
        if (Hash(HASH_START, bytecode, record.bytecode_size) == record.check)
            count += AddShader((Shader){ record.hash, record.source_size, record.bytecode_size, bytecode });
        position += record.bytecode_size;
    }
    return count;
}

unsigned LoadShaderPack(void)
{
    char path[MAX_PATH];
    HANDLE file;
    DWORD size;
    uint8_t *data;

    if (!PathInFolder(path, "shaders.pack"))
        return 0;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    size = GetFileSize(file, NULL);
    data = ReadPack(file, size);
    CloseHandle(file);
    if (!data) {
        Log("shader pack unreadable\n");
        return 0;
    }
    return AddPackedShaders(data, size);
}

/* --- Writing --- */

static FileHeader MakeHeader(const ShaderKey *key, const void *bytecode, uint32_t bytecode_size)
{
    uint64_t check = Hash(HashParts(HASH_START, key), bytecode, bytecode_size);
    FileHeader header = {
        .source_size = key->source_size,
        .function_size = key->function_size,
        .profile_size = key->profile_size,
        .flags = key->flags,
        .bytecode_size = bytecode_size,
        .check_low = (uint32_t)check,
        .check_high = (uint32_t)(check >> 32),
    };

    memcpy(header.magic, FILE_MAGIC, MAGIC_SIZE);
    return header;
}

static int WriteExactly(HANDLE file, const void *data, DWORD size)
{
    DWORD written;

    return WriteFile(file, data, size, &written, NULL) && written == size;
}

static int WriteShaderFile(const char *path, const FileHeader *header, const ShaderKey *key, const void *bytecode)
{
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    int written;

    if (file == INVALID_HANDLE_VALUE)
        return 0;
    written = WriteExactly(file, header, sizeof *header) && WriteExactly(file, key->source, key->source_size) &&
              WriteExactly(file, key->function, key->function_size) &&
              WriteExactly(file, key->profile, key->profile_size) &&
              WriteExactly(file, bytecode, header->bytecode_size);
    return CloseHandle(file) && written;
}

void SaveShader(const ShaderKey *key, const void *bytecode, uint32_t bytecode_size)
{
    FileHeader header;
    char path[MAX_PATH];
    char temporary[MAX_PATH];

    if (!bytecode || !bytecode_size || !ShaderPath(path, key->hash) || !TemporaryPath(temporary, key->hash))
        return;
    header = MakeHeader(key, bytecode, bytecode_size);
    if (sizeof header + DataSize(&header) > MAX_FILE_SIZE)
        return;
    if (!WriteShaderFile(temporary, &header, key, bytecode) ||
        !MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temporary);
        return;
    }
    AddShaderCopy((Shader){ key->hash, key->source_size, bytecode_size, bytecode });
}
