/* SPDX-License-Identifier: GPL-3.0-only */
#include "laa.h"

#include "settings.h"
#include "support/common.h"
#include "support/log.h"

#define ATTEMPTED_KEY "LAAPatchAttempted"

/* 0x6E72C2, the start of the C runtime: where SteamStub goes once it has decrypted the code. */
#define GAME_ENTRY 0x002E72C2

#define NEW_SUFFIX ".sagatweaks-new"
#define BACKUP_SUFFIX ".sagatweaks-original"

typedef struct Executable {
    char path[MAX_PATH];
    char new_path[MAX_PATH];
    char backup_path[MAX_PATH];
    char installer_path[MAX_PATH];
    char folder[MAX_PATH];
    LONG headers; /* file offset of the PE headers */
    WORD flags;
    DWORD image_size;
    WORD optional_header_size;
    WORD section_count;
    IMAGE_SECTION_HEADER code;
} Executable;

static int IsLargeAddressAware(const Executable *exe)
{
    return exe->flags & IMAGE_FILE_LARGE_ADDRESS_AWARE;
}

static long FileHeaderAt(const Executable *exe)
{
    return exe->headers + (long)sizeof(DWORD);
}

static long OptionalHeaderAt(const Executable *exe)
{
    return FileHeaderAt(exe) + (long)sizeof(IMAGE_FILE_HEADER);
}

/* --- Reading the executable --- */

static int ReadHeaders(FILE *file, Executable *exe)
{
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS32 nt;

    if (fread(&dos, sizeof dos, 1, file) != 1 || dos.e_magic != IMAGE_DOS_SIGNATURE)
        return 0;
    if (fseek(file, dos.e_lfanew, SEEK_SET) || fread(&nt, sizeof nt, 1, file) != 1)
        return 0;
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
        return 0;
    exe->headers = dos.e_lfanew;
    exe->flags = nt.FileHeader.Characteristics;
    exe->image_size = nt.OptionalHeader.SizeOfImage;
    exe->optional_header_size = nt.FileHeader.SizeOfOptionalHeader;
    exe->section_count = nt.FileHeader.NumberOfSections;
    return 1;
}

static int FindCode(FILE *file, Executable *exe)
{
    IMAGE_SECTION_HEADER *section = &exe->code;
    int i;

    if (fseek(file, OptionalHeaderAt(exe) + exe->optional_header_size, SEEK_SET))
        return 0;
    for (i = 0; i < exe->section_count; i++) {
        if (fread(section, sizeof *section, 1, file) != 1)
            return 0;
        if (!memcmp(section->Name, ".text", 5))
            return (uint64_t)section->VirtualAddress + section->SizeOfRawData <= exe->image_size;
    }
    return 0;
}

static int ReadExecutable(Executable *exe)
{
    FILE *file = fopen(exe->path, "rb");
    int usable;

    if (!file)
        return 0;
    usable = ReadHeaders(file, exe) && !IsLargeAddressAware(exe) && FindCode(file, exe);
    fclose(file);
    return usable;
}

static int MakePaths(Executable *exe)
{
    char *slash = strrchr(exe->path, '\\');
    size_t folder_length;

    if (!slash || strlen(exe->path) + sizeof BACKUP_SUFFIX > MAX_PATH)
        return 0;
    folder_length = (size_t)(slash - exe->path);
    memcpy(exe->folder, exe->path, folder_length);
    exe->folder[folder_length] = 0;
    snprintf(exe->new_path, MAX_PATH, "%s" NEW_SUFFIX, exe->path);
    snprintf(exe->backup_path, MAX_PATH, "%s" BACKUP_SUFFIX, exe->path);
    strcpy(exe->installer_path, exe->path);
    strcpy(exe->installer_path + folder_length + 1, "SagaLAA.exe");
    return 1;
}

/* --- Writing the new one --- */

static int WriteAt(FILE *file, long offset, const void *data, size_t size)
{
    return !fseek(file, offset, SEEK_SET) && fwrite(data, size, 1, file) == 1;
}

/* SteamStub rejects a changed header, so the copy gets the code it has decrypted and starts without the stub. */
static int WriteDecrypted(FILE *file, const Executable *exe)
{
    const uint8_t *image = (const uint8_t *)GetModuleHandleA(NULL);
    WORD flags = exe->flags | IMAGE_FILE_LARGE_ADDRESS_AWARE;
    DWORD entry = GAME_ENTRY;
    long entry_at = OptionalHeaderAt(exe) + (long)offsetof(IMAGE_OPTIONAL_HEADER32, AddressOfEntryPoint);
    long flags_at = FileHeaderAt(exe) + (long)offsetof(IMAGE_FILE_HEADER, Characteristics);

    return WriteAt(file, (long)exe->code.PointerToRawData, image + exe->code.VirtualAddress, exe->code.SizeOfRawData) &&
           WriteAt(file, entry_at, &entry, sizeof entry) && WriteAt(file, flags_at, &flags, sizeof flags);
}

static int WriteNewExecutable(const Executable *exe)
{
    FILE *file;
    int written;

    if (!CopyFileA(exe->path, exe->new_path, FALSE)) {
        Log("LAA: could not create temporary executable\n");
        return 0;
    }
    file = fopen(exe->new_path, "r+b");
    if (!file)
        return 0;
    written = WriteDecrypted(file, exe);
    if (fclose(file))
        written = 0;
    if (!written)
        Log("LAA: could not write decrypted image\n");
    return written;
}

/* --- Installing it --- */

static int FileExists(const char *path)
{
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

static int CanInstall(const Executable *exe)
{
    if (!FileExists(exe->installer_path)) {
        Log("LAA: SagaLAA.exe not found beside game; executable left unchanged\n");
        return 0;
    }
    if (FileExists(exe->backup_path)) {
        Log("LAA: original backup already exists; automatic patch skipped\n");
        return 0;
    }
    return 1;
}

/* It waits for this process to end. */
static int StartInstaller(const Executable *exe)
{
    char command[MAX_PATH * 3 + 80];
    STARTUPINFOA startup = { .cb = sizeof startup };
    PROCESS_INFORMATION process;

    snprintf(command, sizeof command, "\"%s\" --install %lu \"%s\" \"%s\"", exe->installer_path, GetCurrentProcessId(),
             exe->path, exe->new_path);
    if (!CreateProcessA(exe->installer_path, command, NULL, NULL, FALSE, 0, NULL, exe->folder, &startup, &process))
        return 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 1;
}

static int Install(const Executable *exe)
{
    if (!WriteNewExecutable(exe))
        return 0;
    if (!SaveSettingText(ATTEMPTED_KEY, "1")) {
        Log("LAA: cannot record patch attempt; automatic restart skipped\n");
        return 0;
    }
    if (!StartInstaller(exe)) {
        SaveSettingText(ATTEMPTED_KEY, NULL);
        Log("LAA: could not start SagaLAA.exe; executable left unchanged\n");
        return 0;
    }
    return 1;
}

void EnableLargeAddresses(void)
{
    static Executable exe;

    if (ReadSetting(ATTEMPTED_KEY, 0) || !GetModuleFileNameA(NULL, exe.path, sizeof exe.path))
        return;
    if (!ReadExecutable(&exe) || !MakePaths(&exe) || !CanInstall(&exe))
        return;
    if (!Install(&exe)) {
        DeleteFileA(exe.new_path);
        return;
    }
    Log("LAA: decrypted image written; game will close once to install it\n");
    MessageBoxA(NULL,
                "SagaTweaks has prepared the 4 GiB executable. The game will now close to install it. "
                "Start the game again.",
                "SagaTweaks", MB_OK | MB_ICONINFORMATION);
    ExitProcess(0);
}
