/* SPDX-License-Identifier: GPL-3.0-only */
/* Includes the implementation: tests its static functions. Arguments: a shader file, and how many shaders the pack in
 * build/test-cache holds. */
#undef NDEBUG
#include <assert.h>

#include "shaders/cache.c"

#define SOURCE "float4 main() : COLOR { return 1; }"

static ShaderKey TestKey(void)
{
    return MakeShaderKey(SOURCE, sizeof SOURCE - 1, "main", "vs_3_0", 0);
}

static void TestSave(void)
{
    static const uint8_t bytecode[] = { 1, 2, 3, 4, 5 };
    ShaderKey key = TestKey();
    ShaderFile file;
    char path[MAX_PATH];

    SaveShader(&key, bytecode, sizeof bytecode);
    assert(ShaderPath(path, key.hash));
    assert(ReadShaderFile(path, key.hash, &file));
    assert(IsSameKey(&file.key, &key));
    assert(!memcmp(file.bytecode, bytecode, sizeof bytecode));
    free(file.data);
    assert(g_count == 1);
    assert(Find(key.hash, key.source_size));
}

static void TestPack(const char *shader_path, size_t packed)
{
    uint64_t hash = strtoull(strrchr(shader_path, '/') + 1, NULL, 16);
    const Shader *shader;
    ShaderFile file;

    assert(ReadShaderFile(shader_path, hash, &file));
    assert(LoadShaderPack() == packed);
    assert(LoadShaderPack() == 0); /* shaders already in memory are not added twice */
    assert(LoadShaderFiles() == 0);
    assert(g_count == packed + 1);
    shader = Find(hash, file.key.source_size);
    assert(shader && shader->bytecode_size == file.header.bytecode_size);
    assert(!memcmp(shader->bytecode, file.bytecode, shader->bytecode_size));
    free(file.data);
}

static void TestDamagedFile(void)
{
    ShaderKey key = TestKey();
    ShaderFile shader;
    char path[MAX_PATH];
    FILE *file;
    int last;

    assert(ShaderPath(path, key.hash));
    assert(LoadShaderFile(&key));
    file = fopen(path, "r+b");
    assert(file);
    fseek(file, -1, SEEK_END);
    last = fgetc(file);
    fseek(file, -1, SEEK_END);
    fputc(last ^ 0x80, file);
    fclose(file);
    assert(!ReadShaderFile(path, key.hash, &shader));
    assert(!LoadShaderFile(&key));
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    strcpy(g_folder, "build\\test-cache");
    TestSave();
    TestPack(argv[1], strtoul(argv[2], NULL, 10));
    TestDamagedFile();
    puts("shader cache tests passed");
    return 0;
}
