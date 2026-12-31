/* SPDX-License-Identifier: GPL-3.0-only */
/* The game searches for controllers on its main thread: three DirectInput enumerations, and a WMI query over every
 * device of the PC for each one found. Here a thread keeps the answers ready. */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include "freeze/freeze.h"

#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

#include <dinput.h>
#include <initguid.h>
#include <setupapi.h>
#include <xinput.h>

#define POLL_MS 1500
#define SETTLE_POLLS 3 /* a new device can reach Windows' list before DirectInput's */
#define FIRST_READ_TIMEOUT_MS 30000

#define MAX_DEVICES 32
#define XBOX_360_PAD 0x028E045E /* product id, vendor id */

DEFINE_GUID(IID_DirectInputA, /* IID_IDirectInput8A */ 0xBF798030, 0x483A, 0x4DA2, 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00);

/* The device classes the game asks for. */
static const DWORD k_classes[] = { DI8DEVCLASS_POINTER, DI8DEVCLASS_KEYBOARD, DI8DEVCLASS_GAMECTRL };

typedef struct DeviceClass {
    int count;
    DIDEVICEINSTANCEA devices[MAX_DEVICES];
} DeviceClass;

/* Unused parts are zero: two of these are compared as bytes. */
typedef struct DeviceList {
    DeviceClass classes[COUNT(k_classes)];
    int xinput_count;
    DWORD xinput_products[MAX_DEVICES];
} DeviceList;

typedef HRESULT(WINAPI *EnumDevicesFn)(IDirectInput8A *, DWORD, LPDIENUMDEVICESCALLBACKA, void *, DWORD);
typedef HRESULT(WINAPI *CreateInputFn)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
typedef DWORD(WINAPI *GetPadStateFn)(DWORD, XINPUT_STATE *);

static EnumDevicesFn g_enum_devices;
static GetPadStateFn g_get_pad_state;
static CRITICAL_SECTION g_list_lock;
static HANDLE g_first_read;
static DeviceList g_list;
static int g_game_has_list;
static LONG g_rescan;

/* --- Reading the devices --- */

/* The device ids of XInput pads contain "IG_", the others' do not. Returns 0 for those. */
static DWORD XInputProduct(const char *device_id)
{
    const char *vendor = strstr(device_id, "VID_");
    const char *product = strstr(device_id, "PID_");

    if (!vendor || !product || !strstr(device_id, "IG_"))
        return 0;
    return MAKELONG(strtoul(vendor + 4, NULL, 16), strtoul(product + 4, NULL, 16));
}

static int IsProductIn(const DeviceList *list, DWORD product)
{
    int i;

    for (i = 0; i < list->xinput_count; i++)
        if (list->xinput_products[i] == product)
            return 1;
    return 0;
}

static void AddXInputProduct(DeviceList *list, DWORD product)
{
    if (product && list->xinput_count < MAX_DEVICES && !IsProductIn(list, product))
        list->xinput_products[list->xinput_count++] = product;
}

static uint32_t HashText(uint32_t hash, const char *text)
{
    while (*text)
        hash = (hash ^ (uint8_t)*text++) * 0x01000193;
    return hash;
}

/* Goes through the devices of the PC. Returns a number that changes with them. */
static uint32_t ReadPresentDevices(DeviceList *list)
{
    HDEVINFO devices = SetupDiGetClassDevsA(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    SP_DEVINFO_DATA device = { .cbSize = sizeof device };
    uint32_t hash = 0;
    DWORD i;

    if (devices == INVALID_HANDLE_VALUE)
        return 0;
    for (i = 0; SetupDiEnumDeviceInfo(devices, i, &device); i++) {
        char id[256];

        if (!SetupDiGetDeviceInstanceIdA(devices, &device, id, sizeof id, NULL))
            continue;
        hash = HashText(hash, id);
        AddXInputProduct(list, XInputProduct(id));
    }
    SetupDiDestroyDeviceInfoList(devices);
    return hash;
}

/* One bit per connected pad. */
static DWORD ReadPadSlots(void)
{
    DWORD slots = 0, slot;

    for (slot = 0; g_get_pad_state && slot < XUSER_MAX_COUNT; slot++) {
        XINPUT_STATE state;

        if (g_get_pad_state(slot, &state) == ERROR_SUCCESS)
            slots |= 1u << slot;
    }
    return slots;
}

static BOOL CALLBACK AddDevice(const DIDEVICEINSTANCEA *device, void *device_class)
{
    DeviceClass *class = device_class;

    if (class->count == MAX_DEVICES)
        return DIENUM_STOP;
    class->devices[class->count++] = *device;
    return DIENUM_CONTINUE;
}

/* The game knows only the pads DirectInput lists. Behind Steam Input one may exist in XInput alone. */
static void AddUnlistedPads(DeviceList *list, DWORD slots)
{
    DeviceClass *pads = &list->classes[COUNT(k_classes) - 1];
    int missing = __builtin_popcount(slots);
    int i;

    for (i = 0; i < pads->count; i++)
        missing -= IsProductIn(list, pads->devices[i].guidProduct.Data1);
    for (i = 1; i <= missing; i++) {
        DIDEVICEINSTANCEA pad = { .dwSize = sizeof pad, .guidInstance.Data1 = i, .guidProduct.Data1 = XBOX_360_PAD,
                                  .dwDevType = DI8DEVTYPE_GAMEPAD, .tszInstanceName = "Xbox 360 Controller",
                                  .tszProductName = "Xbox 360 Controller" };

        AddDevice(&pad, pads);
        AddXInputProduct(list, XBOX_360_PAD);
    }
}

/* list already holds the XInput products. */
static void ReadLists(IDirectInput8A *input, DeviceList *list, DWORD slots)
{
    int i;

    for (i = 0; i < COUNT(k_classes); i++)
        g_enum_devices(input, k_classes[i], AddDevice, &list->classes[i], DIEDFL_ATTACHEDONLY);
    AddUnlistedPads(list, slots);
}

/* --- The thread --- */

static void PublishList(const DeviceList *list)
{
    EnterCriticalSection(&g_list_lock);
    if (memcmp(&g_list, list, sizeof g_list) != 0) {
        g_list = *list;
        if (g_game_has_list)
            InterlockedExchange(&g_rescan, 1);
    }
    LeaveCriticalSection(&g_list_lock);
    SetEvent(g_first_read);
}

static DWORD WINAPI WatchDevices(void *input)
{
    static DeviceList list; /* too big for the stack */
    uint32_t last_devices = 0;
    DWORD last_slots = 0;
    int polls_left = SETTLE_POLLS;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;; Sleep(POLL_MS)) {
        DWORD slots = ReadPadSlots();
        uint32_t devices;

        memset(&list, 0, sizeof list);
        devices = ReadPresentDevices(&list);
        if (devices != last_devices || slots != last_slots)
            polls_left = SETTLE_POLLS;
        last_devices = devices;
        last_slots = slots;
        if (polls_left == 0)
            continue;
        polls_left--;
        ReadLists(input, &list, slots);
        PublishList(&list);
    }
    return 0;
}

int FreezeTakeRescan(void)
{
    return InterlockedExchange(&g_rescan, 0);
}

/* --- Answers for the game --- */

static int ClassIndex(DWORD device_class, DWORD flags)
{
    int i;

    for (i = 0; i < COUNT(k_classes); i++)
        if (k_classes[i] == device_class && flags == DIEDFL_ATTACHEDONLY)
            return i;
    return -1;
}

static HRESULT WINAPI EnumKnownDevices(IDirectInput8A *input, DWORD device_class, LPDIENUMDEVICESCALLBACKA callback,
                                       void *context, DWORD flags)
{
    int index = ClassIndex(device_class, flags);
    DeviceClass *known;
    int i;

    if (index < 0 || !callback || WaitForSingleObject(g_first_read, FIRST_READ_TIMEOUT_MS) != WAIT_OBJECT_0)
        return g_enum_devices(input, device_class, callback, context, flags);
    known = malloc(sizeof *known);
    if (!known)
        return DIERR_OUTOFMEMORY;
    EnterCriticalSection(&g_list_lock);
    *known = g_list.classes[index];
    g_game_has_list = 1;
    LeaveCriticalSection(&g_list_lock);
    for (i = 0; i < known->count; i++)
        if (callback(&known->devices[i], context) == DIENUM_STOP)
            break;
    free(known);
    return DI_OK;
}

/* Takes the place of the game's WMI search. */
static int __cdecl IsXInputPad(const GUID *product)
{
    int found;

    EnterCriticalSection(&g_list_lock);
    found = IsProductIn(&g_list, product->Data1);
    LeaveCriticalSection(&g_list_lock);
    return found;
}

/* --- Installation --- */

static FARPROC FunctionOf(const char *module_name, const char *function)
{
    HMODULE module = GetModuleHandleA(module_name);

    return module || (module = LoadLibraryA(module_name)) ? GetProcAddress(module, function) : NULL;
}

/* All DirectInput objects share one vtable, so this also covers one the game has made already. */
static int StartWatching(void)
{
    CreateInputFn create = (CreateInputFn)(void *)FunctionOf("dinput8.dll", "DirectInput8Create");
    IDirectInput8A *input = NULL;
    HANDLE thread;

    if (!create || FAILED(create(GetModuleHandleA(NULL), DIRECTINPUT_VERSION, &IID_DirectInputA, (void **)&input, NULL)))
        return 0;
    g_get_pad_state = (GetPadStateFn)(void *)FunctionOf("xinput1_3.dll", "XInputGetState");
    g_first_read = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!g_first_read)
        return 0;
    InitializeCriticalSection(&g_list_lock);
    PatchVtableEntry(*(void ***)input, offsetof(IDirectInput8AVtbl, EnumDevices) / sizeof(void *), EnumKnownDevices,
                     &g_enum_devices);
    if (!g_enum_devices)
        return 0;
    thread = CreateThread(NULL, 0, WatchDevices, input, 0, NULL);
    if (!thread) {
        EnumDevicesFn hook;

        PatchVtableEntry(*(void ***)input, offsetof(IDirectInput8AVtbl, EnumDevices) / sizeof(void *), g_enum_devices, &hook);
        return 0;
    }
    CloseHandle(thread);
    return 1;
}

#define ADDR_IS_XINPUT_PAD 0x006D5080
#define IS_XINPUT_PAD_SIZE 6

static int PrepareFreezeFix(void)
{
    if (StartWatching())
        return 1;
    Log("device freezes: DirectInput is not available, not fixed\n");
    return 0;
}

static const PatchEntry k_device_freezes_patches[] = {
    { SITE(ADDR_IS_XINPUT_PAD), HOLDS(0x81, 0xEC, 0x84, 0x00, 0x00, 0x00), JUMP_OVER(IsXInputPad, IS_XINPUT_PAD_SIZE) },
};

const Feature k_device_freezes_feature = {
    .name = "device freezes",
    .setting = &g_settings.fix_device_freezes,
    PATCHES(k_device_freezes_patches),
    .prepare = PrepareFreezeFix,
};
