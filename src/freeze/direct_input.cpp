/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#include "freeze/direct_input.h"

#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dinput.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "freeze/enum_cache.h"
#include "freeze/imports.h"
#include "freeze/wmi_answers.h"
#include "freeze/xinput_pads.h"

namespace {

/* With Steam Input a pad can be in XInput and WMI while DirectInput lists none, and the game looks only there. */
template <class T>
void addXInputPads(const std::vector<typename T::DeviceInstance> &listed, typename T::EnumCallback callback, LPVOID ref)
{
    const DWORD pads = xinputPads();
    DWORD known = static_cast<DWORD>(std::count_if(listed.begin(), listed.end(), [](const auto &device) {
        return isXInputProduct(device.guidProduct.Data1);
    }));

    g_xinputPads = (std::max)(pads, known);
    logLine("XInput: %lu controller(s), %lu of them listed by DirectInput", pads, known);
    for (; known < pads; ++known) {
        typename T::DeviceInstance device{};
        const char *name = "Controller (XBOX 360 For Windows)";

        device.dwSize = sizeof device;
        device.guidInstance.Data1 = known + 1;
        device.guidProduct.Data1 = xbox360Product;
        device.dwDevType = DI8DEVTYPE_GAMEPAD;
        std::copy(name, name + strlen(name), device.tszInstanceName);
        std::copy(name, name + strlen(name), device.tszProductName);
        logLine("  controller %lu is only in XInput, added", known);
        if (callback(&device, ref) == DIENUM_STOP)
            return;
    }
}

struct AnsiTypes {
    using Interface = IDirectInput8A;
    using Device = IDirectInputDevice8A;
    using DeviceInstance = DIDEVICEINSTANCEA;
    using EnumCallback = LPDIENUMDEVICESCALLBACKA;
    using EnumBySemanticsCallback = LPDIENUMDEVICESBYSEMANTICSCBA;
    using ActionFormat = DIACTIONFORMATA;
    using ConfigureParams = LPDICONFIGUREDEVICESPARAMSA;
    using Text = LPCSTR;
    static const IID &iid() { return IID_IDirectInput8A; }
};
struct WideTypes {
    using Interface = IDirectInput8W;
    using Device = IDirectInputDevice8W;
    using DeviceInstance = DIDEVICEINSTANCEW;
    using EnumCallback = LPDIENUMDEVICESCALLBACKW;
    using EnumBySemanticsCallback = LPDIENUMDEVICESBYSEMANTICSCBW;
    using ActionFormat = DIACTIONFORMATW;
    using ConfigureParams = LPDICONFIGUREDEVICESPARAMSW;
    using Text = LPCWSTR;
    static const IID &iid() { return IID_IDirectInput8W; }
};

template <class T>
class DirectInputProxy final : public T::Interface {
public:
    DirectInputProxy(typename T::Interface *real, EnumCache<T> *cache) : m_real(real), m_cache(cache) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **out) override
    {
        if (!out)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == T::iid()) {
            AddRef();
            *out = this;
            return S_OK;
        }
        return m_real->QueryInterface(riid, out);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return m_real->AddRef(); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG remaining = m_real->Release();
        if (!remaining)
            delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE EnumDevices(DWORD type, typename T::EnumCallback callback, LPVOID ref, DWORD flags) override
    {
        typename EnumCache<T>::Devices cached;
        ULONGLONG start;
        if (!callback)
            return DIERR_INVALIDPARAM;
        start = GetTickCount64();
        if (m_cache && m_cache->lookup(type, flags, cached)) {
            bool stopped = false;
            for (const auto &device : cached)
                if ((stopped = callback(&device, ref) == DIENUM_STOP))
                    break;
            if (type == DI8DEVCLASS_GAMECTRL && !stopped)
                addXInputPads<T>(cached, callback, ref);
            logLine("EnumDevices(type 0x%02X, cached): %zu device(s), %llu ms", type, cached.size(),
                    GetTickCount64() - start);
            return DI_OK;
        }
        EnumCounter counter{};
        counter.gameCallback = callback;
        counter.gameRef = ref;
        HRESULT hr = m_real->EnumDevices(type, &EnumCounter::onDevice, &counter, flags);
        logLine("EnumDevices(type 0x%02X): %d device(s), %llu ms", type, counter.devices, GetTickCount64() - start);
        if (type == DI8DEVCLASS_GAMECTRL && SUCCEEDED(hr) && !counter.stopped)
            addXInputPads<T>(counter.seen, callback, ref);
        if (m_cache && SUCCEEDED(hr) && !counter.stopped) {
            m_cache->store(type, flags, std::move(counter.seen));
            m_cache->recheck();
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE EnumDevicesBySemantics(typename T::Text user, typename T::ActionFormat *format,
                                                     typename T::EnumBySemanticsCallback callback, LPVOID ref,
                                                     DWORD flags) override
    {
        return m_real->EnumDevicesBySemantics(user, format, callback, ref, flags);
    }
    HRESULT STDMETHODCALLTYPE CreateDevice(REFGUID guid, typename T::Device **device, LPUNKNOWN outer) override
    { return m_real->CreateDevice(guid, device, outer); }
    HRESULT STDMETHODCALLTYPE GetDeviceStatus(REFGUID guid) override { return m_real->GetDeviceStatus(guid); }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND owner, DWORD flags) override { return m_real->RunControlPanel(owner, flags); }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE instance, DWORD version) override { return m_real->Initialize(instance, version); }
    HRESULT STDMETHODCALLTYPE FindDevice(REFGUID classGuid, typename T::Text name, LPGUID instanceGuid) override
    { return m_real->FindDevice(classGuid, name, instanceGuid); }
    HRESULT STDMETHODCALLTYPE ConfigureDevices(LPDICONFIGUREDEVICESCALLBACK callback, typename T::ConfigureParams params,
                                               DWORD flags, LPVOID ref) override
    { return m_real->ConfigureDevices(callback, params, flags, ref); }

private:
    struct EnumCounter {
        typename T::EnumCallback gameCallback;
        LPVOID gameRef;
        int devices = 0;
        bool stopped = false;
        typename EnumCache<T>::Devices seen;
        static BOOL CALLBACK onDevice(const typename T::DeviceInstance *device, LPVOID ref)
        {
            EnumCounter *self = static_cast<EnumCounter *>(ref);
            ++self->devices;
            self->seen.push_back(*device);
            /* The game takes only controllers of type 0x14 and 0x15. */
            if (GET_DIDEVICE_TYPE(device->dwDevType) > DI8DEVTYPE_KEYBOARD)
                logLine("  controller: type 0x%02lX, product %08lX", GET_DIDEVICE_TYPE(device->dwDevType),
                        device->guidProduct.Data1);
            BOOL next = self->gameCallback(device, self->gameRef);
            if (next == DIENUM_STOP)
                self->stopped = true;
            return next;
        }
    };

    typename T::Interface *m_real;
    EnumCache<T> *m_cache;
};

using DirectInput8CreateFn = HRESULT(WINAPI *)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);

DirectInput8CreateFn realDirectInput8Create()
{
    static DirectInput8CreateFn real = [] {
        wchar_t systemDir[MAX_PATH] = {};
        UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
        std::wstring path = std::wstring(systemDir, length) + L"\\dinput8.dll";
        HMODULE module = LoadLibraryW(path.c_str());
        if (!module) {
            logLine("could not load real %ls (error %lu)", path.c_str(), GetLastError());
            return static_cast<DirectInput8CreateFn>(nullptr);
        }
        union {
            FARPROC raw;
            DirectInput8CreateFn typed;
        } address;
        address.raw = GetProcAddress(module, "DirectInput8Create");
        return address.typed;
    }();
    return real;
}

template <class T>
EnumCache<T> *enumCache(HINSTANCE instance, DWORD version)
{
    static EnumCache<T> *cache = [&] {
        void *refresher = nullptr;
        DirectInput8CreateFn real = realDirectInput8Create();
        if (!real || FAILED(real(instance, version, T::iid(), &refresher, nullptr))) {
            logLine("enum cache: could not create DirectInput object, NOT caching");
            return static_cast<EnumCache<T> *>(nullptr);
        }
        return new EnumCache<T>(static_cast<typename T::Interface *>(refresher));
    }();
    return cache;
}

HRESULT WINAPI directInput8Create(HINSTANCE instance, DWORD version, REFIID riid, LPVOID *out, LPUNKNOWN outer)
{
    DirectInput8CreateFn real = realDirectInput8Create();
    static std::once_flag shortcutInstalled;
    HRESULT hr;

    std::call_once(shortcutInstalled, installWmiShortcut);
    if (!real)
        return E_FAIL;
    hr = real(instance, version, riid, out, outer);
    if (FAILED(hr) || !out || !*out)
        return hr;
    if (riid == IID_IDirectInput8A)
        *out = static_cast<IDirectInput8A *>(new DirectInputProxy<AnsiTypes>(
            static_cast<IDirectInput8A *>(*out), enumCache<AnsiTypes>(instance, version)));
    else if (riid == IID_IDirectInput8W)
        *out = static_cast<IDirectInput8W *>(new DirectInputProxy<WideTypes>(
            static_cast<IDirectInput8W *>(*out), enumCache<WideTypes>(instance, version)));
    else
        logLine("DirectInput8Create: unknown interface passed through");
    return hr;
}

} // namespace

bool installDirectInputHook()
{
    if (!hookImport(GetModuleHandleW(nullptr), "dinput8.dll", "DirectInput8Create",
                    reinterpret_cast<void *>(&directInput8Create))) {
        logLine("DirectInput8Create import not found, NOT installed");
        return false;
    }
    logLine("DirectInput8Create hook installed");
    return true;
}
