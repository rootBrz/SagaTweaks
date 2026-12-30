/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

int HotSwitchReady(void);

/* Player 1 follows the keyboard or gamepad that was used last. */
void HotSwitchFrame(void);

int JoinReady(void);
void JoinInstall(void);

void JoinTextInstall(void);

int PlayersReady(void);
void PlayersInstall(void);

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

int PadLayoutReady(void);
void PadLayoutInstall(void);
