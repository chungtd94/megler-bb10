/*
 * What a letter of the phone's keys is typed as: small, or its capital. BlackBerry 10's own text fields hand every key to the phone's input method, and that knows how capitals are typed: Shift touched makes
 * the next letter one, two touches or a long one all of them till it is touched again, Shift held those typed meanwhile, and a letter's key held turns the letter into its capital. An app of Screen's
 * gets the keys as they are (keyboard.c): a small letter, with Shift among the event's modifiers or in an event of its own before it.
 *
 * Which of the two a phone does differs. A Classic, a Q10 and a Q5 have a Shift key. A Passport has none: its Shift is in the row that BlackBerry's keyboard shows on the screen above the keys. So both are
 * taken: what the modifiers say is so, on any phone and any keyboard; and where the phone has keys of its own, Shift pressed and let go of is remembered for the letter that comes next, until the phone
 * is seen to remember it by itself.
 *
 * Alt is theirs too, on the phones that have it: held, the keys tell of the number or sign printed on them by themselves; touched and let go of, nothing says so to an app (as vietsman saw on a Classic), and
 * it is remembered here as Shift is.
 *
 * Nothing here asks the phone anything: keys and the time come in, the character to type goes out. tools/keytext-test.c tries it on a PC.
 */
#ifndef MEGLER_BB10_KEYTEXT_H
#define MEGLER_BB10_KEYTEXT_H

#include <stdbool.h>
#include <stddef.h>

enum { KX_SMALL, KX_ONCE, KX_ALL };              /* what Shift has the next letter be: small, a capital, a capital as all after it */

typedef struct keytext {
    bool keys;                                   /* the phone has keys of its own */
    bool dotted_i;                               /* Turkish, Azerbaijani: the capital of i has a dot, the small letter of I none */
    int next;                                    /* KX_* */
    bool down, used, ends;                       /* Shift is held; with something typed since; that it is let go of is told, on this phone */
    bool row, told;                              /* it is the row's on the screen, no key; and the letters have it among their modifiers: nothing is to be remembered for it */
    long at, alive;                              /* when Shift was last pressed, and last heard of while it is held */
    unsigned last;                               /* the small letter just typed, with nothing since: its capital, if its key stays down */
    int alt;                                     /* KX_*, of Alt: the next key itself, its other character, that as all after it */
    bool alt_used;                               /* something was typed since Alt was last pressed */
    long alt_at;                                 /* when that was */
} keytext;

#define KX_TWICE 500                             /* ms within which a second touch of the row's Shift is for all letters; after them it takes the first back (a key's is for all of them whenever it comes) */
#define KX_LONG 600                              /* a touch of the row's Shift that is as long is for all letters */
#define KX_ALIVE 2500                            /* Shift is held no longer when nothing was typed with it for so long: its end was not told */
#define KX_JUST 1500                             /* Shift touched so shortly before a field is there is for the field */

/*
 * The letters that have a capital, by their code points: from, to, what to add for the capital, and 2 where only every second one is a small letter. Latin with its accents (Vietnamese ones too), Greek,
 * Cyrillic, Armenian: what BlackBerry had keyboards for and has two cases.
 */
static const struct { unsigned short from, to; short add; unsigned char step; } kx_letters[] = {
    { 'a', 'z', -32, 1 }, { 0xE0, 0xF6, -32, 1 }, { 0xF8, 0xFE, -32, 1 }, { 0xFF, 0xFF, 121, 1 },
    { 0x101, 0x12F, -1, 2 }, { 0x133, 0x137, -1, 2 }, { 0x13A, 0x148, -1, 2 }, { 0x14B, 0x177, -1, 2 }, { 0x17A, 0x17E, -1, 2 },
    { 0x1A1, 0x1A5, -1, 2 }, { 0x1B0, 0x1B0, -1, 1 }, { 0x1CE, 0x1DC, -1, 2 }, { 0x1DF, 0x1EF, -1, 2 }, { 0x1F9, 0x21F, -1, 2 },
    { 0x3AC, 0x3AC, -38, 1 }, { 0x3AD, 0x3AF, -37, 1 }, { 0x3B1, 0x3C1, -32, 1 }, { 0x3C3, 0x3CB, -32, 1 }, { 0x3C2, 0x3C2, -31, 1 }, { 0x3CC, 0x3CC, -64, 1 }, { 0x3CD, 0x3CE, -63, 1 },
    { 0x430, 0x44F, -32, 1 }, { 0x450, 0x45F, -80, 1 }, { 0x461, 0x481, -1, 2 }, { 0x48B, 0x4BF, -1, 2 }, { 0x4C2, 0x4CE, -1, 2 }, { 0x4CF, 0x4CF, -15, 1 }, { 0x4D1, 0x52F, -1, 2 },
    { 0x561, 0x586, -48, 1 }, { 0x1E01, 0x1E95, -1, 2 }, { 0x1EA1, 0x1EFF, -1, 2 },
};

/* A small letter's capital, a capital's small letter; the character itself where it has none. */
static unsigned kx_big(const keytext *k, unsigned c)
{
    size_t i;
    if (c == 'i' && k->dotted_i) return 0x130;
    if (c == 0x131) return 'I';
    for (i = 0; i < sizeof(kx_letters) / sizeof(kx_letters[0]); i++)
        if (c >= kx_letters[i].from && c <= kx_letters[i].to && (c - kx_letters[i].from) % kx_letters[i].step == 0) return (unsigned)((int)c + kx_letters[i].add);
    return c;
}

static unsigned kx_small(const keytext *k, unsigned c)
{
    size_t i;
    if (c == 0x130) return 'i';
    if (c == 'I' && k->dotted_i) return 0x131;
    for (i = 0; i < sizeof(kx_letters) / sizeof(kx_letters[0]); i++) {
        const unsigned s = (unsigned)((int)c - kx_letters[i].add);
        if (s >= kx_letters[i].from && s <= kx_letters[i].to && (s - kx_letters[i].from) % kx_letters[i].step == 0) return s;
    }
    return c;
}

/*
 * The other character of a key of the phone's own, what Alt has it type: a Classic's, a Q10's and a Q5's, as BlackBerry 10's keymap for them has it. By the letter the phone tells of, whichever letters change
 * places for its user: the key's place has it. 0: none.
 */
static unsigned kx_alt(unsigned c)
{
    static const char with[] = "q#w1e2r3t(y)u_i-o+p@a*s4d5f6g/h:j;k'l\"z7x8c9v?b!n,m.";
    const char *p;
    if (c >= 'A' && c <= 'Z') c += 32;
    for (p = with; *p; p += 2) if ((unsigned char)p[0] == c) return (unsigned char)p[1];
    return 0;
}

/* Shift itself, pressed (again and again while it is held: `repeat`) or let go of; `row`: it is no key but the row's on the screen. */
static void keytext_shift(keytext *k, bool down, bool repeat, bool row, long now)
{
    k->last = 0;
    if (!k->keys) return;
    if (!down) {
        if (!k->down) return;
        k->down = false;
        k->ends = true;
        /* It was held for what was typed meanwhile; or for nothing: on the row that is for all letters, on a key one may only have rested a thumb. */
        if (k->used) k->next = KX_SMALL;
        else if (row && k->next != KX_SMALL && now - k->at >= KX_LONG) k->next = KX_ALL;
        return;
    }
    k->alive = now;
    if (repeat) return;
    k->down = true;
    k->used = false;
    k->row = row;
    k->next = k->next == KX_SMALL ? KX_ONCE : k->next == KX_ONCE && (!row || now - k->at <= KX_TWICE) ? KX_ALL : KX_SMALL;
    k->at = now;
}

/* Alt itself, pressed or let go of: once for the next key, a second time before one comes for all of them, a third for none; held, for what is typed meanwhile. */
static void keytext_alt(keytext *k, bool down, bool repeat, long now)
{
    k->last = 0;
    if (!k->keys || repeat) return;
    if (!down) {
        if (k->alt_used) k->alt = KX_SMALL;
        return;
    }
    k->alt = k->alt == KX_SMALL ? KX_ONCE : k->alt == KX_ONCE ? KX_ALL : KX_SMALL;
    k->alt_used = false;
    k->alt_at = now;
}

/* A key was typed, whatever of: Alt touched for it is done with. */
static void keytext_alt_done(keytext *k)
{
    k->alt_used = true;
    if (k->alt == KX_ONCE) k->alt = KX_SMALL;
}

/*
 * A character of the keys, pressed or, while its key is held, told of again (`repeat`), with Shift or Caps Lock among its modifiers or without: what is to be typed, 0 for nothing; with *instead in the
 * place of the letter typed last.
 */
static unsigned keytext_typed(keytext *k, unsigned c, bool shift, bool caps, bool repeat, long now, bool *instead)
{
    const unsigned big = kx_big(k, c), was = k->last;
    const bool small = big != c, letter = small || kx_small(k, c) != c;
    bool held, up;
    *instead = false;
    k->last = 0;
    if (repeat) {
        if (!k->keys || !letter) return c;
        if (!was || (was != c && was != kx_small(k, c))) return 0;
        *instead = true;
        return kx_big(k, was);
    }
    if (k->down && now - k->alive > KX_ALIVE) k->down = false;
    held = k->down && k->ends;
    if (k->down) {
        k->used = true;
        k->alive = now;
    }
    /* (With nobody holding it. A Shift key may have gone down while another app had the keys, and says nothing of the kind.) */
    if ((shift || caps) && letter && k->row && k->ends && !k->down) k->told = true;
    if (shift != caps) up = true;
    else if (shift) up = false;                  /* (Shift with Caps Lock on: each undoes the other, and the character is as it came) */
    else up = !k->told && (k->next != KX_SMALL || held);
    if (k->next == KX_ONCE && c != ' ') k->next = KX_SMALL;
    if (small && !up) k->last = c;
    return small && up ? big : c;
}

/* A key that types nothing: an arrow, Backspace, Enter. */
static void keytext_other(keytext *k)
{
    k->last = 0;
    if (k->down) k->used = true;
}

/* Another text field, or none. */
static void keytext_field(keytext *k, long now)
{
    k->last = 0;
    k->down = false;
    if (now - k->at > KX_JUST) k->next = KX_SMALL;
    if (now - k->alt_at > KX_JUST) k->alt = KX_SMALL;
}

#endif
