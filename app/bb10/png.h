/* PNG, read and written (png.c), for images.c. */
#ifndef PLAYER_PNG_H
#define PLAYER_PNG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "megler.h"

bool player_png_is(const uint8_t *d, size_t n);
bool player_png_size(const uint8_t *d, size_t n, int *w, int *h);
/* The picture at width x height, `stride` bytes a row: 32-bit 0xAARRGGBB, premultiplied. What a file that breaks off has, the rest clear; false where that is nothing. */
bool player_png_decode(const uint8_t *d, size_t n, void *pixels, int width, int height, int stride);
bool player_png_encode(const void *pixels, int width, int height, int stride, megler_gfx_write write, void *sink);

#endif
