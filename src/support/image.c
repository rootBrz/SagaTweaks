/* SPDX-License-Identifier: GPL-3.0-only */
#include "support/image.h"

#define BLOCK_PIXELS 4

static void UnpackRgb565(uint16_t color, uint8_t *rgba)
{
    rgba[0] = (uint8_t)((color >> 11 & 31) * 255 / 31);
    rgba[1] = (uint8_t)((color >> 5 & 63) * 255 / 63);
    rgba[2] = (uint8_t)((color & 31) * 255 / 31);
    rgba[3] = 255;
}

static void ReadColors(const uint8_t *block, DxtFormat format, uint8_t colors[4][4])
{
    uint16_t first = (uint16_t)(block[0] | block[1] << 8);
    uint16_t second = (uint16_t)(block[2] | block[3] << 8);
    int has_transparent = format == DXT1 && first <= second;
    int channel;

    UnpackRgb565(first, colors[0]);
    UnpackRgb565(second, colors[1]);
    for (channel = 0; channel < 3; channel++) {
        int a = colors[0][channel];
        int b = colors[1][channel];

        colors[2][channel] = (uint8_t)(has_transparent ? (a + b) / 2 : (2 * a + b) / 3);
        colors[3][channel] = (uint8_t)(has_transparent ? 0 : (a + 2 * b) / 3);
    }
    colors[2][3] = 255;
    colors[3][3] = has_transparent ? 0 : 255;
}

static void ReadDxt5Alphas(const uint8_t *block, uint8_t alphas[8])
{
    int first = block[0];
    int second = block[1];
    int i;

    alphas[0] = (uint8_t)first;
    alphas[1] = (uint8_t)second;
    if (first > second) {
        for (i = 1; i <= 6; i++)
            alphas[1 + i] = (uint8_t)(((7 - i) * first + i * second) / 7);
        return;
    }
    for (i = 1; i <= 4; i++)
        alphas[1 + i] = (uint8_t)(((5 - i) * first + i * second) / 5);
    alphas[6] = 0;
    alphas[7] = 255;
}

static uint8_t Dxt3Alpha(const uint8_t *block, int pixel)
{
    return (uint8_t)((block[pixel / 2] >> (4 * (pixel & 1)) & 15) * 17);
}

static uint8_t Dxt5Alpha(const uint8_t *block, const uint8_t alphas[8], int pixel)
{
    uint64_t indices = 0;

    memcpy(&indices, block + 2, 6);
    return alphas[indices >> (3 * pixel) & 7];
}

static void DecodeBlock(const uint8_t *block, DxtFormat format, uint8_t *rgba, int width)
{
    const uint8_t *color_block = format == DXT1 ? block : block + 8;
    uint8_t colors[4][4];
    uint8_t alphas[8];
    uint32_t indices;
    int pixel;

    memcpy(&indices, color_block + 4, sizeof indices);
    ReadColors(color_block, format, colors);
    ReadDxt5Alphas(block, alphas);
    for (pixel = 0; pixel < BLOCK_PIXELS * BLOCK_PIXELS; pixel++) {
        uint8_t *out = rgba + (size_t)(pixel / BLOCK_PIXELS * width + pixel % BLOCK_PIXELS) * 4;

        memcpy(out, colors[indices >> (2 * pixel) & 3], 4);
        if (format == DXT3)
            out[3] = Dxt3Alpha(block, pixel);
        else if (format == DXT5)
            out[3] = Dxt5Alpha(block, alphas, pixel);
    }
}

void DecodeDxt(const uint8_t *blocks, int pitch, DxtFormat format, int width, int height, uint8_t *rgba)
{
    int block_size = format == DXT1 ? 8 : 16;
    int x;
    int y;

    for (y = 0; y < height / BLOCK_PIXELS; y++)
        for (x = 0; x < width / BLOCK_PIXELS; x++)
            DecodeBlock(blocks + y * pitch + x * block_size, format, rgba + ((size_t)y * width + x) * BLOCK_PIXELS * 4,
                        width);
}

void SwapRedAndBlue(const uint8_t *pixels, uint8_t *swapped, int count)
{
    int i;

    for (i = 0; i < count * 4; i += 4) {
        swapped[i + 0] = pixels[i + 2];
        swapped[i + 1] = pixels[i + 1];
        swapped[i + 2] = pixels[i + 0];
        swapped[i + 3] = pixels[i + 3];
    }
}

void WriteTga(const char *path, int width, int height, const uint8_t *rgba)
{
    uint8_t header[18] = {
        [2] = 2, /* plain true color */
        [12] = (uint8_t)width, [13] = (uint8_t)(width >> 8), [14] = (uint8_t)height, [15] = (uint8_t)(height >> 8),
        [16] = 32, [17] = 0x28, /* bits per pixel; alpha, top row first */
    };
    FILE *file = fopen(path, "wb");
    int i;

    if (!file)
        return;
    fwrite(header, 1, sizeof header, file);
    for (i = 0; i < width * height; i++) {
        uint8_t bgra[4];

        SwapRedAndBlue(rgba + (size_t)i * 4, bgra, 1);
        fwrite(bgra, 1, sizeof bgra, file);
    }
    fclose(file);
}
