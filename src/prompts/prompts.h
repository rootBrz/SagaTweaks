/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "game/device.h"
#include "support/common.h"
#include "support/patch.h"

int ButtonFontLoaded(void);

/* Adds the PlayStation glyphs of the atlas to the font as U+0521..U+0528. Returns 0 if the font is not the known one. */
int AddPlayStationGlyphs(void);

extern const Feature k_button_labels_feature;
void ButtonLabelsFrame(void);

#define ATLAS_WIDTH 256
#define STOCK_ATLAS_HEIGHT 128
#define ATLAS_HEIGHT 256
#define PLAYSTATION_ROWS 128 /* the PlayStation glyphs start here */

/* The game's texture with the Xbox glyphs, as it is created. */
void NoticeButtonTexture(IDirect3DTexture9 *texture, UINT width, UINT height, D3DFORMAT format);
int HaveButtonTexture(void);

/* The game's glyphs with PlayStation ones below. */
int BuildGlyphAtlas(IDirect3DDevice9 *device);
void UseGlyphAtlas(void);
int GlyphAtlasInUse(void);

/* The texture to draw with in place of the one the game asks for. */
IDirect3DBaseTexture9 *ButtonTextureFor(IDirect3DBaseTexture9 *texture);

/* Draws them into the lower half of the atlas, from the Xbox glyphs in the upper half. */
void DrawPlayStationGlyphs(uint8_t *atlas);
