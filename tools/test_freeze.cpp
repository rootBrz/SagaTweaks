/* SPDX-License-Identifier: GPL-3.0-only */
#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dinput.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <cstdint>
#include <cstdio>

#include "freeze/freeze.h"
#include "settings.h"
#include "support/log.h"

static bool g_padConnected;
static int g_addedPads;

/* XInput with one pad in slot 0 that DirectInput does not list, as with Steam Input. */
static DWORD WINAPI fakeGetState(DWORD slot, void *)
{
    return slot == 0 && g_padConnected ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

static bool replaceGetState()
{
    BYTE *code = reinterpret_cast<BYTE *>(
        reinterpret_cast<void *>(GetProcAddress(LoadLibraryW(L"xinput1_3.dll"), "XInputGetState")));
    DWORD old;

    if (!code || !VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old))
        return false;
    code[0] = 0xE9;
    *reinterpret_cast<int32_t *>(code + 1) = static_cast<int32_t>(reinterpret_cast<BYTE *>(&fakeGetState) - (code + 5));
    return true;
}

static BOOL CALLBACK countDevice(const DIDEVICEINSTANCEA *device, LPVOID ref)
{
    if (device->guidProduct.Data1 == 0x028E045E && device->guidInstance.Data1 == 1)
        ++g_addedPads;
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
    bool addedPadInWmi = false;
    int count = 0, cachedCount = 0;

    OpenLog("build\\test_freeze.log");
    g_settings.fix_device_freezes = 1;
    if (FAILED(CoInitialize(nullptr)) || !replaceGetState() || !FreezeInstall())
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
    if (g_addedPads)
        return 10;
    g_padConnected = true;
    Sleep(3000);   /* found by the poll, without a notification */
    if (!FreezeTakeRescan())
        return 11;
    if (FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL, countDevice, &cachedCount, DIEDFL_ATTACHEDONLY)) || g_addedPads != 1)
        return 12;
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
            addedPadInWmi |= wcsstr(value.bstrVal, L"VID_045E&PID_028E&IG_") != nullptr;
            VariantClear(&value);
            batch[i]->Release();
        }
        if (hr == WBEM_S_FALSE)
            break;
        if (FAILED(hr))
            return 8;
    }
    if (!addedPadInWmi)
        return 13;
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
