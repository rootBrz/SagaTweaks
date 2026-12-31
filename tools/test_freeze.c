/* SPDX-License-Identifier: GPL-3.0-only */
/* The device lists on the real DirectInput, with an XInput pad that comes and goes. */
#undef NDEBUG
#include <assert.h>

#include "freeze/freeze.c"

#define WATCH_MS 3500 /* two polls */

static volatile int g_pad_connected;
static int g_real_calls;
static EnumDevicesFn g_real_enum_devices;

/* A pad DirectInput does not list, as with Steam Input. */
static DWORD WINAPI FakePadState(DWORD slot, XINPUT_STATE *state)
{
    (void)state;
    return slot == 0 && g_pad_connected ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

static void ReplacePadState(void)
{
    uint8_t *code = (uint8_t *)(void *)FunctionOf("xinput1_3.dll", "XInputGetState");
    int32_t offset = (int32_t)((uintptr_t)FakePadState - ((uintptr_t)code + 5));
    DWORD protection;

    assert(code && VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &protection));
    code[0] = 0xE9;
    memcpy(code + 1, &offset, sizeof offset);
}

static HRESULT WINAPI CountRealCall(IDirectInput8A *input, DWORD device_class, LPDIENUMDEVICESCALLBACKA callback,
                                    void *context, DWORD flags)
{
    g_real_calls++;
    return g_real_enum_devices(input, device_class, callback, context, flags);
}

static BOOL CALLBACK CountAll(const DIDEVICEINSTANCEA *device, void *count)
{
    (void)device;
    ++*(int *)count;
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK CountAddedPads(const DIDEVICEINSTANCEA *device, void *count)
{
    *(int *)count += device->guidProduct.Data1 == XBOX_360_PAD && device->guidInstance.Data1 == 1;
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK StopAtFirst(const DIDEVICEINSTANCEA *device, void *count)
{
    CountAll(device, count);
    return DIENUM_STOP;
}

static int Count(IDirectInput8A *input, DWORD device_class, LPDIENUMDEVICESCALLBACKA callback)
{
    int count = 0;

    assert(SUCCEEDED(IDirectInput8_EnumDevices(input, device_class, callback, &count, DIEDFL_ATTACHEDONLY)));
    return count;
}

static void TestProducts(void)
{
    assert(XInputProduct("HID\\VID_045E&PID_028E&IG_00\\7&1") == 0x028E045E);
    assert(XInputProduct("HID\\VID_28DE&PID_11FF&IG_01\\1") == 0x11FF28DE);
    assert(XInputProduct("HID\\VID_054C&PID_09CC&MI_03\\7&1") == 0);
    assert(XInputProduct("ROOT\\CONFIG_0") == 0);
}

/* A pad DirectInput lists itself must not be added a second time. */
static void TestUnlistedPads(void)
{
    static DeviceList list;
    DeviceClass *pads = &list.classes[COUNT(k_classes) - 1];
    DIDEVICEINSTANCEA pad = { .guidProduct.Data1 = 0x11FF28DE };

    AddXInputProduct(&list, 0x11FF28DE);
    AddDevice(&pad, pads);
    AddUnlistedPads(&list, 1);
    assert(pads->count == 1);
    AddUnlistedPads(&list, 1 | 4);
    assert(pads->count == 2 && IsProductIn(&list, XBOX_360_PAD));
    AddUnlistedPads(&list, 0);
    assert(pads->count == 2);
}

int main(void)
{
    static const GUID xbox_pad = { .Data1 = XBOX_360_PAD };
    CreateInputFn create = (CreateInputFn)(void *)FunctionOf("dinput8.dll", "DirectInput8Create");
    IDirectInput8A *input = NULL;
    int real_counts[COUNT(k_classes)], had_xbox_pad, i;

    TestProducts();
    TestUnlistedPads();
    ReplacePadState();
    /* made before the fix, as when the game is faster */
    assert(create && SUCCEEDED(create(GetModuleHandleA(NULL), DIRECTINPUT_VERSION, &IID_DirectInputA, (void **)&input, NULL)));
    for (i = 0; i < COUNT(k_classes); i++)
        real_counts[i] = Count(input, k_classes[i], CountAll);
    assert(real_counts[0] > 0 && real_counts[1] > 0); /* Wine always has a mouse and a keyboard */
    PatchVtableEntry(*(void ***)input, offsetof(IDirectInput8AVtbl, EnumDevices) / sizeof(void *), CountRealCall,
                     &g_real_enum_devices);

    assert(StartWatching());
    for (i = 0; i < COUNT(k_classes); i++)
        assert(Count(input, k_classes[i], CountAll) == real_counts[i]);
    assert(Count(input, DI8DEVCLASS_POINTER, StopAtFirst) == 1);
    had_xbox_pad = IsXInputPad(&xbox_pad);
    Sleep(POLL_MS * SETTLE_POLLS);
    assert(!FreezeTakeRescan()); /* the same devices */
    i = g_real_calls;
    assert(i == SETTLE_POLLS * COUNT(k_classes)); /* only the thread's */
    Count(input, DI8DEVCLASS_GAMECTRL, CountAll);
    Sleep(WATCH_MS / 2);
    assert(g_real_calls == i); /* nothing changed: nothing read */

    g_pad_connected = 1;
    Sleep(WATCH_MS);
    assert(FreezeTakeRescan() && !FreezeTakeRescan());
    assert(Count(input, DI8DEVCLASS_GAMECTRL, CountAddedPads) == 1 && IsXInputPad(&xbox_pad));

    g_pad_connected = 0;
    Sleep(WATCH_MS);
    assert(FreezeTakeRescan());
    assert(Count(input, DI8DEVCLASS_GAMECTRL, CountAddedPads) == 0 && IsXInputPad(&xbox_pad) == had_xbox_pad);
    printf("device list tests passed (%d controllers)\n", real_counts[2]);
    return 0;
}
