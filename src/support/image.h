/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

typedef enum DxtFormat { DXT1 = 1, DXT3 = 3, DXT5 = 5 } DxtFormat;

/* Images are RGBA, 4 bytes per pixel. Rows of the source are pitch bytes apart. */
void DecodeDxt(const uint8_t *blocks, int pitch, DxtFormat format, int width, int height, uint8_t *rgba);
void SwapRedAndBlue(const uint8_t *pixels, uint8_t *swapped, int count);
void WriteTga(const char *path, int width, int height, const uint8_t *rgba);
