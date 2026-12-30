/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <windows.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN

#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))
#define THISCALL __attribute__((thiscall))

/* A game variable at a fixed address. */
#define AT(type, address) (*(type *)(address))
#define ARRAY_AT(type, address) ((type *)(address))

/* A game function at a fixed address. */
#define CDECL_FN(result, address, ...) ((result (__cdecl *)(__VA_ARGS__))(address))
#define THISCALL_FN(result, address, ...) ((result (THISCALL *)(__VA_ARGS__))(address))

#define CHECK_FIELD(type, field, offset) \
    _Static_assert(offsetof(type, field) == (offset), #type "." #field " has moved")
#define CHECK_SIZE(type, size) _Static_assert(sizeof(type) == (size), #type " has the wrong size")

/* Now, for "since" variables in which 0 means not running. */
static inline DWORD TimerStart(void)
{
    DWORD now = GetTickCount();

    return now ? now : 1;
}

static inline double SecondsNow(void)
{
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;

    if (!frequency.QuadPart)
        QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)frequency.QuadPart;
}

#define ASM_TEXT(value) #value
#define ASM_VALUE(value) ASM_TEXT(value)

/* A function in assembly, for hooks in the middle of game code. */
#define ASM_STUB(name, body) \
    extern void name(void); \
    __asm__(".text\n.globl _" #name "\n_" #name ":\n" body)

#define SAVE_REGISTERS    "pushl %eax\npushl %ecx\npushl %edx\n"
#define RESTORE_REGISTERS "popl %edx\npopl %ecx\npopl %eax\n"

/* Jumps to a fixed address without touching a register. */
#define RETURN_TO(address) "pushl $" ASM_VALUE(address) "\nret\n"
