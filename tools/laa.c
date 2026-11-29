/* SPDX-License-Identifier: GPL-3.0-only */
/* Wait until the game releases its image, then install the prepared copy. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    char backup[MAX_PATH];
    HANDLE process;
    int installed = 0;

    if (argc != 5 || strcmp(argv[1], "--install")) {
        fprintf(stderr, "SagaLAA.exe is launched by SagaTweaks.asi\n");
        return 2;
    }
    process = OpenProcess(SYNCHRONIZE, FALSE, strtoul(argv[2], NULL, 10));
    if (!process)
        return 1;
    WaitForSingleObject(process, INFINITE);
    CloseHandle(process);

    if (strlen(argv[3]) + sizeof ".sagatweaks-original" <= sizeof backup) {
        sprintf(backup, "%s.sagatweaks-original", argv[3]);
        if (CopyFileA(argv[3], backup, TRUE) &&
            MoveFileExA(argv[4], argv[3], MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            installed = 1;
    }
    if (!installed)
        MessageBoxA(NULL, "SagaTweaks could not install the decrypted 4 GiB executable. The original game is unchanged.",
                    "SagaTweaks", MB_OK | MB_ICONWARNING);
    return installed ? 0 : 1;
}
