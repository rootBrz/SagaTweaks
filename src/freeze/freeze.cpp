/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <dinput.h>
#include <objbase.h>
#include <oleauto.h>
#include <setupapi.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../freeze.h"

extern "C" void Log(const char *msg);
extern "C" int g_fix_device_freezes;

namespace {

using DeviceIds = std::vector<std::wstring>;
using CoCreateInstanceFn = HRESULT(WINAPI *)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);

void logLine(const char *format, ...)
{
    char message[512], line[544];
    va_list args;

    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    snprintf(line, sizeof line, "freeze fix: %s", message);
    Log(line);
}

void *hookImport(HMODULE module, const char *dllName, const char *functionName, void *replacement)
{
    BYTE *base = reinterpret_cast<BYTE *>(module);
    const IMAGE_DOS_HEADER *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    const IMAGE_NT_HEADERS *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY &imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

    if (!imports.VirtualAddress)
        return nullptr;
    for (IMAGE_IMPORT_DESCRIPTOR *dll = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress);
         dll->Name; ++dll) {
        if (_stricmp(reinterpret_cast<const char *>(base + dll->Name), dllName))
            continue;
        if (!dll->OriginalFirstThunk)
            return nullptr;
        IMAGE_THUNK_DATA *name = reinterpret_cast<IMAGE_THUNK_DATA *>(base + dll->OriginalFirstThunk);
        IMAGE_THUNK_DATA *address = reinterpret_cast<IMAGE_THUNK_DATA *>(base + dll->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++address) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                continue;
            const IMAGE_IMPORT_BY_NAME *byName =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + name->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char *>(byName->Name), functionName))
                continue;
            void *original = reinterpret_cast<void *>(address->u1.Function);
            DWORD oldProtection = 0;
            if (!VirtualProtect(&address->u1.Function, sizeof address->u1.Function, PAGE_READWRITE, &oldProtection))
                return nullptr;
            address->u1.Function = reinterpret_cast<decltype(address->u1.Function)>(replacement);
            VirtualProtect(&address->u1.Function, sizeof address->u1.Function, oldProtection, &oldProtection);
            return original;
        }
    }
    return nullptr;
}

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

std::shared_ptr<const DeviceIds> readXInputDeviceIds()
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

template <class Interface>
class ComObject : public Interface {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **out) override
    {
        if (!out)
            return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(Interface)) {
            AddRef();
            *out = static_cast<Interface *>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_references; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG remaining = --m_references;
        if (!remaining)
            delete this;
        return remaining;
    }

protected:
    virtual ~ComObject() = default;

private:
    std::atomic<ULONG> m_references{1};
};

class FakeDevice final : public ComObject<IWbemClassObject> {
public:
    explicit FakeDevice(std::wstring deviceId) : m_deviceId(std::move(deviceId)) {}
    HRESULT STDMETHODCALLTYPE Get(LPCWSTR name, long, VARIANT *value, CIMTYPE *type, long *flavor) override
    {
        if (!name || _wcsicmp(name, L"DeviceID"))
            return WBEM_E_NOT_FOUND;
        if (value) {
            value->vt = VT_BSTR;
            value->bstrVal = SysAllocString(m_deviceId.c_str());
        }
        if (type)
            *type = CIM_STRING;
        if (flavor)
            *flavor = WBEM_FLAVOR_ORIGIN_LOCAL;
        return WBEM_S_NO_ERROR;
    }
    HRESULT STDMETHODCALLTYPE GetQualifierSet(IWbemQualifierSet **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE Put(LPCWSTR, long, VARIANT *, CIMTYPE) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE Delete(LPCWSTR) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetNames(LPCWSTR, long, VARIANT *, SAFEARRAY **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE BeginEnumeration(long) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE Next(long, BSTR *, VARIANT *, CIMTYPE *, long *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE EndEnumeration() override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetPropertyQualifierSet(LPCWSTR, IWbemQualifierSet **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE Clone(IWbemClassObject **copy) override
    {
        if (!copy)
            return WBEM_E_INVALID_PARAMETER;
        *copy = new FakeDevice(m_deviceId);
        return WBEM_S_NO_ERROR;
    }
    HRESULT STDMETHODCALLTYPE GetObjectText(long, BSTR *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE SpawnDerivedClass(long, IWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE SpawnInstance(long, IWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE CompareTo(long, IWbemClassObject *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetPropertyOrigin(LPCWSTR, BSTR *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE InheritsFrom(LPCWSTR) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetMethod(LPCWSTR, long, IWbemClassObject **, IWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE PutMethod(LPCWSTR, long, IWbemClassObject *, IWbemClassObject *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE DeleteMethod(LPCWSTR) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE BeginMethodEnumeration(long) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE NextMethod(long, BSTR *, IWbemClassObject **, IWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE EndMethodEnumeration() override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetMethodQualifierSet(LPCWSTR, IWbemQualifierSet **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetMethodOrigin(LPCWSTR, BSTR *) override { return WBEM_E_NOT_SUPPORTED; }

private:
    std::wstring m_deviceId;
};

class FakeDeviceEnum final : public ComObject<IEnumWbemClassObject> {
public:
    FakeDeviceEnum(std::shared_ptr<const DeviceIds> ids, size_t position)
        : m_ids(std::move(ids)), m_position(position) {}
    HRESULT STDMETHODCALLTYPE Next(long, ULONG count, IWbemClassObject **objects, ULONG *returned) override
    {
        if (!objects || !returned)
            return WBEM_E_INVALID_PARAMETER;
        ULONG given = 0;
        while (given < count && m_position < m_ids->size())
            objects[given++] = new FakeDevice((*m_ids)[m_position++]);
        *returned = given;
        return given == count ? WBEM_S_NO_ERROR : WBEM_S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override { m_position = 0; return WBEM_S_NO_ERROR; }
    HRESULT STDMETHODCALLTYPE Skip(long, ULONG count) override
    {
        m_position = (std::min)(m_position + static_cast<size_t>(count), m_ids->size());
        return m_position < m_ids->size() ? WBEM_S_NO_ERROR : WBEM_S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumWbemClassObject **copy) override
    {
        if (!copy)
            return WBEM_E_INVALID_PARAMETER;
        *copy = new FakeDeviceEnum(m_ids, m_position);
        return WBEM_S_NO_ERROR;
    }
    HRESULT STDMETHODCALLTYPE NextAsync(ULONG, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }

private:
    std::shared_ptr<const DeviceIds> m_ids;
    size_t m_position;
};

CoCreateInstanceFn g_realCoCreateInstance;
bool g_useRealWmi = true;

class WmiCache {
public:
    WmiCache() { m_firstListReady = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    void startBackgroundRead()
    {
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

        if (readXInputIdsFromWmi(g_realCoCreateInstance, ids))
            logLine("WMI cache: real WMI (%s), %zu XInput device(s) in %llu ms", reason, ids.size(),
                    GetTickCount64() - start);
        else {
            ids = *readXInputDeviceIds();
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

    std::atomic<bool> m_started{false};
    std::mutex m_readMutex;
    std::mutex m_mutex;
    HANDLE m_firstListReady = nullptr;
    std::shared_ptr<const DeviceIds> m_ids;
};

WmiCache g_wmiCache;
std::atomic<bool> g_firstAnswerLogged{false};

class FakeWbemServices final : public ComObject<IWbemServices> {
public:
    HRESULT STDMETHODCALLTYPE CreateInstanceEnum(const BSTR className, long, IWbemContext *,
                                                 IEnumWbemClassObject **result) override
    {
        if (!result)
            return WBEM_E_INVALID_PARAMETER;
        *result = nullptr;
        if (!className || _wcsicmp(className, L"Win32_PNPEntity")) {
            logLine("WMI shortcut: unexpected class %ls", className ? className : L"(null)");
            return WBEM_E_NOT_SUPPORTED;
        }
        *result = answerWithXInputDevices("CreateInstanceEnum");
        return WBEM_S_NO_ERROR;
    }
    HRESULT STDMETHODCALLTYPE ExecQuery(const BSTR language, const BSTR query, long, IWbemContext *,
                                        IEnumWbemClassObject **result) override
    {
        if (!result)
            return WBEM_E_INVALID_PARAMETER;
        *result = nullptr;
        if (!language || !query || _wcsicmp(language, L"WQL") ||
            _wcsicmp(query, L"SELECT DeviceID FROM Win32_PNPEntity")) {
            logLine("WMI shortcut: unexpected query %ls", query ? query : L"(null)");
            return WBEM_E_NOT_SUPPORTED;
        }
        *result = answerWithXInputDevices("ExecQuery");
        return WBEM_S_NO_ERROR;
    }

    HRESULT STDMETHODCALLTYPE OpenNamespace(const BSTR, long, IWbemContext *, IWbemServices **, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE CancelAsyncCall(IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE QueryObjectSink(long, IWbemObjectSink **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetObject(const BSTR, long, IWbemContext *, IWbemClassObject **, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetObjectAsync(const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE PutClass(IWbemClassObject *, long, IWbemContext *, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE PutClassAsync(IWbemClassObject *, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE DeleteClass(const BSTR, long, IWbemContext *, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE DeleteClassAsync(const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE CreateClassEnum(const BSTR, long, IWbemContext *, IEnumWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE CreateClassEnumAsync(const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE PutInstance(IWbemClassObject *, long, IWbemContext *, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE PutInstanceAsync(IWbemClassObject *, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE DeleteInstance(const BSTR, long, IWbemContext *, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE DeleteInstanceAsync(const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE CreateInstanceEnumAsync(const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE ExecQueryAsync(const BSTR, const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE ExecNotificationQuery(const BSTR, const BSTR, long, IWbemContext *, IEnumWbemClassObject **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE ExecNotificationQueryAsync(const BSTR, const BSTR, long, IWbemContext *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE ExecMethod(const BSTR, const BSTR, long, IWbemContext *, IWbemClassObject *, IWbemClassObject **, IWbemCallResult **) override { return WBEM_E_NOT_SUPPORTED; }
    HRESULT STDMETHODCALLTYPE ExecMethodAsync(const BSTR, const BSTR, long, IWbemContext *, IWbemClassObject *, IWbemObjectSink *) override { return WBEM_E_NOT_SUPPORTED; }

private:
    static IEnumWbemClassObject *answerWithXInputDevices(const char *askedWith)
    {
        ULONGLONG start = GetTickCount64();
        std::shared_ptr<const DeviceIds> ids = g_useRealWmi ? g_wmiCache.latest() : readXInputDeviceIds();
        if (!ids) {
            ids = readXInputDeviceIds();
            logLine("WMI shortcut: real WMI timed out, answered from SetupAPI");
        }
        if (!g_firstAnswerLogged.exchange(true))
            logLine("WMI shortcut: first answer (%s), %zu XInput device(s), game waited %llu ms",
                    askedWith, ids->size(), GetTickCount64() - start);
        return new FakeDeviceEnum(std::move(ids), 0);
    }
};

class FakeWbemLocator final : public ComObject<IWbemLocator> {
public:
    HRESULT STDMETHODCALLTYPE ConnectServer(const BSTR, const BSTR, const BSTR, const BSTR, long, const BSTR,
                                            IWbemContext *, IWbemServices **services) override
    {
        if (!services)
            return WBEM_E_INVALID_PARAMETER;
        *services = new FakeWbemServices();
        return WBEM_S_NO_ERROR;
    }
};

HRESULT WINAPI shortcutCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID riid, LPVOID *out)
{
    if (clsid != __uuidof(WbemLocator))
        return g_realCoCreateInstance(clsid, outer, context, riid, out);
    if (!out)
        return E_POINTER;
    FakeWbemLocator *locator = new FakeWbemLocator();
    HRESULT hr = locator->QueryInterface(riid, out);
    locator->Release();
    return hr;
}

bool installWmiShortcut(bool useRealWmi)
{
    void *original = hookImport(GetModuleHandleW(nullptr), "ole32.dll", "CoCreateInstance",
                                reinterpret_cast<void *>(&shortcutCoCreateInstance));
    if (!original) {
        logLine("WMI shortcut: CoCreateInstance not found, NOT installed");
        return false;
    }
    g_realCoCreateInstance = reinterpret_cast<CoCreateInstanceFn>(original);
    g_useRealWmi = useRealWmi;
    logLine("WMI shortcut installed");
    if (useRealWmi)
        g_wmiCache.startBackgroundRead();
    return true;
}

bool refreshXInputDeviceList() { return g_wmiCache.refresh(); }

std::atomic<bool> g_rescanNeeded{false};

template <class T>
class EnumCache {
public:
    using Devices = std::vector<typename T::DeviceInstance>;

    explicit EnumCache(typename T::Interface *refresher) : m_refresher(refresher)
    {
        m_wakeUp = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!watchHidChanges())
            m_waitMs = 30000;
        std::thread([this] { refreshLoop(); }).detach();
    }
    bool lookup(DWORD devType, DWORD flags, Devices &out)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto found = m_lists.find(key(devType, flags));
        if (found == m_lists.end())
            return false;
        out = found->second;
        return true;
    }
    /* True if the list differs from the one before. */
    bool store(DWORD devType, DWORD flags, Devices devices)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        Devices &list = m_lists[key(devType, flags)];
        bool changed = !std::equal(list.begin(), list.end(), devices.begin(), devices.end(),
                                   [](const auto &a, const auto &b) { return a.guidInstance == b.guidInstance; });
        list = std::move(devices);
        return changed;
    }
    /* A device can arrive while the game's first, slow enumeration runs: its list is checked once more in the background. */
    void recheck() { SetEvent(m_wakeUp); }

private:
    static uint64_t key(DWORD type, DWORD flags) { return (static_cast<uint64_t>(type) << 32) | flags; }
    static DWORD typeOf(uint64_t key) { return static_cast<DWORD>(key >> 32); }
    static DWORD flagsOf(uint64_t key) { return static_cast<DWORD>(key); }
    static BOOL CALLBACK collect(const typename T::DeviceInstance *device, LPVOID ref)
    {
        static_cast<Devices *>(ref)->push_back(*device);
        return DIENUM_CONTINUE;
    }
    static DWORD CALLBACK onHidChange(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action,
                                      PCM_NOTIFY_EVENT_DATA, DWORD)
    {
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
            SetEvent(static_cast<EnumCache *>(context)->m_wakeUp);
        return ERROR_SUCCESS;
    }
    bool watchHidChanges()
    {
        static const GUID hidInterface = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
        CM_NOTIFY_FILTER filter{};
        HCMNOTIFICATION notification = nullptr;
        CONFIGRET result;

        filter.cbSize = sizeof filter;
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = hidInterface;
        result = CM_Register_Notification(&filter, this, &EnumCache::onHidChange, &notification);
        if (result != CR_SUCCESS) {
            logLine("enum cache: device notifications unavailable (%lu), refreshing every 30 s", result);
            return false;
        }
        return true;
    }
    void refreshLoop()
    {
        for (;;) {
            bool deviceChanged = WaitForSingleObject(m_wakeUp, m_waitMs) == WAIT_OBJECT_0;
            std::vector<uint64_t> keys;
            std::vector<std::pair<uint64_t, Devices>> fresh;

            if (deviceChanged)
                Sleep(500);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                for (const auto &entry : m_lists)
                    keys.push_back(entry.first);
            }
            for (uint64_t listKey : keys) {
                Devices devices;
                if (SUCCEEDED(m_refresher->EnumDevices(typeOf(listKey), &EnumCache::collect, &devices, flagsOf(listKey))))
                    fresh.emplace_back(listKey, std::move(devices));
            }
            bool changed = refreshXInputDeviceList();
            for (auto &list : fresh)
                changed |= store(typeOf(list.first), flagsOf(list.first), std::move(list.second));
            if (changed)
                g_rescanNeeded = true;
            if (deviceChanged)
                logLine("enum cache: %zu list(s) refreshed, %s", fresh.size(), changed ? "game will rescan" : "no change");
        }
    }

    typename T::Interface *m_refresher;
    HANDLE m_wakeUp = nullptr;
    DWORD m_waitMs = INFINITE;
    std::mutex m_mutex;
    std::map<uint64_t, Devices> m_lists;
};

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
            for (const auto &device : cached)
                if (callback(&device, ref) == DIENUM_STOP)
                    break;
            logLine("EnumDevices(type 0x%02X, cached): %zu device(s), %llu ms", type, cached.size(),
                    GetTickCount64() - start);
            return DI_OK;
        }
        EnumCounter counter{};
        counter.gameCallback = callback;
        counter.gameRef = ref;
        HRESULT hr = m_real->EnumDevices(type, &EnumCounter::onDevice, &counter, flags);
        logLine("EnumDevices(type 0x%02X): %d device(s), %llu ms", type, counter.devices, GetTickCount64() - start);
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
    static const bool shortcutInstalled = installWmiShortcut(true);
    HRESULT hr;

    (void)shortcutInstalled;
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

extern "C" int FreezeInstall(void)
{
    if (!g_fix_device_freezes)
        return 1;
    if (!hookImport(GetModuleHandleW(nullptr), "dinput8.dll", "DirectInput8Create",
                    reinterpret_cast<void *>(&directInput8Create))) {
        logLine("DirectInput8Create import not found, NOT installed");
        return 0;
    }
    logLine("DirectInput8Create hook installed");
    return 1;
}

extern "C" int FreezeTakeRescan(void) { return g_rescanNeeded.exchange(false); }
