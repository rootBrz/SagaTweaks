/* SPDX-License-Identifier: GPL-3.0-only */
#include <string.h>
#include "../src/compiler.c"

void Log(const char *msg) { (void)msg; }
int Matches(uintptr_t addr, const void *bytes, size_t len)
{ (void)addr; (void)bytes; (void)len; return 0; }
int PatchCall(uintptr_t addr, const void *target) { (void)addr; (void)target; return 0; }

typedef struct {
    ID3DXBuffer iface;
    void *data;
    UINT size;
} FakeBuffer;

static void * WINAPI BufferPointer(ID3DXBuffer *self) { return ((FakeBuffer *)self)->data; }
static DWORD WINAPI BufferSize(ID3DXBuffer *self) { return ((FakeBuffer *)self)->size; }

int main(void)
{
    static const char source[] = "float4 main() : COLOR { return 1; }";
    static uint8_t bytecode[] = { 1, 2, 3, 4, 5 };
    ID3DXBufferVtbl vtable;
    FakeBuffer fake;
    CacheEntry entry;
    uint64_t hash;
    char path[MAX_PATH];
    FILE *f;
    int byte;

    strcpy(g_cache_dir, "build\\test-cache");
    CreateDirectoryA(g_cache_dir, NULL);
    memset(&vtable, 0, sizeof vtable);
    vtable.GetBufferPointer = BufferPointer;
    vtable.GetBufferSize = BufferSize;
    memset(&fake, 0, sizeof fake);
    fake.iface.lpVtbl = &vtable;
    fake.data = bytecode;
    fake.size = sizeof bytecode;
    hash = CacheHash(source, sizeof source - 1, "main", "vs_3_0", 0);
    SaveCache(hash, source, sizeof source - 1, "main", "vs_3_0", 0, &fake.iface);
    CachePath(path, sizeof path, hash, 0);
    if (!ReadEntry(path, hash, &entry))
        return 1;
    free(entry.data);

    f = fopen(path, "r+b");
    if (!f)
        return 2;
    fseek(f, -1, SEEK_END);
    byte = fgetc(f);
    fseek(f, -1, SEEK_END);
    fputc(byte ^ 0x80, f);
    fclose(f);
    if (ReadEntry(path, hash, &entry)) {
        free(entry.data);
        return 3;
    }
    puts("shader cache corruption rejection passed");
    return 0;
}
