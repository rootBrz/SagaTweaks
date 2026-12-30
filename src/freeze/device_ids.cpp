/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#include "freeze/device_ids.h"

#include <cfgmgr32.h>
#include <oleauto.h>
#include <setupapi.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "freeze/imports.h"

namespace {

bool readXInputIdsFromWmi(CoCreateInstanceFn coCreateInstance, DeviceIds &ids)
{
    using Microsoft::WRL::ComPtr;
    constexpr ULONG batchSize = 20;
    constexpr long nextTimeoutMs = 10000;
    ComPtr<IWbemLocator> locator;
    ComPtr<IWbemServices> services;
    ComPtr<IEnumWbemClassObject> devices;
    BSTR nameSpace = SysAllocString(L"\\\\.\\root\\cimv2");
    BSTR className = SysAllocString(L"Win32_PNPEntity");
    HRESULT hr;

    ids.clear();
    hr = coCreateInstance(__uuidof(WbemLocator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator));
    if (FAILED(hr)) {
        logLine("real WMI: cannot create locator (0x%08lX)", hr);
        SysFreeString(nameSpace);
        SysFreeString(className);
        return false;
    }
    hr = locator->ConnectServer(nameSpace, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services);
    SysFreeString(nameSpace);
    if (FAILED(hr)) {
        logLine("real WMI: cannot connect (0x%08lX)", hr);
        SysFreeString(className);
        return false;
    }
    CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    hr = services->CreateInstanceEnum(className, 0, nullptr, &devices);
    SysFreeString(className);
    if (FAILED(hr)) {
        logLine("real WMI: Win32_PnPEntity query failed (0x%08lX)", hr);
        return false;
    }
    for (;;) {
        IWbemClassObject *batch[batchSize] = {};
        ULONG returned = 0;

        hr = devices->Next(nextTimeoutMs, batchSize, batch, &returned);
        for (ULONG i = 0; i < returned; ++i) {
            VARIANT value;
            VariantInit(&value);
            if (SUCCEEDED(batch[i]->Get(L"DeviceID", 0, &value, nullptr, nullptr)) && value.vt == VT_BSTR &&
                value.bstrVal && wcsstr(value.bstrVal, L"IG_"))
                ids.emplace_back(value.bstrVal);
            VariantClear(&value);
            batch[i]->Release();
        }
        if (hr == WBEM_S_FALSE)
            return true;
        if (hr != WBEM_S_NO_ERROR) {
            logLine("real WMI: enumeration stopped halfway (0x%08lX)", hr);
            return false;
        }
    }
}

class WmiCache {
public:
    WmiCache() { m_firstListReady = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    void startBackgroundRead(CoCreateInstanceFn coCreateInstance)
    {
        m_coCreateInstance = coCreateInstance;
        m_started = true;
        std::thread([this] { readAndStore("first list"); }).detach();
    }
    /* True if the list differs from the one before. */
    bool refresh() { return m_started && readAndStore("refresh"); }
    std::shared_ptr<const DeviceIds> latest()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_ids)
                return m_ids;
        }
        waitForFirstList();
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_ids;
    }

private:
    bool readAndStore(const char *reason)
    {
        std::lock_guard<std::mutex> readLock(m_readMutex);
        HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DeviceIds ids;
        ULONGLONG start = GetTickCount64();
        bool changed;

        if (readXInputIdsFromWmi(m_coCreateInstance, ids))
            logLine("WMI cache: real WMI (%s), %zu XInput device(s) in %llu ms", reason, ids.size(),
                    GetTickCount64() - start);
        else {
            ids = *readDeviceIdsFromSetupApi();
            logLine("WMI cache: real WMI failed, using SetupAPI; Steam Input may be absent (%zu device(s))", ids.size());
        }
        for (const auto &id : ids)
            logLine("  %ls", id.c_str());
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            changed = !m_ids || *m_ids != ids;
            m_ids = std::make_shared<const DeviceIds>(std::move(ids));
        }
        if (m_firstListReady)
            SetEvent(m_firstListReady);
        if (SUCCEEDED(com))
            CoUninitialize();
        return changed;
    }
    void waitForFirstList()
    {
        DWORD index = 0;
        HRESULT hr;
        if (!m_firstListReady)
            return;
        hr = CoWaitForMultipleHandles(0, 15000, 1, &m_firstListReady, &index);
        if (FAILED(hr) && hr != RPC_S_CALLPENDING) {
            logLine("WMI cache: CoWaitForMultipleHandles failed (0x%08lX), plain wait instead", hr);
            WaitForSingleObject(m_firstListReady, 15000);
        }
    }

    CoCreateInstanceFn m_coCreateInstance = nullptr;
    std::atomic<bool> m_started{false};
    std::mutex m_readMutex;
    std::mutex m_mutex;
    HANDLE m_firstListReady = nullptr;
    std::shared_ptr<const DeviceIds> m_ids;
};

WmiCache g_wmiCache;

} // namespace

std::shared_ptr<const DeviceIds> readDeviceIdsFromSetupApi()
{
    auto ids = std::make_shared<DeviceIds>();
    HDEVINFO devices = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    SP_DEVINFO_DATA info{};

    if (devices == INVALID_HANDLE_VALUE)
        return ids;
    info.cbSize = sizeof info;
    for (DWORD index = 0; SetupDiEnumDeviceInfo(devices, index, &info); ++index) {
        wchar_t id[MAX_DEVICE_ID_LEN] = {};
        if (SetupDiGetDeviceInstanceIdW(devices, &info, id, MAX_DEVICE_ID_LEN, nullptr) && wcsstr(id, L"IG_"))
            ids->emplace_back(id);
    }
    SetupDiDestroyDeviceInfoList(devices);
    return ids;
}

void startReadingDeviceIds(CoCreateInstanceFn coCreateInstance) { g_wmiCache.startBackgroundRead(coCreateInstance); }
std::shared_ptr<const DeviceIds> latestDeviceIds() { return g_wmiCache.latest(); }
bool refreshDeviceIds() { return g_wmiCache.refresh(); }
