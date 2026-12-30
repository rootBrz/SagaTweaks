/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

/* --- Is the game's own code still there? --- */

int SiteHolds(uintptr_t address, const void *bytes, size_t size);
#define SITE_HOLDS(address, ...) \
    SiteHolds(address, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

int IsCall(uintptr_t site);
int IsCallTo(uintptr_t site, uintptr_t function);
int AreCallsTo(const uintptr_t *sites, int count, uintptr_t function);

/* An x87 instruction (two opcode bytes) that reads the variable at an absolute address. */
int ReadsVariable(uintptr_t site, uint8_t opcode, uint8_t mode, uintptr_t variable);

/* The site that failed the last check, and what is there now. */
void LogChangedSite(const char *feature);

/* --- Patches. A group is one feature's patches: its name goes into the log. --- */

typedef struct PatchGroup {
    const char *name;
    uintptr_t failed_at;
} PatchGroup;

void PatchBytes(PatchGroup *group, uintptr_t address, const void *bytes, size_t size);
void PatchNops(PatchGroup *group, uintptr_t address, size_t size);
void PatchValue(PatchGroup *group, uintptr_t address, uint32_t value);
void PatchCall(PatchGroup *group, uintptr_t site, const void *hook);
void PatchCalls(PatchGroup *group, const uintptr_t *sites, int count, const void *hook);
void PatchCallPadded(PatchGroup *group, uintptr_t site, const void *hook, size_t size);
void PatchJump(PatchGroup *group, uintptr_t site, const void *hook, size_t size);

/* Points an x87 instruction (two opcode bytes, then the address) at another variable. */
void PatchVariable(PatchGroup *group, uintptr_t site, const void *variable);

/* Detours a function whose first size bytes are whole instructions. *original gets a callable copy before the
 * detour is written: another thread may be in the function at once. */
void HookFunction(PatchGroup *group, uintptr_t function, const void *hook, size_t size, void *original);

/* Logs the outcome. Returns 1 when every patch of the group was written. */
int FinishPatches(const PatchGroup *group);

/* Not checked by CheckPatches: overlays hook the same entries as a matter of course. */
void PatchVtableEntry(void **vtable, int index, const void *hook, void *original);

/* Logs every patch that something else has replaced since it was written. */
void CheckPatches(void);

/* The file name of the module that holds address. Returns 0 outside any module. */
int ModuleNameAt(uintptr_t address, char *name, int size);

/* Whether the module or allocated memory that holds code keeps target's address, or calls or jumps to it.
 * A detour that calls on to the function it replaced does. */
int RefersTo(uintptr_t code, uintptr_t target);
