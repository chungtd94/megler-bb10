/*
 * What the phone's keys type, small letters and capitals (app/bb10/keytext.h), tried on a PC: each way a phone may tell of Shift, with what comes into the field for it, the capitals of all alphabets
 * against the C library's, and then a million keys at random, after each of which what was typed must be the letter pressed or its capital, and that only for a reason.
 *
 *   gcc -Wall -Wextra -g -fsanitize=address,undefined -o keytext-test tools/keytext-test.c && ./keytext-test
 */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "../app/bb10/keytext.h"

static keytext K;
static long T = 100000;
static unsigned field[64];
static int n;
static int bad, tried;

/* The field, as keyboard.c has it: a Backspace and the letter where it is typed in the last one's place. */
static void typed(unsigned c, bool shift, bool caps, bool repeat)
{
    bool instead;
    const unsigned t = keytext_typed(&K, c, shift, caps, repeat, T, &instead);
    if (instead && n > 0) n--;
    if (t && n < 63) field[n++] = t;
}
static void fresh(bool keys) { memset(&K, 0, sizeof(K)); K.keys = keys; n = 0; T += 10000; }

/* A line of what is done: a letter is its key pressed and let go of; ^ Shift pressed, v let go of, = told of again; _ the same three of the row on the screen as (, ), -; +x a letter with Shift among its
 * modifiers, #x with Caps Lock, *x with both; ~x its key held, told of again five times; . half a second, , a tenth; < Backspace; | another field. */
static void keys(const char *s)
{
    for (; *s; s++) {
        T += 40;
        switch (*s) {
        case '^': keytext_shift(&K, true, false, false, T); break;
        case 'v': keytext_shift(&K, false, false, false, T); break;
        case '=': keytext_shift(&K, true, true, false, T); break;
        case '(': keytext_shift(&K, true, false, true, T); break;
        case ')': keytext_shift(&K, false, false, true, T); break;
        case '-': keytext_shift(&K, true, true, true, T); break;
        case '+': typed((unsigned char)*++s, true, false, false); break;
        case '#': typed((unsigned char)*++s, false, true, false); break;
        case '*': typed((unsigned char)*++s, true, true, false); break;
        case '~': { int i; s++; typed((unsigned char)*s, false, false, false); T += 460; for (i = 0; i < 5; i++) { T += 40; typed((unsigned char)*s, false, false, true); } break; }
        case '.': T += 500; break;
        case ',': T += 100; break;
        case '<': keytext_other(&K); if (n > 0) n--; break;
        case '|': keytext_field(&K, T); break;
        default: typed((unsigned char)*s, false, false, false); break;
        }
    }
}
static void is(int line, bool has_keys, const char *what, const char *want)
{
    char got[64];
    int i;
    fresh(has_keys);
    keys(what);
    for (i = 0; i < n; i++) got[i] = (char)field[i];
    got[n] = 0;
    tried++;
    if (strcmp(got, want)) bad++, printf("line %d: %s types \"%s\", not \"%s\"\n", line, what, got, want);
}
#define ON_KEYS(what, want) is(__LINE__, true, what, want)
#define ON_SCREEN(what, want) is(__LINE__, false, what, want)
#define IS(what) do { tried++; if (!(what)) bad++, printf("line %d: not so: %s\n", __LINE__, #what); } while (0)

static void cases(void)
{
    /* A Classic's Shift, held: in the letters' modifiers, as Alt is. */
    ON_KEYS("hello", "hello");
    ON_KEYS("^+hvello", "Hello");
    ON_KEYS("^+h+ivyou", "HIyou");
    ON_KEYS("^=====+hvello", "Hello");
    /* And where they had none of it. */
    ON_KEYS("^hvello", "Hello");
    ON_KEYS("^va^bcdve", "ABCDe");
    ON_KEYS("^va<^b..cd......ve", "BCDe");
    ON_KEYS("^va^b..c..d..e..fvg", "ABCDEFg");
    ON_KEYS("^va^......hello", "AHello");
    ON_KEYS("^va^bv^vcd", "ABCd");
    ON_KEYS("^v,^hiv.you", "HIyou");
    /* The key pressed while another app had them: the next press of it is remembered all the same. */
    ON_KEYS("^va+b^vcd", "ABCd");
    /* Pressed and let go of, then the letter. */
    ON_KEYS("^v,hello", "Hello");
    ON_KEYS("^v....hello ^vyou", "Hello You");
    ON_KEYS("^vHello", "Hello");
    ON_KEYS("^v you", " You");
    ON_KEYS("^v5you", "5you");
    ON_KEYS("^v<you", "You");
    /* Twice: all, until it is pressed again. */
    ON_KEYS("^v,^v,hello you^v.you", "HELLO YOUyou");
    ON_KEYS("^v..^v.hello", "HELLO");
    ON_KEYS("^v....^v.hello^v.you", "HELLOyou");
    ON_KEYS("^v,^v,^v,hello", "hello");
    ON_KEYS("^v,^v,hi^+tv.you", "HITyou");
    /* A thumb left on the key is no lock; on the row of a Passport it is. */
    ON_KEYS("^..=.=.=v,hello", "Hello");
    ON_KEYS("(..-.-.-),hello", "HELLO");
    ON_KEYS("(...),hello", "HELLO");
    ON_KEYS("(...),he(),llo", "HEllo");
    ON_KEYS("(),hello", "Hello");
    ON_KEYS("(),(),hello", "HELLO");
    ON_KEYS("()..()..hello", "hello");
    /* A Passport whose row has its Shift in the letters: by them alone, however often the row was touched. */
    ON_KEYS("+hello", "Hello");
    ON_KEYS("(),+hello", "Hello");
    ON_KEYS("(),+h+e+l()lo", "HELlo");
    ON_KEYS("(),+hello(),(),you", "Helloyou");
    ON_KEYS("(),+hello(..),#y#o#u", "HelloYOU");
    /* Its end never told: the letter after it alone. */
    ON_KEYS("^hello^you", "HelloYou");
    ON_KEYS("^,^,hello", "HELLO");
    /* A letter held is its capital, once. */
    ON_KEYS("~hello", "Hello");
    ON_KEYS("hell~o", "hellO");
    ON_KEYS("^v~h", "H");
    ON_KEYS("^+hv~e", "HE");
    ON_KEYS("~5", "555555");
    ON_KEYS("~ x", "      x");
    /* Caps Lock and Shift. */
    ON_KEYS("#a#b*cd", "ABcd");
    /* Another field. */
    ON_KEYS("^v,^v,hi.....|you", "HIyou");
    ON_KEYS("^v,|hello", "Hello");
    ON_KEYS("^v....|hello", "hello");
    ON_KEYS("^hv.....|ello", "Hello");
    /* A phone without keys: the keyboard on its screen types capitals itself, and a Bluetooth one's keys go on. */
    ON_SCREEN("Hello^v,^v,you()a", "Helloyoua");
    ON_SCREEN("+h#ello", "HEllo");
    ON_SCREEN("~hello", "hhhhhhello");
    ON_SCREEN("^v,hello", "hello");
}

/* Alt: what its keys have beside their letters, and what it is remembered for. */
static void alt(void)
{
    static const char keys[] = "qwertyuiopasdfghjklzxcvbnm", have[] = "#123()_-+@*456/:;'\"789?!,.";
    size_t i;
    for (i = 0; keys[i]; i++) IS(kx_alt((unsigned char)keys[i]) == (unsigned char)have[i] && kx_alt((unsigned char)keys[i] - 32u) == (unsigned char)have[i]);
    IS(!have[i] && !kx_alt(' ') && !kx_alt('1') && !kx_alt('$') && !kx_alt(0xE9) && !kx_alt(0) && !kx_alt(0xF0E9));
#define ALT(down) (T += 50, keytext_alt(&K, down, false, T))
    /* Touched once, twice, three times; told of again while it is held. */
    fresh(true); ALT(true); IS(K.alt == KX_ONCE); keytext_alt(&K, true, true, T); ALT(false); IS(K.alt == KX_ONCE); keytext_alt_done(&K); IS(K.alt == KX_SMALL);
    fresh(true); ALT(true); ALT(false); ALT(true); ALT(false); IS(K.alt == KX_ALL); keytext_alt_done(&K); IS(K.alt == KX_ALL); ALT(true); ALT(false); IS(K.alt == KX_SMALL);
    /* Held for what was typed: nothing is left of it. */
    fresh(true); ALT(true); keytext_alt_done(&K); keytext_alt_done(&K); ALT(false); IS(K.alt == KX_SMALL);
    fresh(true); ALT(true); ALT(false); ALT(true); keytext_alt_done(&K); ALT(false); IS(K.alt == KX_SMALL);
    /* Another field; and one that Alt was touched for just before. */
    fresh(true); ALT(true); ALT(false); T += 5000; keytext_field(&K, T); IS(K.alt == KX_SMALL);
    fresh(true); ALT(true); ALT(false); T += 500; keytext_field(&K, T); IS(K.alt == KX_ONCE);
    /* No phone's own keys: nothing. */
    fresh(false); ALT(true); ALT(false); IS(K.alt == KX_SMALL);
#undef ALT
}

static void held(void)
{
    bool in;
    /* The letter's key held, with something in between: nothing is taken away. */
    fresh(true);
    IS(keytext_typed(&K, 'a', false, false, false, T, &in) == 'a' && !in);
    keytext_other(&K);
    IS(keytext_typed(&K, 'a', false, false, true, T, &in) == 0 && !in);
    IS(keytext_typed(&K, 'a', false, false, false, T, &in) == 'a' && !in);
    keytext_field(&K, T);
    IS(keytext_typed(&K, 'a', false, false, true, T, &in) == 0 && !in);
    IS(keytext_typed(&K, 'a', false, false, false, T, &in) == 'a' && !in);
    IS(keytext_typed(&K, 'b', false, false, true, T, &in) == 0 && !in);
    IS(keytext_typed(&K, 'a', false, false, true, T, &in) == 0 && !in);
    /* The phone may have made it a capital itself. */
    IS(keytext_typed(&K, 'a', false, false, false, T, &in) == 'a' && !in);
    IS(keytext_typed(&K, 'A', false, false, true, T, &in) == 'A' && in);
    IS(keytext_typed(&K, 'A', false, false, true, T, &in) == 0 && !in);
    /* Letters of other alphabets, and what has no capital. */
    IS(keytext_typed(&K, 0x436, true, false, false, T, &in) == 0x416 && !in);
    IS(keytext_typed(&K, 0x451, false, false, false, T, &in) == 0x451 && !in);
    IS(keytext_typed(&K, 0x451, false, false, true, T, &in) == 0x401 && in);
    IS(keytext_typed(&K, 0x5D0, true, false, false, T, &in) == 0x5D0 && !in);
    IS(keytext_typed(&K, 0x5D0, false, false, true, T, &in) == 0x5D0 && !in);
    IS(keytext_typed(&K, 0x1F600, true, false, false, T, &in) == 0x1F600 && !in);
    /* Turkish. */
    K.dotted_i = true;
    IS(keytext_typed(&K, 'i', true, false, false, T, &in) == 0x130 && !in);
    IS(keytext_typed(&K, 0x131, true, false, false, T, &in) == 'I' && !in);
    IS(keytext_typed(&K, 'i', false, false, false, T, &in) == 'i' && !in);
    IS(keytext_typed(&K, 'i', false, false, true, T, &in) == 0x130 && in);
}

static void alphabets(void)
{
    static const struct { unsigned from, to; } whole[] = { { 0x20, 0x17E }, { 0x1A0, 0x1A5 }, { 0x1AF, 0x1B0 }, { 0x1CD, 0x1DC }, { 0x1DE, 0x1EF }, { 0x1F8, 0x21F }, { 0x386, 0x3CE }, { 0x400, 0x52F },
                                                           { 0x531, 0x586 }, { 0x1E00, 0x1E95 }, { 0x1EA0, 0x1EFF } };
    keytext k;
    unsigned c, i, pairs = 0;
    memset(&k, 0, sizeof(k));
    if (!setlocale(LC_ALL, "C.UTF-8") || towupper(0x436) != 0x416) { printf("the C library here has no capitals: the alphabets are not tried\n"); return; }
    for (c = 1; c < 0x20000; c++) {
        const unsigned big = kx_big(&k, c), small = kx_small(&k, c);
        if (big != c) {
            pairs++;
            IS(big == (unsigned)towupper((wint_t)c));
            IS(kx_big(&k, big) == big);
            IS(kx_small(&k, big) == c || c == 0x3C2 || c == 0x131);      /* (the sigma at a word's end; the i without a dot) */
        }
        if (small != c) IS(kx_big(&k, small) == c || c == 0x130);
    }
    for (i = 0; i < sizeof(whole) / sizeof(whole[0]); i++)
        for (c = whole[i].from; c <= whole[i].to; c++)
            if ((unsigned)towupper((wint_t)c) != c && kx_big(&k, c) == c && c != 0xB5) bad++, printf("%04x has no capital here, and has %04x\n", c, (unsigned)towupper((wint_t)c));
    printf("%u small letters have their capitals\n", pairs);
    tried++;
}

static void at_random(void)
{
    static const unsigned some[] = { 'a', 'b', 'Z', '1', ' ', 0x436, 0x416, 0x5D0, 'i' };
    unsigned r = 12345, last = 0, cap = 0, small = 0;
    int i;
    for (i = 0; i < 1000000; i++) {
        const bool phone = (i / 1000) % 3 != 2;
        bool in, shift, caps, repeat;
        unsigned c, t, what;
        if (i % 1000 == 0) fresh(phone), last = 0;
        r = r * 1103515245u + 12345u;
        what = (r >> 16) % 16;
        T += (r >> 8) % 300;
        c = some[(r >> 20) % (sizeof(some) / sizeof(some[0]))];
        shift = (r >> 24) % 8 == 0;
        caps = (r >> 25) % 16 == 0;
        repeat = (r >> 28) % 4 == 0;
        if (what == 0) { keytext_shift(&K, (r >> 5) & 1, (r >> 6) & 1, (r >> 7) & 1, T); last = 0; continue; }
        if (what == 1) { keytext_other(&K); last = 0; continue; }
        if (what == 2) { keytext_field(&K, T); last = 0; continue; }
        t = keytext_typed(&K, c, shift, caps, repeat, T, &in);
        if (t && t != c && t != kx_big(&K, c)) bad++, printf("%d: %x is typed as %x\n", i, c, t);
        if (in && !(repeat && last && kx_big(&K, last) == t && (last == c || kx_big(&K, last) == c))) bad++, printf("%d: %x in the place of %x\n", i, t, last);
        if (!t && !repeat) bad++, printf("%d: %x is lost\n", i, c);
        if (!phone && !shift && !caps && t != c) bad++, printf("%d: %x is typed as %x on a phone without keys\n", i, c, t);
        if (!repeat && shift != caps && t != kx_big(&K, c)) bad++, printf("%d: %x with Shift is %x\n", i, c, t);
        if (!repeat && shift && caps && t != c) bad++, printf("%d: %x with both is %x\n", i, c, t);
        if (t != c) cap++; else small++;
        last = t && !repeat && t == c && kx_big(&K, c) != c ? c : 0;
        if (bad > 20) return;
    }
    tried++;
    printf("a million keys at random: %u typed as another character, %u as they were\n", cap, small);
}

int main(void)
{
    cases();
    alt();
    held();
    alphabets();
    at_random();
    printf("%d tried, %d bad\n", tried, bad);
    return bad != 0;
}
