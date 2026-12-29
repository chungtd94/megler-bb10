/*
 * Writing whose letters join (Arabic), move and merge (India's), stack (Thai) or stand right to left, and emoji of several characters
 * (a flag, a family, a skin's colour): shaped by the phone's own HarfBuzz, libharfbuzzng.so.0 (0.9.39), which its browser shapes
 * with, and put in order by its ICU's bidi, both opened as the first such text comes. The SDK has no header of the first, and
 * the library no functions of its own for a font's glyphs: what it asks of a font is answered here by FreeType. On a phone without
 * them each character is drawn by itself, as all text is that needs none of this (gfx.c, lay_out).
 */
#include "player.h"
#include "text.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include FT_TRUETYPE_TABLES_H

/* (HarfBuzz's own types, as its ABI has had them since 0.9.) */
typedef struct { uint32_t codepoint, mask, cluster, var1, var2; } hb_info;
typedef struct { int32_t x_advance, y_advance, x_offset, y_offset; uint32_t var; } hb_position;
typedef int (*hb_glyph_fn)(void *font, void *data, uint32_t unicode, uint32_t variation, uint32_t *glyph, void *user);
typedef int32_t (*hb_advance_fn)(void *font, void *data, uint32_t glyph, void *user);
typedef void *(*hb_table_fn)(void *face, uint32_t tag, void *user);

#define HB(X)                                                                          \
    X(void *, hb_blob_create, (const char *, unsigned, int, void *, void (*)(void *))) \
    X(void *, hb_face_create_for_tables, (hb_table_fn, void *, void *))                \
    X(void, hb_face_set_upem, (void *, unsigned))                                      \
    X(void *, hb_font_create, (void *))                                                \
    X(void, hb_font_set_scale, (void *, int, int))                                     \
    X(void *, hb_font_funcs_create, (void))                                            \
    X(void, hb_font_funcs_set_glyph_func, (void *, hb_glyph_fn, void *, void *))       \
    X(void, hb_font_funcs_set_glyph_h_advance_func, (void *, hb_advance_fn, void *, void *)) \
    X(void, hb_font_set_funcs, (void *, void *, void *, void *))                       \
    X(void *, hb_buffer_create, (void))                                                \
    X(void, hb_buffer_clear_contents, (void *))                                        \
    X(void, hb_buffer_add_utf16, (void *, const uint16_t *, int, unsigned, int))       \
    X(void, hb_buffer_guess_segment_properties, (void *))                              \
    X(void, hb_buffer_set_direction, (void *, int))                                    \
    X(void, hb_shape, (void *, void *, const void *, unsigned))                        \
    X(hb_info *, hb_buffer_get_glyph_infos, (void *, unsigned *))                      \
    X(hb_position *, hb_buffer_get_glyph_positions, (void *, unsigned *))
#define HB_DECLARE(ret, name, args) static ret (*p_##name) args;
HB(HB_DECLARE)

static bool hb_load(void)
{
    static int state;
    void *lib;
    if (state) return state > 0;
    state = -1;
    lib = dlopen("libharfbuzzng.so.0", RTLD_NOW);
    if (!lib) {
        player_log("text: no HarfBuzz on this phone (%s): letters that join are drawn each by itself", dlerror());
        return false;
    }
#define HB_FIND(ret, name, args)                                                  \
    if (!(p_##name = (ret(*) args)dlsym(lib, #name))) {                           \
        player_log("text: the phone's HarfBuzz has no %s: it is not used", #name); \
        return false;                                                             \
    }
    HB(HB_FIND)
    state = 1;
    return true;
}

static void *of_table(void *hbface, uint32_t tag, void *user)
{
    face *f = (face *)user;
    FT_ULong len = 0;
    char *b;
    (void)hbface;
    if (FT_Load_Sfnt_Table(f->ft, tag, 0, NULL, &len) != 0 || !len || !(b = (char *)malloc(len))) return NULL;
    if (FT_Load_Sfnt_Table(f->ft, tag, 0, (FT_Byte *)b, &len) != 0) {
        free(b);
        return NULL;
    }
    return p_hb_blob_create(b, (unsigned)len, 2 /* writable */, b, free);
}

static int of_glyph(void *font, void *data, uint32_t unicode, uint32_t variation, uint32_t *glyph, void *user)
{
    face *f = (face *)data;
    FT_UInt g = 0;
    (void)font;
    (void)user;
    if (variation) g = FT_Face_GetCharVariantIndex(f->ft, unicode, variation);
    else g = FT_Get_Char_Index(f->ft, unicode);
    *glyph = g;
    return g != 0;
}

static int32_t of_advance(void *font, void *data, uint32_t glyph, void *user)
{
    (void)font;
    (void)user;
    return (int32_t)text_advance((face *)data, glyph);
}

static void *font_of(face *f)
{
    static void *funcs;
    void *hbface;
    if (f->hb) return f->hb == (void *)-1 ? NULL : f->hb;
    f->hb = (void *)-1;
    if (!funcs) {
        funcs = p_hb_font_funcs_create();
        p_hb_font_funcs_set_glyph_func(funcs, of_glyph, NULL, NULL);
        p_hb_font_funcs_set_glyph_h_advance_func(funcs, of_advance, NULL, NULL);
    }
    hbface = p_hb_face_create_for_tables(of_table, f, NULL);
    if (!hbface) return NULL;
    p_hb_face_set_upem(hbface, (unsigned)f->em);
    f->hb = p_hb_font_create(hbface);
    if (!f->hb) {
        f->hb = (void *)-1;
        return NULL;
    }
    p_hb_font_set_scale(f->hb, f->em, f->em);
    p_hb_font_set_funcs(f->hb, funcs, f, NULL);
    return f->hb;
}

int shape_run(face *f, const uint16_t *text, int count, int start, int len, bool rtl, shaped *out, int cap)
{
    static void *buffer;
    void *font;
    hb_info *in;
    hb_position *at;
    unsigned n = 0, i;
    if (!hb_load() || !(font = font_of(f))) return -1;
    if (!buffer && !(buffer = p_hb_buffer_create())) return -1;
    p_hb_buffer_clear_contents(buffer);
    p_hb_buffer_add_utf16(buffer, text, count, (unsigned)start, len);
    p_hb_buffer_set_direction(buffer, rtl ? 5 : 4);
    p_hb_buffer_guess_segment_properties(buffer);
    p_hb_shape(font, buffer, NULL, 0);
    in = p_hb_buffer_get_glyph_infos(buffer, &n);
    at = p_hb_buffer_get_glyph_positions(buffer, &n);
    if ((int)n > cap) n = (unsigned)cap;
    for (i = 0; i < n; i++) {
        out[i].glyph = in[i].codepoint;
        out[i].unit = (int)in[i].cluster;
        out[i].advance = (float)at[i].x_advance;
        out[i].dx = (float)at[i].x_offset;
        out[i].dy = (float)at[i].y_offset;
    }
    return (int)n;
}

/* ------------------------------------------------------------------------------------------------- directions */

static bool rightward_only(const uint16_t *text, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        const uint16_t c = text[i];
        if ((c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFE) || c == 0x200F || (c >= 0x202A && c <= 0x202E) ||
            (c >= 0x2066 && c <= 0x2069) || (c >= 0xD802 && c <= 0xD803) || c == 0xD83A || c == 0xD83B)
            return false;
    }
    return true;
}

int shape_directions(const uint16_t *text, int count, bool leftward, direction_run *out, int cap)
{
    static void *(*open_)(void);
    static void (*set_)(void *, const uint16_t *, int32_t, uint8_t, uint8_t *, int *);
    static int32_t (*runs_)(void *, int *);
    static int (*run_)(void *, int32_t, int32_t *, int32_t *);
    static void *bidi;
    static bool tried;
    int error = 0, n, i;
    if (cap < 1 || count <= 0) return 0;
    out[0].start = 0;
    out[0].len = count;
    out[0].rtl = false;
    if (!leftward && rightward_only(text, count)) return 1;
    if (!tried) {
        /* (BlackBerry's ICU, 4.9, is built without the version in its functions' names.) */
        void *lib = dlopen("libicuuc.so.49", RTLD_NOW);
        tried = true;
        if (!lib) lib = dlopen("libicuuc.so", RTLD_NOW);
        if (lib) {
            open_ = (void *(*)(void))dlsym(lib, "ubidi_open");
            set_ = (void (*)(void *, const uint16_t *, int32_t, uint8_t, uint8_t *, int *))dlsym(lib, "ubidi_setPara");
            runs_ = (int32_t(*)(void *, int *))dlsym(lib, "ubidi_countRuns");
            run_ = (int (*)(void *, int32_t, int32_t *, int32_t *))dlsym(lib, "ubidi_getVisualRun");
            if (open_ && set_ && runs_ && run_) bidi = open_();
        }
        if (!bidi) player_log("text: the phone's ICU is not to be had (%s): a line right to left is taken whole", lib ? "a function of its bidi is missing" : dlerror());
    }
    if (!bidi) {
        out[0].rtl = !rightward_only(text, count);
        return 1;
    }
    set_(bidi, text, count, leftward ? 1 : 0, NULL, &error);
    n = error > 0 ? 0 : runs_(bidi, &error);
    if (error > 0 || n <= 0 || n > cap) return 1;
    for (i = 0; i < n; i++) {
        int32_t start = 0, len = 0;
        out[i].rtl = run_(bidi, i, &start, &len) != 0;
        out[i].start = (int)start;
        out[i].len = (int)len;
    }
    return n;
}
