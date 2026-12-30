/*
 * What a finger means that goes over the phone's keys: a BlackBerry Passport's keyboard feels it (keys.c, which hears of it from Screen). BlackBerry 10's own apps scroll by it; in a text a swipe to the left
 * deletes the word before the cursor, and a double tap has the next slides move the cursor. An Android app knows none of that: it gets a finger on its screen that scrolls, or the keys that edit.
 *
 * A finger on the keys is there to type for the most part. So it means something only once it has gone further than a thumb does that looks for its key, with no key pressed since it came or just before,
 * and alone: two are two thumbs at work.
 *
 * Nothing here asks the phone anything. Places come in, in the pixels of the phone's screen held upright (only how far a finger went counts: where the keys lie to the screen is the phone's own),
 * and the time; what the app is to have goes out by keytouch_out. tools/keytouch-test.c tries it on a PC.
 */
#ifndef MEGLER_BB10_KEYTOUCH_H
#define MEGLER_BB10_KEYTOUCH_H

#include <stdbool.h>

typedef struct keytouch_out {
    void (*finger)(int phase, float x, float y);      /* on the app's surface: 0 down, 1 moved, 2 up, 3 taken back (Android's ACTION_CANCEL) */
    void (*arrow)(int key, int times);                /* the cursor's: Android's KEYCODE_DPAD_* */
    void (*delete_word)(void);
    void (*cursor)(bool on);                          /* the next slides are the cursor's, or no longer */
} keytouch_out;

enum { KT_NONE, KT_WAITS, KT_OVER, KT_SCROLLS, KT_WORD, KT_CURSOR };

typedef struct keytouch {
    keytouch_out out;
    /* The screen's width in the places' pixels; the app's surface as it is turned now, and its width with the phone upright; its pixels to an inch; how it is turned (0, 90, 180, 270: turn.c). */
    int screen_w, surface_w, surface_h, upright_w, density, angle;
    int state, id;
    unsigned there, on_screen;                        /* the fingers on the keys and those on the screen itself, a bit each, and when either was last told of */
    long there_at, on_screen_at;
    bool typing, second;                              /* a text field had the focus as it came; it came as the second tap of two */
    float x0, y0;                                     /* where it came, and when */
    long t0;
    long key_at, tap_at, cursor_until;                /* the last key pressed, the last tap's end, until when slides are the cursor's (0: none) */
    float tap_x, tap_y;
    bool upwards;                                     /* it scrolls up and down */
    float from, at, across, turned;                   /* the app's finger: where it began on its way and is, its place across that, how far ours had gone as it began */
    float step_x, step_y;                             /* how far of ours the cursor has gone */
} keytouch;

#define KT_KEY_QUIET 250                              /* ms after a key in which a finger that comes is still typing */
#define KT_TAP 250                                    /* a tap is no longer than this, */
#define KT_AGAIN 350                                  /* the second comes within this, */
#define KT_CURSOR_FOR 5000                            /* and slides are the cursor's until none has come for this long */
#define KT_WORD_WITHIN 700
#define KT_LOST 3000                                  /* a finger nothing is heard of for so long has gone, its end not told */

static float kt_abs(float v) { return v < 0 ? -v : v; }
static float kt_between(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* How far our finger has gone, as the user sees it, who holds the phone turned by `angle`: at 90 its right edge is up and the keys are at the right. */
static void kt_seen(const keytouch *k, float dx, float dy, float *ux, float *uy)
{
    *ux = k->angle == 90 ? dy : k->angle == 180 ? -dx : k->angle == 270 ? -dy : dx;
    *uy = k->angle == 90 ? -dx : k->angle == 180 ? -dy : k->angle == 270 ? dx : dy;
}

static void kt_cursor_off(keytouch *k)
{
    if (k->cursor_until && k->out.cursor) k->out.cursor(false);
    k->cursor_until = 0;
}

/* The app's finger let go of (2) or taken back (3). */
static void kt_leave(keytouch *k, int phase)
{
    if (k->state == KT_SCROLLS) k->out.finger(phase, k->upwards ? k->across : k->at, k->upwards ? k->at : k->across);
    k->state = k->there ? KT_OVER : KT_NONE;
}

static void kt_scroll_begin(keytouch *k, float ux, float uy)
{
    const float slop = 12.0f * (float)k->density / 160.0f;
    float along, size;
    k->upwards = kt_abs(uy) >= kt_abs(ux);
    along = k->upwards ? uy : ux;
    size = (float)(k->upwards ? k->surface_h : k->surface_w);
    /*
     * Up and down it begins where there is room for its way and a list for the most part, not at an app's bars, and above the line one types in; across on the side of the keys it came to,
     * but not at the very edge, where drawers and the marks of fast scrolling are.
     */
    k->from = size * (along < 0 ? (!k->upwards ? 0.80f : k->typing ? 0.60f : 0.72f) : k->upwards ? 0.28f : 0.20f);
    if (!k->upwards) k->across = (float)k->surface_h * 0.5f;
    else k->across = (float)k->surface_w * (k->angle == 0 && k->screen_w > 0 ? kt_between(k->x0 / (float)k->screen_w, 0.25f, 0.75f) : 0.5f);
    k->state = KT_SCROLLS;
    k->turned = along;
    k->out.finger(0, k->upwards ? k->across : k->from, k->upwards ? k->from : k->across);
    /* (At once as far as Android asks of a finger that scrolls, so that it is no tap and no long press.) */
    k->from += along < 0 ? -slop : slop;
    k->at = k->from;
    k->out.finger(1, k->upwards ? k->across : k->at, k->upwards ? k->at : k->across);
}

static void kt_scroll(keytouch *k, float ux, float uy)
{
    /* (The keyboard is as wide as the screen and a third as high: across it a pixel is one, up and down one and a half.) */
    const bool along_the_rows = k->upwards == (k->angle == 90 || k->angle == 270);
    const float size = (float)(k->upwards ? k->surface_h : k->surface_w), gone = (k->upwards ? uy : ux) - k->turned;
    const float scale = (k->screen_w > 0 ? (float)k->upright_w / (float)k->screen_w : 1.0f) * (along_the_rows ? 1.0f : 1.5f);
    const float at = kt_between(k->from + gone * scale, size * 0.03f, size * 0.97f);
    if (at == k->at) return;
    k->at = at;
    k->out.finger(1, k->upwards ? k->across : k->at, k->upwards ? k->at : k->across);
}

static void kt_cursor_moves(keytouch *k, float ux, float uy)
{
    const float wide = (float)k->screen_w / 36.0f, high = (float)k->screen_w / 14.0f, x = ux - k->step_x, y = uy - k->step_y;
    int n;
    if (wide <= 0) return;
    /* (One way at a time, the one it went further by its steps.) */
    if (kt_abs(x) / wide >= kt_abs(y) / high) {
        if ((n = (int)(x / wide)) == 0) return;
        k->out.arrow(n > 0 ? 22 : 21, n > 0 ? n : -n);
        k->step_x += (float)n * wide;
        k->step_y = uy;
    } else {
        if ((n = (int)(y / high)) == 0) return;
        k->out.arrow(n > 0 ? 20 : 19, n > 0 ? n : -n);
        k->step_y += (float)n * high;
        k->step_x = ux;
    }
}

/* A finger came to the keys; `typing`: a text field of the app has the focus. */
static void keytouch_down(keytouch *k, int id, float x, float y, long now, bool typing)
{
    const unsigned bit = 1u << (id & 31);
    if (k->there && now - k->there_at > KT_LOST) {
        k->there = 0;
        kt_leave(k, 3);
    }
    if (k->on_screen && now - k->on_screen_at > KT_LOST) k->on_screen = 0;
    k->there_at = now;
    k->there |= bit;
    if (k->there != bit) {
        kt_leave(k, 2);
        return;
    }
    kt_leave(k, 3);                                   /* (one whose end was not told) */
    k->id = id;
    k->x0 = x;
    k->y0 = y;
    k->t0 = now;
    k->typing = typing;
    if (k->cursor_until && (!typing || now > k->cursor_until)) kt_cursor_off(k);
    k->second = typing && k->tap_at && now - k->tap_at <= KT_AGAIN && kt_abs(x - k->tap_x) < (float)k->screen_w / 8.0f && kt_abs(y - k->tap_y) < (float)k->screen_w / 8.0f;
    k->tap_at = 0;
    k->step_x = k->step_y = 0;
    k->state = k->on_screen || (k->key_at && now - k->key_at < KT_KEY_QUIET) ? KT_OVER : KT_WAITS;
}

static void keytouch_move(keytouch *k, int id, float x, float y, long now)
{
    float ux, uy;
    k->there_at = now;
    if (id != k->id || k->state == KT_NONE || k->state == KT_OVER) return;
    kt_seen(k, x - k->x0, y - k->y0, &ux, &uy);
    if (k->state == KT_WAITS) {
        const float need = (float)k->screen_w / (k->typing && !k->cursor_until ? 12.0f : 20.0f);
        if (kt_abs(ux) < need && kt_abs(uy) < need) return;
        if (k->cursor_until) k->state = KT_CURSOR;
        else if (!k->typing || kt_abs(uy) >= kt_abs(ux)) kt_scroll_begin(k, ux, uy);
        else k->state = ux < 0 ? KT_WORD : KT_OVER;
    }
    if (k->state == KT_SCROLLS) kt_scroll(k, ux, uy);
    else if (k->state == KT_CURSOR) {
        k->cursor_until = now + KT_CURSOR_FOR;
        kt_cursor_moves(k, ux, uy);
    }
}

static void keytouch_up(keytouch *k, int id, float x, float y, long now)
{
    k->there &= ~(1u << (id & 31));
    if (id == k->id && k->state != KT_NONE && k->state != KT_OVER) {
        float ux, uy;
        keytouch_move(k, id, x, y, now);
        kt_seen(k, x - k->x0, y - k->y0, &ux, &uy);
        if (k->state == KT_WORD && ux <= -(float)k->screen_w / 5.0f && kt_abs(uy) < -ux / 2.0f && now - k->t0 <= KT_WORD_WITHIN) k->out.delete_word();
        if (k->state == KT_WAITS && now - k->t0 <= KT_TAP) {
            if (k->second) {
                if (!k->cursor_until && k->out.cursor) k->out.cursor(true);
                k->cursor_until = now + KT_CURSOR_FOR;
            } else {
                k->tap_at = now;
                k->tap_x = x;
                k->tap_y = y;
            }
        }
        kt_leave(k, 2);
    }
    if (!k->there) k->state = KT_NONE;
}

/* A key was pressed: the finger types. */
static void keytouch_key(keytouch *k, long now)
{
    k->key_at = now ? now : 1;
    k->tap_at = 0;
    kt_cursor_off(k);
    kt_leave(k, 3);
}

/* No finger is there any more, whatever was told of them. */
static void keytouch_gone(keytouch *k)
{
    k->there = k->on_screen = 0;
    k->tap_at = 0;
    kt_leave(k, 3);
}

/* A finger on the screen itself, as megler_touch tells of it: that one is the app's own. */
static void keytouch_screen(keytouch *k, int phase, int id, long now)
{
    const unsigned bit = 1u << (id & 31);
    k->on_screen_at = now;
    if (phase == 0) {
        k->on_screen |= bit;
        kt_leave(k, 2);
    } else if (phase != 1) k->on_screen &= ~bit;
}

#endif
