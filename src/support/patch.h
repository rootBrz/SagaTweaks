/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

/* --- Is the game's own code still there? --- */

int SiteHolds(uintptr_t address, const void *bytes, size_t size);
#define SITE_HOLDS(address, ...) \
    SiteHolds(address, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

int IsCallTo(uintptr_t site, uintptr_t function);

/* The site that failed the last check, and what is there now. */
void LogChangedSite(const char *feature);

/* --- Patches. A group is one feature's patches: its name goes into the log. --- */

typedef struct PatchGroup {
    const char *name;
    uintptr_t failed_at;
    int written;
} PatchGroup;

void PatchBytes(PatchGroup *group, uintptr_t address, const void *bytes, size_t size);
void PatchValue(PatchGroup *group, uintptr_t address, uint32_t value);
void PatchCall(PatchGroup *group, uintptr_t site, const void *hook);
void PatchJump(PatchGroup *group, uintptr_t site, const void *hook, size_t size);

/* Detours a function whose first size bytes are whole instructions. *original gets a callable copy before the
 * detour is written: another thread may be in the function at once. */
void HookFunction(PatchGroup *group, uintptr_t function, const void *hook, size_t size, void *original);

/* Logs the outcome. Returns 1 when every patch of the group was written. */
int FinishPatches(const PatchGroup *group);

/* --- Features. Each lists its patches in a table: where, what the game has there, what goes in its place. --- */

typedef enum PatchKind {
    PATCH_NOTHING, /* the site is only checked */
    PATCH_CALL,
    PATCH_JUMP,
    PATCH_DETOUR,
    PATCH_NOPS,
    PATCH_ADDRESS,
    PATCH_DATA
} PatchKind;

typedef struct PatchEntry {
    uintptr_t site;
    const uintptr_t *sites; /* many places with the same code, instead of site */
    int site_count;
    const int *setting; /* while it is 0 the entry is neither checked nor written; NULL = always on */

    const uint8_t *stock;
    size_t stock_size;
    uintptr_t called;   /* the function a call leads to */
    uintptr_t variable; /* the address behind the stock bytes */

    PatchKind kind;
    const void *hook; /* the function, variable or bytes to put there */
    size_t size;      /* of the game's code that is replaced */
    size_t offset;    /* of the address in it */
    void *original;   /* pointer that gets a callable copy of the detoured function */
} PatchEntry;

/* An entry is { where, stock code, patch }, such as { SITE(ADDR_JUMP_CALL), CALLS(ADDR_JUMP), CALL_TO(Jump) }. */
#define SITE(address) .site = (address)
#define SITES(array)  .sites = (array), .site_count = COUNT(array)

#define HOLDS(...) .stock = (const uint8_t[]){ __VA_ARGS__ }, .stock_size = sizeof((const uint8_t[]){ __VA_ARGS__ })
#define HOLDS_VALUE(value)   .stock = (const uint8_t *)(const uint32_t[]){ value }, .stock_size = sizeof(uint32_t)
#define CALLS(function)      .called = (function)
#define CALLS_ANYTHING       HOLDS(0xE8)
/* An x87 instruction (two opcode bytes) that reads the variable at an absolute address. */
#define READS(opcode, mode, address) HOLDS(opcode, mode), .variable = (address)

#define CALL_TO(function)          CALL_OVER(function, 5)
#define CALL_OVER(function, bytes) .kind = PATCH_CALL, .hook = (function), .size = (bytes)
#define JUMP_OVER(function, bytes) .kind = PATCH_JUMP, .hook = (function), .size = (bytes)
#define DETOUR(function, bytes, copy) \
    .kind = PATCH_DETOUR, .hook = (function), .size = (bytes), .original = (copy) /* see HookFunction */
#define NOPS_OVER(bytes)           .kind = PATCH_NOPS, .size = (bytes)
#define READ_FROM(address)         ADDRESS_AT(2, address)
#define ADDRESS_AT(place, address) .kind = PATCH_ADDRESS, .offset = (place), .hook = (address)
#define DATA(bytes, bytes_size)    .kind = PATCH_DATA, .hook = (bytes), .size = (bytes_size)

typedef struct Feature {
    const char *name;
    const int *setting;   /* while it is 0 the feature is neither checked nor installed; NULL = always on */
    int (*is_on)(void);   /* the same, for what a single setting cannot say */
    const PatchEntry *patches;
    int patch_count;
    int (*prepare)(void); /* before the patches are written; returns 0 to write none */
    void (*finish)(void); /* after they are written */
} Feature;

#define PATCHES(table) .patches = (table), .patch_count = COUNT(table)

/* Whether the game's own code is at every site. */
int FeatureReady(const Feature *feature);
void InstallFeature(const Feature *feature);

/* Not checked by CheckPatches: overlays hook the same entries as a matter of course. */
void PatchVtableEntry(void **vtable, int index, const void *hook, void *original);

/* Logs every patch that something else has replaced since it was written. */
void CheckPatches(void);

/* The file name of the module that holds address. Returns 0 outside any module. */
int ModuleNameAt(uintptr_t address, char *name, int size);

/* Whether the module or allocated memory that holds code keeps target's address, or calls or jumps to it.
 * A detour that calls on to the function it replaced does. */
int RefersTo(uintptr_t code, uintptr_t target);
