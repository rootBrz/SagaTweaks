/* SPDX-License-Identifier: GPL-3.0-only */
#include "input/input.h"

#include "game/controls.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Join ===== */

#define ADDR_JOIN_SCAN_CALL 0x004280D3

#define DOUBLE_REPORT_MS 100
#define MAX_LOG_LINES 30

static int g_lines;

/* One controller can be there twice, as itself and as the virtual Xbox pad of Steam Input, and either can report Start
 * first. A press on another pad waits for player 1's pad to report the same one. Returns the pad that joins. */
static int ConfirmJoin(int pad, int player1_start, DWORD now)
{
    static int waiting = NO_DEVICE;
    static int same_controller;
    static DWORD waiting_since;
    static DWORD last_call;

    if (now - last_call > DOUBLE_REPORT_MS) { /* a pause or a menu */
        waiting = NO_DEVICE;
        same_controller = 0;
    }
    last_call = now;
    if (player1_start) {
        waiting = NO_DEVICE;
        same_controller = 1;
    } else if (pad < 0) {
        same_controller = 0;
    }
    if (same_controller)
        return NO_DEVICE;
    if (waiting < 0 && pad >= 0) {
        waiting = pad;
        waiting_since = now;
    }
    if (waiting < 0 || now - waiting_since < DOUBLE_REPORT_MS)
        return NO_DEVICE;
    pad = waiting;
    waiting = NO_DEVICE;
    return pad;
}

static int Player1HoldsStart(void)
{
    return game_slots[0].assigned && game_slots[0].device < FIRST_KEYBOARD_DEVICE &&
           (game_slot_inputs[0].held & BUTTON_START);
}

/* A keyboard, or a gamepad with Start down. */
static int ScanForJoin(int skip_devices, int kinds, int *type, int *code, int skip_assigned)
{
    int tries;

    for (tries = 0; tries < DEVICE_COUNT; tries++) {
        int device = GameDetectDevice(skip_devices, kinds, type, code, skip_assigned);

        if (device < 0)
            return NO_DEVICE;
        if (device >= FIRST_KEYBOARD_DEVICE || *code == StartButtonOf(device))
            return device;
        if (g_lines < MAX_LOG_LINES) {
            Log("join ignored: gamepad %d pressed button code %d (Start is %d)\n", device, *code,
                StartButtonOf(device));
            g_lines++;
        }
        skip_devices |= 1 << device;
    }
    return NO_DEVICE;
}

/* In the game any button joins on a gamepad, but only F1 or F2 on a keyboard. */
static int __cdecl DetectJoin(int skip_devices, int kinds, int *type, int *code, int skip_assigned)
{
    int found_type;
    int found_code;
    int device;

    if (!g_settings.hot_switch)
        return GameDetectDevice(skip_devices, kinds, type, code, skip_assigned);
    device = ScanForJoin(skip_devices, kinds, &found_type, &found_code, skip_assigned);
    if (device < FIRST_KEYBOARD_DEVICE) {
        device = ConfirmJoin(device, Player1HoldsStart(), GetTickCount());
        if (device < 0)
            return NO_DEVICE;
        found_type = BINDING_BUTTON;
        found_code = StartButtonOf(device);
        if (g_lines < MAX_LOG_LINES) {
            Log("join accepted: gamepad %d Start\n", device);
            g_lines++;
        }
    }
    if (type)
        *type = found_type;
    if (code)
        *code = found_code;
    return device;
}

int JoinReady(void)
{
    return IsCall(ADDR_JOIN_SCAN_CALL);
}

void JoinInstall(void)
{
    PatchGroup group = { .name = "joining with Start" };

    PatchCall(&group, ADDR_JOIN_SCAN_CALL, DetectJoin);
    FinishPatches(&group);
}

/* ===== Join text ===== */

#define CHUNK_SIZE 0x10000
#define CHUNK_OVERLAP 64 /* a text on a boundary is not missed */
#define LONGEST_TEXT 40
#define MAX_COPIES 8
#define MAX_SCANS 40
#define USER_SPACE_START 0x10000
#define USER_SPACE_END 0x7FFF0000

typedef struct JoinText {
    const char *any_button; /* the game's */
    const char *start;      /* never longer: it is written in place */
} JoinText;

static const JoinText k_texts[] = {
    { "Press F1 or any button to start", "F1 or START" },
    { "Press F2 or any button to start", "F2 or START" },
};

typedef struct TextCopy {
    char *address;
    const JoinText *text;
} TextCopy;

static TextCopy g_copies[MAX_COPIES];
static int g_copy_count;

static void AddCopy(char *address, const JoinText *text)
{
    int i;

    for (i = 0; i < g_copy_count; i++)
        if (g_copies[i].address == address)
            return;
    if (g_copy_count == MAX_COPIES)
        return;
    g_copies[g_copy_count].address = address;
    g_copies[g_copy_count].text = text;
    g_copy_count++;
}

static void SearchChunk(const char *chunk, size_t size, char *address)
{
    size_t i;
    int text;

    for (i = 0; i + LONGEST_TEXT < size; i++) {
        if (chunk[i] != 'P' || chunk[i + 1] != 'r')
            continue;
        for (text = 0; text < COUNT(k_texts); text++)
            if (!memcmp(chunk + i, k_texts[text].any_button, strlen(k_texts[text].any_button) + 1))
                AddCopy(address + i, &k_texts[text]);
    }
}

static void SearchRegion(char *base, size_t size)
{
    static char chunk[CHUNK_SIZE];
    size_t offset = 0;

    while (offset < size) {
        size_t wanted = size - offset > CHUNK_SIZE ? CHUNK_SIZE : size - offset;
        SIZE_T read;

        if (!ReadProcessMemory(GetCurrentProcess(), base + offset, chunk, wanted, &read) || read < LONGEST_TEXT)
            return;
        SearchChunk(chunk, read, base + offset);
        offset += read > CHUNK_OVERLAP ? read - CHUNK_OVERLAP : read;
    }
}

static int IsReadable(const MEMORY_BASIC_INFORMATION *region)
{
    if (region->State != MEM_COMMIT || (region->Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return 0;
    return (region->Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READWRITE)) != 0;
}

static void FindCopies(void)
{
    MEMORY_BASIC_INFORMATION own;
    MEMORY_BASIC_INFORMATION region;
    uintptr_t address = USER_SPACE_START;

    VirtualQuery(k_texts, &own, sizeof own);
    while (address < USER_SPACE_END && VirtualQuery((void *)address, &region, sizeof region)) {
        if (IsReadable(&region) && region.AllocationBase != own.AllocationBase && region.RegionSize > CHUNK_OVERLAP)
            SearchRegion(region.BaseAddress, region.RegionSize);
        address = (uintptr_t)region.BaseAddress + region.RegionSize;
    }
}

/* Only if old_text is still there: the game may have freed and reused the memory. */
static void Replace(char *address, const char *old_text, const char *new_text)
{
    char now[LONGEST_TEXT];
    size_t old_size = strlen(old_text) + 1;
    SIZE_T done;

    if (!ReadProcessMemory(GetCurrentProcess(), address, now, old_size, &done) || done != old_size)
        return;
    if (!memcmp(now, old_text, old_size))
        WriteProcessMemory(GetCurrentProcess(), address, new_text, strlen(new_text) + 1, &done);
}

static void UpdateCopies(void)
{
    int i;

    for (i = 0; i < g_copy_count; i++) {
        const JoinText *text = g_copies[i].text;

        if (g_settings.hot_switch)
            Replace(g_copies[i].address, text->any_button, text->start);
        else
            Replace(g_copies[i].address, text->start, text->any_button);
    }
}

/* The prompts come from the game's text file and live somewhere in its heap. */
static DWORD WINAPI JoinTextThread(LPVOID unused)
{
    int scans = 0;

    (void)unused;
    for (;;) {
        Sleep(g_copy_count ? 1000 : 3000);
        if (!g_copy_count && g_settings.hot_switch && scans++ < MAX_SCANS) {
            FindCopies();
            if (g_copy_count)
                Log("join prompt text found (%d copies)\n", g_copy_count);
        }
        UpdateCopies();
    }
    return 0;
}

void JoinTextInstall(void)
{
    CloseHandle(CreateThread(NULL, 0, JoinTextThread, NULL, 0, NULL));
}
