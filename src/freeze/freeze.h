/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Looking for controllers no longer stops the game. Returns 0 if the hook could not be installed. */
int FreezeInstall(void);

/* 1 once after the kept device lists have changed. */
int FreezeTakeRescan(void);

#ifdef __cplusplus
}
#endif
