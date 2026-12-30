/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/area.h"

int PreloadReady(void);
void PreloadInstall(void);
void PreloadFrame(void);

int __cdecl ActivateArea(void);
int __cdecl CleanUpArea(void);

#define MAX_AREAS 1024

/* Hooks for the game's area load and for "the other loaded area". */
int __cdecl LoadArea(void);
int __cdecl OtherAreaId(const Area *current);

void PoolInit(void);

/* Makes slots for other areas, as many as the memory budget and the game's tables allow. */
int GrowPool(const Area *current);
int AreaSlots(void);
void EmptyPool(void); /* the game empties its own two areas */
void FreePool(void);

int IsAreaLoaded(int id);
int TablesHaveRoom(void);

/* Areas used since a mark are kept by ReleaseOldArea. */
unsigned MarkAreaUse(void);
void TouchArea(const Area *area);
void TouchAreaId(int id);
int ReleaseOldArea(const Area *current, unsigned mark);

/* How many areas can have grass at once. */
int GrassSets(void);

/* Makes room for the grass of preloaded areas; call before every area load. */
void GrassPrepare(void);

/* How many particle emitters all loaded areas can have together. */
int EmitterLimit(void);

/* Makes room for the emitters of preloaded areas; call on the game's thread while no area loads. */
void EmittersPrepare(void);
