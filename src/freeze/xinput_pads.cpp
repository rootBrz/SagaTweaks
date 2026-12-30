/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#include "freeze/xinput_pads.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "freeze/device_ids.h"

std::atomic<DWORD> g_xinputPads{0};

DWORD xinputPads()
{
    using GetStateFn = DWORD(WINAPI *)(DWORD, void *);
    static const GetStateFn getState = [] {
        HMODULE module = LoadLibraryW(L"xinput1_3.dll");
        return module ? reinterpret_cast<GetStateFn>(reinterpret_cast<void *>(GetProcAddress(module, "XInputGetState")))
                      : nullptr;
    }();
    BYTE state[16];

    for (DWORD pads = 4; getState && pads; --pads)
        if (getState(pads - 1, state) == ERROR_SUCCESS)
            return pads;
    return 0;
}

bool isXInputProduct(DWORD product)
{
    const auto ids = latestDeviceIds();
    wchar_t vendor[16];
    wchar_t model[16];

    swprintf(vendor, 16, L"VID_%04X", static_cast<unsigned>(LOWORD(product)));
    swprintf(model, 16, L"PID_%04X", static_cast<unsigned>(HIWORD(product)));
    return product == xbox360Product || (ids && std::any_of(ids->begin(), ids->end(), [&](const std::wstring &id) {
        return id.find(vendor) != std::wstring::npos && id.find(model) != std::wstring::npos;
    }));
}
