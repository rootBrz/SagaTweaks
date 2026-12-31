/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/patch.h"

#define MOD_FILE_PATH_SIZE 256 /* the game's own limit */

/* Finds the mods folder beside the game. Returns 0 if the game's path is unknown. */
int LoadModList(void);

int ModCount(void);
const char *ModName(int index);

/* Swaps a mod with its neighbor (step -1 or 1) and saves the order. Returns its new index. */
int MoveMod(int index, int step);

/* The file of the first mod in the list that has one of this name. */
int FindModFile(const char *name, char path[MOD_FILE_PATH_SIZE]);

/* The game reads files from the mods in place of its own. */
extern const Feature k_overrides_feature;
