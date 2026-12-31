/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/patch.h"

extern const Feature k_hot_switch_feature;

/* Player 1 follows the keyboard or gamepad that was used last. */
void HotSwitchFrame(void);

extern const Feature k_joining_feature;

void JoinTextInstall(void);

extern const Feature k_players_feature;

/* Frees the slot of a dropped player 1 so that they can join again. Returns 1 while player 1 is out. */
int HandleDroppedPlayer1(void);

/* Each frees player 2's slot for a different reason. */
void HandleLostPlayer2Pad(void);
void HandleDisconnectedPlayer2(void);
void ReleaseMenuPlayer2(void);

/* Raw button number of Start on a gamepad. */
int StartButtonOf(int device);

/* Known: the game's or the player's own layout, not a guess. Missing: not even a guess. */
int LayoutKnown(int device);
int LayoutMissing(int device);

extern const Feature k_pad_layout_feature;
