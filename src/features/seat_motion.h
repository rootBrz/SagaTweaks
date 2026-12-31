/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The first game's animations of Yoda's seat, from the folder Saucer beside the game. */

typedef enum SeatMotion {
    SEAT_HOVER,
    SEAT_FORWARD,
    SEAT_FORCE,
    SEAT_IN,
    SEAT_OUT,
    SEAT_MOTIONS
} SeatMotion;

/* In the order of the files. Angles are in radians. */
enum { POSE_X, POSE_Y, POSE_Z, POSE_PITCH, POSE_YAW, POSE_ROLL, POSE_SCALE, POSE_SCALE_Y, POSE_SCALE_Z, POSE_SIZE };

void LoadSeatMotions(void);

/* Frames are 1/30 s and count from 0. Returns 0 if the file is missing or damaged. */
int PoseAt(float pose[POSE_SIZE], SeatMotion motion, float frame);
