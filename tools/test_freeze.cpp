/* SPDX-License-Identifier: GPL-3.0-only */
#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dinput.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <cstdio>

#include "freeze.h"

extern "C" void Log(const char *msg) { std::puts(msg); }
extern "C" {
int g_fix_device_freezes = 1;
}

static BOOL CALLBACK countDevice(const DIDEVICEINSTANCEA *, LPVOID ref)
{
    ++*static_cast<int *>(ref);
    return DIENUM_CONTINUE;
}

int main()
{
    IDirectInput8A *input = nullptr;
    IWbemLocator *locator = nullptr;
    IWbemServices *services = nullptr;
    IEnumWbemClassObject *devices = nullptr;
    BSTR nameSpace = SysAllocString(L"\\\\.\\root\\cimv2");
    BSTR className = SysAllocString(L"Win32_PNPEntity");
    HRESULT hr;
    int count = 0, cachedCount = 0;

    if (FAILED(CoInitialize(nullptr)) || !FreezeInstall())
        return 1;
    hr = DirectInput8Create(GetModuleHandle(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A,
                            reinterpret_cast<void **>(&input), nullptr);
    if (FAILED(hr) || !input)
        return 2;
    if (FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL, countDevice, &count, DIEDFL_ATTACHEDONLY)) ||
        FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL, countDevice, &cachedCount, DIEDFL_ATTACHEDONLY)) ||
        cachedCount != count)
        return 3;
    Sleep(3000);   /* the background recheck finds the same devices: no rescan */
    if (FreezeTakeRescan())
        return 9;
    hr = CoCreateInstance(__uuidof(WbemLocator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator));
    if (FAILED(hr) || !locator)
        return 4;
    hr = locator->ConnectServer(nameSpace, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services);
    if (FAILED(hr) || !services)
        return 5;
    hr = services->CreateInstanceEnum(className, 0, nullptr, &devices);
    if (FAILED(hr) || !devices)
        return 6;
    for (;;) {
        IWbemClassObject *batch[20] = {};
        ULONG returned = 0;
        hr = devices->Next(1000, 20, batch, &returned);
        for (ULONG i = 0; i < returned; ++i) {
            VARIANT value;
            VariantInit(&value);
            if (FAILED(batch[i]->Get(L"DeviceID", 0, &value, nullptr, nullptr)) || value.vt != VT_BSTR)
                return 7;
            VariantClear(&value);
            batch[i]->Release();
        }
        if (hr == WBEM_S_FALSE)
            break;
        if (FAILED(hr))
            return 8;
    }
    devices->Release();
    services->Release();
    locator->Release();
    input->Release();
    SysFreeString(nameSpace);
    SysFreeString(className);
    CoUninitialize();
    std::printf("freeze fix smoke test passed (%d DirectInput device(s))\n", count);
    return 0;
}
