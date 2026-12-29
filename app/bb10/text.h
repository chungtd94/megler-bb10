/*
 * What the parts of the player's text share: faces (gfx.c), pictures for letters (emoji.c) and the shaping of writing whose letters join,
 * move or stand right to left (shape.c). All of it under gfx.c's g_ft_lock.
 */
#ifndef MEGLER_BB10_TEXT_H
#define MEGLER_BB10_TEXT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ft2build.h>
#include FT_FREETYPE_H

typedef struct pictures pictures;

typedef struct face {
    FT_Face ft;
    void *data;                                  /* the bytes of a face made from an app's file */
    float *advances;                             /* per glyph, in font units; NAN not yet asked */
    int nglyphs;
    int em;                                      /* the em's units */
    pictures *pics;                              /* a font of pictures (colour emoji): NULL for one of outlines */
    void *hb;                                    /* HarfBuzz's font of it, once shaped with (shape.c); (void *)-1 where it has none */
} face;

float text_advance(face *f, FT_UInt glyph);      /* in the em's units */

/* emoji.c: a font whose glyphs are PNG pictures (CBDT and CBLC, Android's NotoColorEmoji.ttf). */
pictures *pictures_open(const uint8_t *font, size_t size, int *em);
/* FreeType's face of such a font, for its characters' glyphs, where FreeType itself will not have it: NULL when it is none. */
FT_Face pictures_face(FT_Library ft, const uint8_t *font, size_t size);
float pictures_advance(pictures *p, FT_UInt glyph);
/*
 * A glyph's picture `w` x `h` pixels large, premultiplied B, G, R, A, scaled once and kept; NULL when it has none. The id and the version
 * tell it apart for a copy of it elsewhere (gpu.c's textures).
 */
const void *pictures_image(pictures *p, FT_UInt glyph, int w, int h, uint32_t *id, uint32_t *version);
/* Where it goes from the pen, in ems: its left, its top above the baseline, its width and height. False when the glyph has no picture. */
bool pictures_box(pictures *p, FT_UInt glyph, float *left, float *top, float *w, float *h);
/* A picture font's bytes decoded: set by gfx.c. */
extern bool (*pictures_decode)(const void *png, size_t size, void *pixels, int w, int h, int stride);

/* shape.c */
typedef struct shaped {
    FT_UInt glyph;
    int unit;                                    /* the first code unit of the cluster it draws */
    float advance, dx, dy;                       /* in the em's units; dy up */
} shaped;
/* The runs of one direction, in the order they stand from left to right: the text's `start` and `len`, and whether it runs right to left. `leftward`: the text is
 * part of a line that goes from right to left (MEGLER_GFX_TEXT_RTL), which says where its spaces and marks stand. */
typedef struct direction_run { int start, len; bool rtl; } direction_run;
int shape_directions(const uint16_t *text, int count, bool leftward, direction_run *out, int cap);
/* A run of one face, direction and writing, shaped: its glyphs from left to right, at most `cap`; -1 where the phone has no HarfBuzz. */
int shape_run(face *f, const uint16_t *text, int count, int start, int len, bool rtl, shaped *out, int cap);
#endif
