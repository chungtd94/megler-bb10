/* JPEG, read and written (jpeg.c), for images.c. */
#ifndef PLAYER_JPEG_H
#define PLAYER_JPEG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "megler.h"

bool player_jpeg_is(const uint8_t *d, size_t n);
bool player_jpeg_size(const uint8_t *d, size_t n, int *w, int *h);
/* The picture at w x h, or `part` of it (left, top, right, bottom in its own pixels), `stride` bytes a row: 32-bit 0xAARRGGBB. */
bool player_jpeg_decode(const uint8_t *d, size_t n, const int *part, void *pixels, int w, int h, int stride);
bool player_jpeg_encode(const void *pixels, int w, int h, int stride, int quality, megler_gfx_write write, void *sink);

#endif
