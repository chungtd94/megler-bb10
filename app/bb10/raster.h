/* Shapes with smooth edges (raster.c): how much of each pixel a path covers, filled or stroked. */
#ifndef PLAYER_RASTER_H
#define PLAYER_RASTER_H

#include <stdbool.h>
#include <stdint.h>

#include "megler.h"

/* `len` pixels of row y from x on, each covered so much: 1 to 255. */
typedef void (*player_span_fn)(void *user, int y, int x, int len, uint8_t coverage);
/*
 * The path (megler.h, draw_path's; `fill` its rule) through the matrix, filled and stroked as the paint's style, width, cap, join and miter limit say (NULL: filled),
 * within `clip` (left, top, right, bottom, in pixels), its spans to `fn`; one that is filled and stroked comes twice over where the two meet. False where it could
 * not be done -- some of it may have been handed over --: a path of more than some ten thousand points, or no FreeType.
 */
bool player_raster(const float *path, int count, int fill, const megler_gfx_paint *paint, const float *m, const int *clip, player_span_fn fn, void *user);
/* The pixels it can touch, as numbers that are not whole: left, top, right, bottom. All 0 for a path with nothing in it. */
void player_raster_bounds(const float *path, int count, const megler_gfx_paint *paint, const float *m, float *box);
/* The same into `px`, a byte a pixel of `box`, rows `stride` apart, all 0 before. */
bool player_raster_mask(const float *path, int count, int fill, const megler_gfx_paint *paint, const float *m, const int *box, uint8_t *px, int stride);

#endif
