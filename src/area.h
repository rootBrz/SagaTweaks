/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

extern int g_preload_all;
extern int g_preload_mb;

int AreaReady(void);
void AreaInstall(void);
int __cdecl AreaLoad(void);
int __cdecl AreaActivate(void);
int __cdecl AreaCleanup(void);
void AreaFrame(void);
