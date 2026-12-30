/* SPDX-License-Identifier: GPL-3.0-only */
#define __USE_MINGW_ANSI_STDIO 1 /* %zu and %llu work with every msvcrt */
#include "support/log.h"

#include <stdarg.h>
#include <stdio.h>

static FILE *g_log;

void OpenLog(const char *path)
{
    g_log = fopen(path, "w");
}

void Log(const char *format, ...)
{
    char line[1024];
    va_list args;

    if (!g_log)
        return;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    fputs(line, g_log);
    fflush(g_log);
}
