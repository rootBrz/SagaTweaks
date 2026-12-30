/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

#include <memory>
#include <string>
#include <vector>

using DeviceIds = std::vector<std::wstring>;
using CoCreateInstanceFn = HRESULT(WINAPI *)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);

/* Ids of the connected XInput devices, from SetupAPI: fast, but without Steam Input's virtual pads. */
std::shared_ptr<const DeviceIds> readDeviceIdsFromSetupApi();

/* The same from WMI, which takes seconds: it is asked in the background and its last answer is kept. */
void startReadingDeviceIds(CoCreateInstanceFn coCreateInstance);
std::shared_ptr<const DeviceIds> latestDeviceIds(); /* waits for the first answer; nullptr if none came */
bool refreshDeviceIds();                            /* true if they have changed */
