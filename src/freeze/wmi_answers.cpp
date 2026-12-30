/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#include "freeze/wmi_answers.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include "freeze/device_ids.h"
#include "freeze/imports.h"
#include "freeze/xinput_pads.h"

namespace {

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
        std::shared_ptr<const DeviceIds> ids = latestDeviceIds();
        if (!ids) {
            ids = readDeviceIdsFromSetupApi();
            logLine("WMI shortcut: real WMI timed out, answered from SetupAPI");
        }
        if (!g_firstAnswerLogged.exchange(true))
            logLine("WMI shortcut: first answer (%s), %zu XInput device(s), game waited %llu ms",
                    askedWith, ids->size(), GetTickCount64() - start);
        auto answer = std::make_shared<DeviceIds>(*ids);
        answer->push_back(xbox360Id);   /* for pads added by addXInputPads */
        return new FakeDeviceEnum(std::move(answer), 0);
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

} // namespace

void installWmiShortcut()
{
    void *original = hookImport(GetModuleHandleW(nullptr), "ole32.dll", "CoCreateInstance",
                                reinterpret_cast<void *>(&shortcutCoCreateInstance));
    if (!original) {
        logLine("WMI shortcut: CoCreateInstance not found, NOT installed");
        return;
    }
    g_realCoCreateInstance = reinterpret_cast<CoCreateInstanceFn>(original);
    logLine("WMI shortcut installed");
    startReadingDeviceIds(g_realCoCreateInstance);
}
