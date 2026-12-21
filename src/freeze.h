/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int FreezeInstall(void);
int FreezeTakeRescan(void);   /* 1 once after the cached device lists changed */

#ifdef __cplusplus
}
#endif
