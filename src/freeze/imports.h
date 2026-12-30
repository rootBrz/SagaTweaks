/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void logLine(const char *format, ...);

/* Points module's import at replacement. Returns the original, nullptr if there is no such import. */
void *hookImport(HMODULE module, const char *dllName, const char *functionName, void *replacement);
