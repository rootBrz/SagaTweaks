/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>

/* Stands for a pad that DirectInput does not list. */
constexpr DWORD xbox360Product = 0x028E045E;
constexpr wchar_t xbox360Id[] = L"HID\\VID_045E&PID_028E&IG_00";

extern std::atomic<DWORD> g_xinputPads; /* slots the game has been given */

/* Number of XInput slots up to the last connected one: the game hands them out in order. */
DWORD xinputPads();

bool isXInputProduct(DWORD product);
