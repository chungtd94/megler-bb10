/* The canvases drawn in memory, smooth (smooth.c). */
#ifndef PLAYER_SMOOTH_H
#define PLAYER_SMOOTH_H

#include "megler.h"

/* The host's drawing of shapes and pictures, and its clips by a shape, by smooth.c's: `h` the stand-in's with the shell's shaders in it. */
void player_smooth_host(megler_gfx_host *h);
/* A rectangle with round corners as a path into `o` (an oval: radii of half its size; no radii: a rectangle): how many floats. */
#define PLAYER_ROUND_FLOATS 48
int player_smooth_round(float *o, float l, float t, float r, float b, float rx, float ry);

#endif
