/* SPDX-License-Identifier: GPL-3.0-only */
/* SteamStub rejects an LAA header while .text is still encrypted. Once the stub
 * has decrypted the process, write clean .text to a copy and set LAA there. */
#include "all.h"
#include <stddef.h>

static int ReadPE(FILE *f, IMAGE_DOS_HEADER *dos, IMAGE_NT_HEADERS32 *nt)
{
    rewind(f);
    return fread(dos, sizeof *dos, 1, f) == 1 && dos->e_magic == IMAGE_DOS_SIGNATURE &&
           !fseek(f, dos->e_lfanew, SEEK_SET) && fread(nt, sizeof *nt, 1, f) == 1 &&
           nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386 &&
           nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC;
}

void LAAFirstRun(void)
{
    char exe[MAX_PATH], helper[MAX_PATH], temp[MAX_PATH], backup[MAX_PATH];
    char command[MAX_PATH * 3 + 80], workdir[MAX_PATH];
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS32 nt;
    IMAGE_SECTION_HEADER text;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    FILE *f;
    int i, found = 0, failed;
    WORD characteristics;
    DWORD entry;
    BYTE *base;

    if (GetPrivateProfileIntA("SagaTweaks", "LAAPatchAttempted", 0, g_ini_path) ||
        !GetModuleFileNameA(NULL, exe, sizeof exe))
        return;
    f = fopen(exe, "rb");
    if (!f)
        return;
    if (!ReadPE(f, &dos, &nt)) {
        fclose(f);
        return;
    }
    if (nt.FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) {
        fclose(f);
        return;
    }
    if (fseek(f, dos.e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader, SEEK_SET)) {
        fclose(f);
        return;
    }
    for (i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        if (fread(&text, sizeof text, 1, f) != 1)
            break;
        if (!memcmp(text.Name, ".text", 5)) {
            found = 1;
            break;
        }
    }
    fclose(f);
    if (!found || (uint64_t)text.VirtualAddress + text.SizeOfRawData > nt.OptionalHeader.SizeOfImage)
        return;

    if (strlen(exe) + sizeof ".sagatweaks-original" > MAX_PATH || !strrchr(exe, '\\'))
        return;
    strcpy(temp, exe);
    strcat(temp, ".sagatweaks-new");
    strcpy(backup, exe);
    strcat(backup, ".sagatweaks-original");
    strcpy(helper, exe);
    strcpy(strrchr(helper, '\\') + 1, "SagaLAA.exe");
    if (GetFileAttributesA(helper) == INVALID_FILE_ATTRIBUTES) {
        Log("LAA: SagaLAA.exe not found beside game; executable left unchanged");
        return;
    }
    if (GetFileAttributesA(backup) != INVALID_FILE_ATTRIBUTES) {
        Log("LAA: original backup already exists; automatic patch skipped");
        return;
    }
    if (!CopyFileA(exe, temp, FALSE)) {
        Log("LAA: could not create temporary executable");
        return;
    }

    f = fopen(temp, "r+b");
    if (!f) {
        DeleteFileA(temp);
        return;
    }
    base = (BYTE *)GetModuleHandleA(NULL);
    entry = 0x002E72C2u; /* 0x6E72C2: WinMain CRT entry of this Steam build */
    characteristics = nt.FileHeader.Characteristics | IMAGE_FILE_LARGE_ADDRESS_AWARE;
    failed = fseek(f, text.PointerToRawData, SEEK_SET) ||
             fwrite(base + text.VirtualAddress, text.SizeOfRawData, 1, f) != 1 ||
             fseek(f, dos.e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) + offsetof(IMAGE_OPTIONAL_HEADER32, AddressOfEntryPoint), SEEK_SET) ||
             fwrite(&entry, sizeof entry, 1, f) != 1 ||
             fseek(f, dos.e_lfanew + 4 + offsetof(IMAGE_FILE_HEADER, Characteristics), SEEK_SET) ||
             fwrite(&characteristics, sizeof characteristics, 1, f) != 1;
    if (fclose(f))
        failed = 1;
    if (failed) {
        Log("LAA: could not write decrypted image");
        DeleteFileA(temp);
        return;
    }

    strcpy(workdir, exe);
    *strrchr(workdir, '\\') = 0;
    snprintf(command, sizeof command, "\"%s\" --install %lu \"%s\" \"%s\"",
             helper, GetCurrentProcessId(), exe, temp);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (!WritePrivateProfileStringA("SagaTweaks", "LAAPatchAttempted", "1", g_ini_path)) {
        Log("LAA: cannot record patch attempt; automatic restart skipped");
        DeleteFileA(temp);
        return;
    }
    if (!CreateProcessA(helper, command, NULL, NULL, FALSE, 0, NULL, workdir, &si, &pi)) {
        WritePrivateProfileStringA("SagaTweaks", "LAAPatchAttempted", NULL, g_ini_path);
        Log("LAA: could not start SagaLAA.exe; executable left unchanged");
        DeleteFileA(temp);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Log("LAA: decrypted image written; game will close once to install it");
    MessageBoxA(NULL, "SagaTweaks has prepared the 4 GiB executable. The game will now close to install it. Start the game again.",
                "SagaTweaks", MB_OK | MB_ICONINFORMATION);
    ExitProcess(0);
}
