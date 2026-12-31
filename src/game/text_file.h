/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

typedef struct TextFile {
    uint8_t unknown_0[0x50C];
    char *line;
    uint8_t unknown_510[0x10];
    int column; /* where the next word is read */
} TextFile;
CHECK_FIELD(TextFile, line, 0x50C);
CHECK_FIELD(TextFile, column, 0x520);

/* Returns the length of the line, 0 at the end of the file. */
#define ADDR_READ_LINE 0x004FC5B0
static inline int GameReadLine(TextFile *file) { return CDECL_FN(int, ADDR_READ_LINE, TextFile *)(file); }
