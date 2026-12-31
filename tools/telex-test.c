/*
 * Vietnamese by Telex (app/bb10/telex.h), typed into a field on a PC: words as people type them, every syllable there may be with its marks in each order, words of other languages, Backspace, a letter
 * held for its capital, and whatever a random hand types.
 *
 *   gcc -std=gnu99 -Wall -Wextra -fsanitize=address,undefined -Iapp/bb10 -o telex-test tools/telex-test.c && ./telex-test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "telex.h"

static int checks, failed;
static telex T;
static unsigned field[4096];
static int nfield;

static void utf8(char *s, const unsigned *c, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        if (c[i] < 0x80) *s++ = (char)c[i];
        else if (c[i] < 0x800) { *s++ = (char)(0xC0 | c[i] >> 6); *s++ = (char)(0x80 | (c[i] & 63)); }
        else { *s++ = (char)(0xE0 | c[i] >> 12); *s++ = (char)(0x80 | (c[i] >> 6 & 63)); *s++ = (char)(0x80 | (c[i] & 63)); }
    }
    *s = 0;
}

static void type(unsigned c, bool instead)
{
    unsigned out[2 * TX_MOST + 2];
    int back, n = telex_typed(&T, c, instead, out, &back), i;
    checks++;
    if (back > nfield || back < 0 || n < 0 || n > 2 * TX_MOST + 2) { failed++; printf("FAIL: %d back and %d typed in a field of %d\n", back, n, nfield); exit(1); }
    nfield -= back;
    for (i = 0; i < n; i++) field[nfield++] = out[i];
}

/* < Backspace; ^x the letter x held for its capital */
static void keys(const char *k)
{
    for (; *k; k++) {
        if (*k == '<') {
            unsigned out[2 * TX_MOST + 2];
            int back, i, n;
            if (nfield) nfield--;
            n = telex_back(&T, out, &back);
            checks++;
            if (back > nfield || back < 0 || n < 0 || n > 2 * TX_MOST + 2) { failed++; printf("FAIL: %d back and %d typed after Backspace, in a field of %d\n", back, n, nfield); exit(1); }
            nfield -= back;
            for (i = 0; i < n; i++) field[nfield++] = out[i];
        }
        else if (*k == '^') type((unsigned char)*++k, false), type((unsigned)*k - 32, true);
        else type((unsigned char)*k, false);
    }
}

static void begin(void) { nfield = 0; telex_forget(&T); }

static void is(const char *k, const char *want)
{
    char got[8192];
    begin();
    keys(k);
    utf8(got, field, nfield);
    checks++;
    if (strcmp(got, want)) { failed++; printf("FAIL %s: %s, not %s\n", k, got, want); }
}

static void words(void)
{
    static const char *const w[][2] = {
        { "tieesng vieejt", "tiếng việt" }, { "vietej", "việt" }, { "vieetj", "việt" }, { "viejet", "việt" }, { "ddaay", "đây" }, { "dayd", "đay" }, { "dangd", "đang" }, { "nguwowif", "người" }, { "nguoiwf", "người" },
        { "nguowif", "người" }, { "khoong", "không" }, { "hoaf", "hòa" }, { "hoafn", "hoàn" }, { "hoanf", "hoàn" }, { "toans", "toán" }, { "quas", "quá" }, { "quys", "quý" }, { "giaf", "già" }, { "gif", "gì" }, { "giowf", "giờ" },
        { "gieengs", "giếng" }, { "giuwowngf", "giường" }, { "thuowr", "thuở" }, { "thuowngr", "thưởng" }, { "huowng", "hương" }, { "cuar", "của" }, { "muaw", "mưa" }, { "muwa", "mưa" }, { "luuw", "lưu" }, { "luwu", "lưu" },
        { "hoawcj", "hoặc" }, { "ngoaif", "ngoài" }, { "khuyur", "khuỷu" }, { "khuya", "khuya" }, { "khuyeen", "khuyên" }, { "nguyeenx", "nguyễn" }, { "Nguyeenx", "Nguyễn" }, { "NGUYEENX", "NGUYỄN" }, { "DDaf", "Đà" }, { "Nawngx", "Nẵng" },
        { "uowcs", "ước" }, { "wowcs", "ước" }, { "w", "ư" }, { "ww", "w" }, { "tw", "tư" }, { "W", "Ư" }, { "aa", "â" }, { "aaa", "aa" }, { "aw", "ă" }, { "aww", "aw" }, { "dd", "đ" }, { "ddd", "dd" }, { "ass", "as" }, { "tesst", "test" },
        { "asz", "a" }, { "az", "az" }, { "chuws", "chứ" }, { "ruwowuj", "rượu" }, { "ruouwj", "rượu" }, { "rieeng", "riêng" }, { "yeeu", "yêu" }, { "yeeus", "yếu" }, { "quoocs", "quốc" }, { "quyeenr", "quyển" }, { "quyeets", "quyết" },
        { "xooong", "xoong" }, { "bafng", "bàng" }, { "chuyeenj", "chuyện" }, { "trwowngf", "trường" }, { "truowngf", "trường" }, { "hoasc", "hoác" }, { "thuys", "thúy" }, { "huyts", "huýt" }, { "ais", "ái" }, { "aays", "ấy" }, { "oois", "ối" },
        { "uwr", "ử" }, { "ys", "ý" }, { "khoer", "khỏe" }, { "ddoocj", "độc" }, { "laapj", "lập" }, { "tuwj", "tự" }, { "hanhj", "hạnh" }, { "phucs", "phúc" }, { "coong", "công" }, { "hoaf xax hooij", "hòa xã hội" }, { "chur nghiax", "chủ nghĩa" },
        { "anh owi, emf", "anh ơi, èm" }, { "bootn", "bootn" }, { "ash", "ash" }, { "ash<", "á" }, { "ash<c", "ác" }, { "nguwoiwf", "người" },
        /* other languages */
        { "window", "window" }, { "wifi", "wifi" }, { "text", "text" }, { "facebook", "facebook" }, { "hello world", "hello world" }, { "google", "google" }, { "new", "new" }, { "john", "john" }, { "zalo", "zalo" }, { "sms", "sms" },
        { "xbox", "xbox" }, { "BlackBerry", "BlackBerry" }, { "strong", "strong" }, { "class", "class" }, { "password", "pasword" }, { "next", "next" }, { "reddit", "reddit" }, { "telegram", "telegram" }, { "discord", "discord" }, { "instagram", "instagram" },
        /* Backspace, and what is typed after it */
        { "vieejt<t", "việt" }, { "vieejt<<<eetj", "vệt" }, { "vieejt<<eetj", "việt" }, { "tieesng<<n", "tiến" }, { "tieesng<<<", "ti" }, { "tesst<t", "test" }, { "ddd<d", "đ" }, { "ddd<<ddi", "đi" }, { "window<<<<<<nhaf", "nhà" }, { "a<ddi", "đi" }, { "muaw<n", "mưn" }, { "hoaf<", "hò" }, { "hoaf<<<<x", "x" },
        /* a letter held */
        { "^viet nam", "Viet nam" }, { "^d^da", "Đa" }, { "^viee^t", "ViêT" }, { "vieet^j", "việt" },
        /* other characters */
        { "a1s", "a1s" }, { "tieesng.vieejt", "tiếng.việt" }, { "nam-f", "nam-f" },
    };
    size_t i;
    for (i = 0; i < sizeof(w) / sizeof(w[0]); i++) is(w[i][0], w[i][1]);
}

/* Every syllable: its marks right after their letters or at its end, its tone after the vowels or at the end; and as it was once a letter more was typed and taken away. */
static void syllables(void)
{
    static const char *const firsts[] = { "", "b", "c", "ch", "dd", "d", "g", "gh", "gi", "h", "k", "kh", "l", "m", "n", "ng", "ngh", "nh", "ph", "qu", "r", "s", "t", "th", "tr", "v", "x" };
    static const char *const mids[] = { "a", "aw", "aa", "e", "ee", "i", "o", "oo", "ow", "u", "uw", "y", "ai", "ao", "au", "ay", "aau", "aay", "eo", "eeu", "ia", "iu", "ieeu", "oa", "oaw", "oe", "oi", "ooi", "owi", "oai", "oay", "ua", "uaa", "uee", "ui", "uoo",
                                         "uwa", "uwi", "uwow", "uwu", "uy", "uyee", "uyu", "uooi", "uwowi", "uwowu", "yee", "yeeu", "iee" };
    static const char *const lasts[] = { "", "c", "ch", "m", "n", "ng", "nh", "p", "t" };
    static const char tones[] = " sfrxj";
    size_t f, m, l, t;
    int made = 0;
    for (f = 0; f < sizeof(firsts) / sizeof(firsts[0]); f++)
        for (m = 0; m < sizeof(mids) / sizeof(mids[0]); m++)
            for (l = 0; l < sizeof(lasts) / sizeof(lasts[0]); l++)
                for (t = 0; t < 6; t++) {
                    char k[2][64], got[3][256];
                    const char tone[2] = { t ? tones[t] : 0, 0 };
                    tx_word w;
                    const char *p;
                    int i;
                    snprintf(k[0], sizeof(k[0]), "%s%s%s%s", firsts[f], mids[m], lasts[l], tone);
                    snprintf(k[1], sizeof(k[1]), "%s%s%s%s", firsts[f], mids[m], tone, lasts[l]);
                    memset(&w, 0, sizeof(w));
                    for (p = k[0]; *p; p++) tx_key(&w, *p, false);
                    if (w.undone || !tx_may_be(&w)) continue;
                    if (*lasts[l] && !strcmp(mids[m], "uwow") && !*firsts[f]) { }
                    for (i = 0; i < 2; i++) { begin(); keys(k[i]); utf8(got[i], field, nfield); }
                    checks++;
                    if (strcmp(got[0], got[1])) { failed++; printf("FAIL %s: %s, and %s: %s\n", k[0], got[0], k[1], got[1]); }
                    /* one letter more, and away */
                    begin();
                    keys(k[0]);
                    keys("h<");
                    utf8(got[2], field, nfield);
                    checks++;
                    if (strcmp(got[0], got[2])) { failed++; printf("FAIL %s and a letter more taken away: %s, not %s\n", k[0], got[2], got[0]); }
                    made++;
                }
    printf("%d syllables\n", made);
    checks++;
    if (made < 6000) { failed++; printf("FAIL: only %d syllables\n", made); }
}

/* Whatever is typed, the word kept is the one in the field, and what has no mark is as it was typed. */
static void any(void)
{
    static const char some[] = "aaaeeeooouuuiiwwwddsssfrxjznghtcmpkbl AEOUWDS<<<.,1";
    unsigned seed = 5, round;
    for (round = 0; round < 60000; round++) {
        char k[80];
        int n = 0, i;
        begin();
        while (n < (int)(round % 60) + 1) { seed = seed * 1103515245u + 12345u; k[n++] = some[(seed >> 16) % (sizeof(some) - 1)]; }
        k[n] = 0;
        for (i = 0; i < n; i++) {
            char one[2] = { k[i], 0 };
            keys(one);
            checks++;
            if (T.n > nfield || memcmp(field + nfield - T.n, T.word, sizeof(field[0]) * (size_t)T.n)) { failed++; printf("FAIL %.*s: the word kept is not the one in the field\n", i + 1, k); break; }
        }
        if (failed > 30) return;
    }
}

int main(void)
{
    words();
    syllables();
    any();
    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
