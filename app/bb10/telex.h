/*
 * Vietnamese typed on a keyboard of plain letters, by Telex: aa is â, dd is đ, s after a syllable is its sharp tone ("tieesng vieejt", "tiếng việt"). BlackBerry 10's own text fields have it of the phone's input
 * method; an app of Screen's gets the letters alone (keyboard.c). On by the setting megler.telex, in fields of plain text.
 *
 * What was typed of a word is kept, and the word is made of it anew with each letter, so a mark may come right after its letter or at the word's end ("vieetj", "vietej"). A mark typed twice takes itself back
 * and leaves the letter, and the rest of the word is as it is typed ("tesst", "test"). What cannot be a Vietnamese syllable, nor become one, is what was typed: "window" and "wifi" are typed as they are. (And
 * Backspace takes back the letter that made it so: "á", h, "ash", Backspace, "á".)
 *
 * The tone's place is the one of the older spelling ("hòa", "thúy"), as the common programs have it.
 *
 * Nothing here asks the phone anything: a letter comes in; how many characters before the cursor go, and what is typed in their place, comes out. tools/telex-test.c tries it on a PC.
 */
#ifndef MEGLER_BB10_TELEX_H
#define MEGLER_BB10_TELEX_H

#include "keytext.h"

enum { TX_MOST = 20 };                           /* a longer word is no Vietnamese one */
enum { TX_PLAIN, TX_HAT, TX_BREVE, TX_HORN, TX_BAR };        /* a letter's mark: â, ă, ơ, đ */

typedef struct telex {
    unsigned raw[2 * TX_MOST + 2];               /* the letters typed of the word before the cursor */
    int nraw;
    unsigned word[2 * TX_MOST + 2];              /* and what they made, as it is in the field */
    int n;
    bool off;                                    /* the word goes on that is before the cursor, and is typed as it comes: too long, or changed to what nobody types so */
} telex;

typedef struct tx_letter { char base; unsigned char mark, big; } tx_letter;
typedef struct tx_word { tx_letter l[2 * TX_MOST + 2]; int n, tone; bool undone; } tx_word;

/* The vowels with each tone: none, s, f, r, x, j. */
static const struct { char base; unsigned char mark; unsigned short with[6]; } tx_vowels[] = {
    { 'a', TX_PLAIN, { 'a', 0xE1, 0xE0, 0x1EA3, 0xE3, 0x1EA1 } }, { 'a', TX_BREVE, { 0x103, 0x1EAF, 0x1EB1, 0x1EB3, 0x1EB5, 0x1EB7 } }, { 'a', TX_HAT, { 0xE2, 0x1EA5, 0x1EA7, 0x1EA9, 0x1EAB, 0x1EAD } },
    { 'e', TX_PLAIN, { 'e', 0xE9, 0xE8, 0x1EBB, 0x1EBD, 0x1EB9 } }, { 'e', TX_HAT, { 0xEA, 0x1EBF, 0x1EC1, 0x1EC3, 0x1EC5, 0x1EC7 } }, { 'i', TX_PLAIN, { 'i', 0xED, 0xEC, 0x1EC9, 0x129, 0x1ECB } },
    { 'o', TX_PLAIN, { 'o', 0xF3, 0xF2, 0x1ECF, 0xF5, 0x1ECD } }, { 'o', TX_HAT, { 0xF4, 0x1ED1, 0x1ED3, 0x1ED5, 0x1ED7, 0x1ED9 } }, { 'o', TX_HORN, { 0x1A1, 0x1EDB, 0x1EDD, 0x1EDF, 0x1EE1, 0x1EE3 } },
    { 'u', TX_PLAIN, { 'u', 0xFA, 0xF9, 0x1EE7, 0x169, 0x1EE5 } }, { 'u', TX_HORN, { 0x1B0, 0x1EE9, 0x1EEB, 0x1EED, 0x1EEF, 0x1EF1 } }, { 'y', TX_PLAIN, { 'y', 0xFD, 0x1EF3, 0x1EF7, 0x1EF9, 0x1EF5 } },
};
static const char tx_tones[] = " sfrxj";

static bool tx_vowel(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y'; }
static bool tx_letter_of(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/* The word's vowels, from *from to *to: without the u of "qu" and the i of "gi" where another vowel follows, which are of the consonant. False: it has none. */
static bool tx_middle(const tx_word *w, int *from, int *to)
{
    int i = 0, k;
    while (i < w->n && !tx_vowel(w->l[i].base)) i++;
    for (k = i; k < w->n && tx_vowel(w->l[k].base); k++) { }
    if (i && k - i > 1 && ((w->l[i - 1].base == 'q' && w->l[i].base == 'u') || (i == 1 && w->l[0].base == 'g' && w->l[1].base == 'i')) && !w->l[i].mark) i++;
    *from = i;
    *to = k;
    return k > i;
}

static void tx_add(tx_word *w, char base, bool big)
{
    w->l[w->n].base = base;
    w->l[w->n].mark = TX_PLAIN;
    w->l[w->n++].big = big;
}

/* A mark typed again takes itself back, and is a letter. */
static void tx_undo(tx_word *w, char base, bool big)
{
    tx_add(w, base, big);
    w->undone = true;
}

/* One letter more. */
static void tx_key(tx_word *w, char c, bool big)
{
    const char *tone;
    int from, to, i;
    const bool middle = tx_middle(w, &from, &to);
    if (w->undone) {
        tx_add(w, c, big);
        return;
    }
    if (middle && c != ' ' && (tone = strchr(tx_tones, c)) != NULL) {
        if (w->tone == (int)(tone - tx_tones)) {
            w->tone = 0;
            tx_undo(w, c, big);
        } else {
            w->tone = (int)(tone - tx_tones);
        }
        return;
    }
    if (middle && c == 'z' && w->tone) {
        w->tone = 0;
        return;
    }
    if (c == 'd' && w->n && w->l[0].base == 'd') {
        if (w->l[0].mark == TX_BAR) {
            w->l[0].mark = TX_PLAIN;
            tx_undo(w, c, big);
            return;
        }
        if (w->n == 1 || middle) {
            w->l[0].mark = TX_BAR;
            return;
        }
    }
    if (middle && (c == 'a' || c == 'e' || c == 'o') && w->l[to - 1].base != c) {
        /* (Not the last vowel: "ieu" and e, "uoi" and o.) */
        for (i = to - 1; i >= from && w->l[i].base != c; i--) { }
        if (i >= from && to < w->n) i = from - 1;
    } else {
        i = to - 1;
    }
    if (middle && (c == 'a' || c == 'e' || c == 'o') && i >= from && w->l[i].base == c) {
        if (w->l[i].mark == TX_HAT) {
            w->l[i].mark = TX_PLAIN;
            tx_undo(w, c, big);
            return;
        }
        w->l[i].mark = TX_HAT;
        if (c == 'o' && i > from && w->l[i - 1].base == 'u') w->l[i - 1].mark = TX_PLAIN;
        return;
    }
    if (c == 'w') {
        int at = -1;
        if (!middle) {
            /* (Alone it is ư.) */
            tx_add(w, 'u', big);
            w->l[w->n - 1].mark = TX_HORN;
            return;
        }
        for (i = from; i < to && at < 0; i++) {
            if (w->l[i].base == 'u' && i + 1 < to && w->l[i + 1].base == 'o') at = i + 1;                   /* uo: both */
            else if (w->l[i].base == 'u' || (w->l[i].base == 'o' && !(i + 1 < to && w->l[i + 1].base == 'a')) || w->l[i].base == 'a') at = i;
        }
        if (at < 0) {
            tx_add(w, c, big);
            return;
        }
        if (w->l[at].mark == TX_HORN || w->l[at].mark == TX_BREVE) {
            w->l[at].mark = TX_PLAIN;
            if (at > from && w->l[at - 1].base == 'u') w->l[at - 1].mark = TX_PLAIN;
            /* (A w that was the ư itself is the letter w.) */
            if (w->n == 1 && w->l[0].base == 'u') w->n = 0;
            tx_undo(w, c, big);
            return;
        }
        w->l[at].mark = w->l[at].base == 'a' ? TX_BREVE : TX_HORN;
        if (w->l[at].base == 'o' && at > from && w->l[at - 1].base == 'u') w->l[at - 1].mark = TX_HORN;
        return;
    }
    tx_add(w, c, big);
}

/* Whether `s` is one of the words of `list`, which have a space between them; with `begins`, or how one of them begins. */
static bool tx_among(const char *list, const char *s, bool begins)
{
    const size_t n = strlen(s);
    const char *p = list;
    while (*p) {
        const char *e = strchr(p, ' ');
        const size_t m = e ? (size_t)(e - p) : strlen(p);
        if (m >= n && !memcmp(p, s, n) && (begins || m == n)) return true;
        p += m;
        if (*p) p++;
    }
    return false;
}

/* The word is a syllable, or one could become of it. Marks as Telex has them, w for the horn and the breve: "uwow" is ươ. */
static bool tx_may_be(const tx_word *w)
{
    static const char first[] = "b c ch d dd g gh gi h k kh l m n ng ngh nh p ph q qu r s t th tr v x",
                      last[] = "c ch m n ng nh p t",
                      middles[] = "a aw aa e ee i o oo ow u uw y ai ao au ay aau aay eo eeu ia ie iee iu iee ieeu ieu oa oaw oe oi ooi owi oai oao oay oeo ua uaa ue uee ui uoo uo uow uwa uwi uwow uwu uy uya uyee uye uyu "
                                  "uaay uooi uoi uwowi uwowu uou uwo uwoi uwou ye yee yeeu yeu",
                      /* those that a consonant may follow */
                      open[] = "a aw aa e ee i o oo ow u uw y iee ie oa oaw oe uaa ue uee uoo uo uwo uwow uy uyee uye yee ye";
    char s[4 * TX_MOST + 8];
    int from, to, i, n = 0;
    if (!tx_middle(w, &from, &to)) {
        for (i = 0; i < w->n; i++) { s[n++] = w->l[i].base; if (w->l[i].mark == TX_BAR) s[n++] = 'd'; }
        s[n] = 0;
        return tx_among(first, s, true);
    }
    for (i = 0; i < from; i++) { s[n++] = w->l[i].base; if (w->l[i].mark == TX_BAR) s[n++] = 'd'; }
    s[n] = 0;
    if (n && !tx_among(first, s, false)) return false;
    for (n = 0, i = from; i < to; i++) { s[n++] = w->l[i].base; if (w->l[i].mark) s[n++] = w->l[i].mark == TX_HAT ? w->l[i].base : 'w'; }
    s[n] = 0;
    if (!tx_among(middles, s, false)) return false;
    if (to == w->n) return true;
    if (!tx_among(open, s, false)) return false;
    for (n = 0, i = to; i < w->n; i++) s[n++] = w->l[i].base;
    s[n] = 0;
    if (!tx_among(last, s, false)) return false;
    /* (A syllable that ends in c, ch, p or t has one of two tones.) */
    return !(s[0] == 'c' || s[0] == 'p' || s[0] == 't') || !w->tone || w->tone == 1 || w->tone == 5;
}

/* Which letter has the tone. */
static int tx_toned(const tx_word *w)
{
    int from, to, i, marked = -1;
    if (!tx_middle(w, &from, &to)) return -1;
    for (i = from; i < to; i++) if (w->l[i].mark) marked = i;
    if (marked >= 0) return marked;
    if (to - from == 1) return from;
    if (to - from == 2) {
        const char a = w->l[from].base, b = w->l[from + 1].base;
        return to < w->n || ((a == 'i' || a == 'y') && b == 'e') || (a == 'u' && b == 'o') ? from + 1 : from;
    }
    return w->l[to - 1].base == 'e' ? to - 1 : from + 1;
}

/* The word made of what was typed: what was typed itself, where no Vietnamese one can become of it. */
static int tx_make(const unsigned *raw, int nraw, unsigned *out)
{
    static const keytext plain;
    tx_word w;
    int i, k, at, n = 0;
    size_t v;
    bool changed = false;
    memset(&w, 0, sizeof(w));
    for (i = 0; i < nraw; i++) {
        const bool big = raw[i] < 'a';
        tx_key(&w, (char)(big ? raw[i] + 32 : raw[i]), big);
        if (w.undone) {
            changed = true;
            continue;
        }
        for (changed = w.tone != 0 || w.n != i + 1, k = 0; k < w.n; k++) changed |= w.l[k].mark != 0;
        if (changed && !tx_may_be(&w)) {
            changed = false;
            break;
        }
    }
    if (!changed) {
        for (i = 0; i < nraw; i++) out[i] = raw[i];
        return nraw;
    }
    /* (uơ stays so at the end of a few: thuở, huơ. With anything after it, it is ươ.) */
    if (!w.undone && w.n > 2 && w.l[w.n - 1].base == 'o' && w.l[w.n - 1].mark == TX_HORN && w.l[w.n - 2].base == 'u' && w.l[w.n - 2].mark == TX_HORN && w.l[w.n - 3].base == 'h' &&
        (w.n == 3 || (w.n == 4 && w.l[0].base == 't'))) w.l[w.n - 2].mark = TX_PLAIN;
    at = w.tone ? tx_toned(&w) : -1;
    for (i = 0; i < w.n; i++) {
        unsigned c = (unsigned char)w.l[i].base;
        if (w.l[i].mark == TX_BAR) c = 0x111;
        for (v = 0; v < sizeof(tx_vowels) / sizeof(tx_vowels[0]); v++)
            if (tx_vowels[v].base == w.l[i].base && tx_vowels[v].mark == w.l[i].mark) c = tx_vowels[v].with[i == at ? w.tone : 0];
        out[n++] = w.l[i].big ? kx_big(&plain, c) : c;
    }
    return n;
}

/* Another place in the text, or another text: what is typed from here on is a word of its own. */
static void telex_forget(telex *t)
{
    t->n = t->nraw = 0;
    t->off = false;
}

static void tx_leave(telex *t)
{
    telex_forget(t);
    t->off = true;
}

/* The word in the field made what is typed of it now: how many characters before the cursor go, and what comes in their place (*out, at most 2 * TX_MOST + 2). */
static int tx_change(telex *t, unsigned *out, int *back)
{
    unsigned now[2 * TX_MOST + 2];
    const int n = tx_make(t->raw, t->nraw, now);
    int same = 0, i;
    while (same < n && same < t->n && now[same] == t->word[same]) same++;
    *back = t->n - same;
    for (i = same; i < n; i++) out[i - same] = now[i];
    memcpy(t->word, now, sizeof(now[0]) * (size_t)n);
    t->n = n;
    return n - same;
}

/* A character is typed; `instead`: in the place of the letter typed last, whose key is held. */
static int telex_typed(telex *t, unsigned c, bool instead, unsigned *out, int *back)
{
    *back = 0;
    if (instead && t->nraw && tx_letter_of(c)) {
        t->raw[t->nraw - 1] = c;
        return tx_change(t, out, back);
    }
    if (!tx_letter_of(c) || t->off || t->nraw >= TX_MOST || instead) {
        if (instead) *back = 1;
        else if (!tx_letter_of(c)) telex_forget(t);
        else tx_leave(t);
        out[0] = c;
        return 1;
    }
    t->raw[t->nraw++] = c;
    return tx_change(t, out, back);
}

/*
 * The character before the cursor was taken away by the user: what is left of the word is as it would have been typed. How many more characters go, and what comes in their place, as telex_typed has it: where the
 * word stood there as it was typed, it is what it was before its last letter.
 */
static int telex_back(telex *t, unsigned *out, int *back)
{
    static const keytext plain;
    unsigned made[2 * TX_MOST + 2];
    int i, n = 0, tone = 0;
    size_t v;
    *back = 0;
    if (t->off) return 0;
    if (t->n < 2) {
        telex_forget(t);
        return 0;
    }
    t->n--;
    if (t->n + 1 == t->nraw && !memcmp(t->word, t->raw, sizeof(t->raw[0]) * (size_t)t->nraw)) {
        t->nraw--;
        return tx_change(t, out, back);
    }
    for (i = 0; i < t->n; i++) {
        const unsigned c = t->word[i], small = kx_small(&plain, c);
        const bool big = small != c;
        char base = 0, mark = 0;
        for (v = 0; v < sizeof(tx_vowels) / sizeof(tx_vowels[0]) && !base; v++) {
            int k;
            for (k = 0; k < 6; k++)
                if (tx_vowels[v].with[k] == small) {
                    base = tx_vowels[v].base;
                    mark = (char)tx_vowels[v].mark;
                    if (k) tone = k;
                    break;
                }
        }
        if (small == 0x111) base = 'd', mark = TX_BAR;
        if (!base) base = (char)small;
        if (n + 3 > TX_MOST) {
            tx_leave(t);
            return 0;
        }
        t->raw[n++] = (unsigned)base - (big ? 32 : 0);
        if (mark) t->raw[n++] = mark == TX_HAT || mark == TX_BAR ? (unsigned)base : 'w';
    }
    if (tone) t->raw[n++] = (unsigned char)tx_tones[tone];
    t->nraw = n;
    /* (Not the same again: a word whose marks were taken back, or one that is none. No more is made of it.) */
    if (tx_make(t->raw, t->nraw, made) != t->n || memcmp(made, t->word, sizeof(made[0]) * (size_t)t->n)) tx_leave(t);
    return 0;
}

#endif
