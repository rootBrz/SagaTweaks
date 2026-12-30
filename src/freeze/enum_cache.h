/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dinput.h>
#include <cfgmgr32.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "freeze/device_ids.h"
#include "freeze/imports.h"
#include "freeze/xinput_pads.h"

constexpr DWORD padPollMs = 2000;

inline std::atomic<bool> g_rescanNeeded{false};

/* The device lists of DirectInput, kept up to date in the background. */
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
    /* True for a device notification, false when only the time has passed. */
    bool waitForChange()
    {
        for (DWORD waited = 0; waited < m_waitMs; waited += padPollMs) {
            if (WaitForSingleObject(m_wakeUp, padPollMs) == WAIT_OBJECT_0)
                return true;
            /* A virtual pad can appear without a notification. Not polled once there is one: empty slots are slow to ask. */
            if (!g_xinputPads && (g_xinputPads = xinputPads()))
                g_rescanNeeded = true;
        }
        return false;
    }
    void refreshLoop()
    {
        for (;;) {
            bool deviceChanged = waitForChange();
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
            bool changed = refreshDeviceIds();
            for (auto &list : fresh)
                changed |= store(typeOf(list.first), flagsOf(list.first), std::move(list.second));
            changed |= xinputPads() > g_xinputPads;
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
