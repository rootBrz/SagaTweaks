/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/patch.h"

extern const Feature k_device_freezes_feature;

/* Whether controllers came or went since the last call: the game should ask for its list again. */
int FreezeTakeRescan(void);
