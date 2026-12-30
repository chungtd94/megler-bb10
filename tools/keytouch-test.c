/*
 * What fingers on a Passport's keys come to (app/bb10/keytouch.h), tried on a PC: no Passport is at hand. Each way of going over the keys by itself, with what the app is to get, and then a million
 * events at random, after each of which what the app has got must still be whole: one finger at a time, put down before it moves and always let go of, on the surface all the while.
 *
 *   gcc -Wall -Wextra -g -fsanitize=address,undefined -o keytouch-test tools/keytouch-test.c && ./keytouch-test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app/bb10/keytouch.h"

static struct { int downs, moves, ups, cancels, words, arrows[4], cursor; float x0, y0, x, y; bool is_down; int wrong; } G;
static keytouch K;

static void s_finger(int phase, float x, float y)
{
    if (!(x >= 0 && x <= (float)K.surface_w && y >= 0 && y <= (float)K.surface_h)) G.wrong++, printf("off the surface: %f,%f\n", x, y);
    if ((phase == 0) == G.is_down) G.wrong++, printf("phase %d with the finger %s\n", phase, G.is_down ? "down" : "up");
    if (phase == 0) G.downs++, G.x0 = x, G.y0 = y, G.is_down = true;
    if (phase == 1) G.moves++;
    if (phase == 2) G.ups++, G.is_down = false;
    if (phase == 3) G.cancels++, G.is_down = false;
    G.x = x;
    G.y = y;
}
static void s_arrow(int key, int times) { if (key < 19 || key > 22 || times < 1) G.wrong++; else G.arrows[key - 19] += times; }
static void s_word(void) { G.words++; }
static void s_cursor(bool on) { if (on == (G.cursor != 0)) G.wrong++, printf("the cursor's mode told twice\n"); G.cursor = on; }

static void fresh(int angle)
{
    static const keytouch_out out = { s_finger, s_arrow, s_word, s_cursor };
    memset(&K, 0, sizeof(K));
    memset(&G, 0, sizeof(G));
    K.out = out;
    K.screen_w = 1440;
    K.surface_w = K.surface_h = K.upright_w = 1280;
    K.density = 427;
    K.angle = angle;
}

static long T = 100000;
/* A finger drawn over the keys in `ms`, 100 events a second. */
static void draw(int id, float x1, float y1, float x2, float y2, int ms, bool typing, bool let_go)
{
    const int n = ms / 10 < 1 ? 1 : ms / 10;
    int i;
    keytouch_down(&K, id, x1, y1, T, typing);
    for (i = 1; i <= n; i++) {
        T += 10;
        keytouch_move(&K, id, x1 + (x2 - x1) * (float)i / (float)n, y1 + (y2 - y1) * (float)i / (float)n, T);
    }
    if (let_go) keytouch_up(&K, id, x2, y2, T);
}

static int bad, tried;
#define IS(what) do { tried++; if (!(what) || G.wrong) { bad++; printf("line %d: not so: %s (downs %d moves %d ups %d cancels %d words %d arrows %d %d %d %d, from %.0f,%.0f to %.0f,%.0f)\n", __LINE__, #what, \
    G.downs, G.moves, G.ups, G.cancels, G.words, G.arrows[0], G.arrows[1], G.arrows[2], G.arrows[3], G.x0, G.y0, G.x, G.y); G.wrong = 0; } } while (0)

int main(void)
{
    unsigned r = 1;
    long i;
    /* Up over the keys: the app's finger goes up, from low on the surface, and is let go of. */
    fresh(0); draw(0, 700, 1900, 700, 1550, 200, false, true);
    IS(G.downs == 1 && G.ups == 1 && !G.cancels && !G.words); IS(G.y0 > 900 && G.y0 < 940 && G.y < G.y0 - 300 && G.x == G.x0 && G.x0 > 600 && G.x0 < 650);
    /* Down: from high up. */
    fresh(0); draw(3, 200, 1500, 190, 1800, 150, false, true);
    IS(G.downs == 1 && G.ups == 1 && G.y0 > 340 && G.y0 < 380 && G.y > G.y0 + 250 && G.x0 == 320);
    /* To the left and to the right, with no text: across. */
    fresh(0); draw(0, 1200, 1700, 500, 1680, 250, false, true);
    IS(G.downs == 1 && G.ups == 1 && G.x0 > 1000 && G.x < G.x0 - 450 && G.y == G.y0 && G.y0 == 640 && !G.words);
    fresh(0); draw(0, 200, 1700, 900, 1720, 250, false, true);
    IS(G.downs == 1 && G.ups == 1 && G.x0 < 280 && G.x > G.x0 + 450);
    /* A thumb that looks for its key, and types it. */
    fresh(0); draw(0, 700, 1700, 730, 1665, 120, false, false); keytouch_key(&K, T); T += 40; keytouch_move(&K, 0, 740, 1500, T); keytouch_up(&K, 0, 740, 1500, T);
    IS(!G.downs && !G.words);
    /* One that comes right after a key and slides to the next. */
    fresh(0); keytouch_key(&K, T); T += 100; draw(0, 700, 1700, 700, 1500, 120, false, true);
    IS(!G.downs);
    T += 1000; draw(0, 700, 1700, 700, 1500, 120, false, true);
    IS(G.downs == 1 && G.ups == 1);
    /* Two thumbs. */
    fresh(0); keytouch_down(&K, 0, 300, 1700, T, false); keytouch_down(&K, 1, 1100, 1700, T, false); keytouch_move(&K, 0, 300, 1400, T + 20); keytouch_move(&K, 1, 1100, 1400, T + 20); keytouch_up(&K, 0, 300, 1400, T + 30);
    keytouch_move(&K, 1, 1100, 1300, T + 40); keytouch_up(&K, 1, 1100, 1300, T + 50); T += 100;
    IS(!G.downs);
    draw(0, 700, 1900, 700, 1550, 200, false, true);
    IS(G.downs == 1 && G.ups == 1);
    /* A second finger while the first scrolls: let go of, and nothing more of either. */
    fresh(0); draw(0, 700, 1900, 700, 1600, 200, false, false); keytouch_down(&K, 1, 300, 1700, T, false); keytouch_move(&K, 0, 700, 1500, T + 10); keytouch_up(&K, 0, 700, 1500, T + 20); keytouch_up(&K, 1, 300, 1700, T + 30);
    IS(G.downs == 1 && G.ups == 1 && !G.cancels); T += 100;
    /* A key while it scrolls: taken back. */
    fresh(0); draw(0, 700, 1900, 700, 1600, 200, false, false); keytouch_key(&K, T); keytouch_move(&K, 0, 700, 1400, T + 10); keytouch_up(&K, 0, 700, 1400, T + 20); T += 1000;
    IS(G.downs == 1 && !G.ups && G.cancels == 1);
    /* A finger on the screen: the keys' is let go of, and none begins while it is there. */
    fresh(0); draw(0, 700, 1900, 700, 1600, 200, false, false); keytouch_screen(&K, 0, 0, T); keytouch_move(&K, 0, 700, 1400, T + 10); keytouch_up(&K, 0, 700, 1400, T + 20);
    IS(G.downs == 1 && G.ups == 1);
    T += 500; draw(0, 700, 1900, 700, 1600, 200, false, true);
    IS(G.downs == 1);
    keytouch_screen(&K, 2, 0, T); T += 500; draw(0, 700, 1900, 700, 1600, 200, false, true);
    IS(G.downs == 2 && G.ups == 2);
    /* Its end never told: forgotten after a while. The same of one on the keys. */
    keytouch_screen(&K, 0, 5, T); T += 4000; draw(0, 700, 1900, 700, 1600, 200, false, true);
    IS(G.downs == 3);
    keytouch_down(&K, 7, 100, 1700, T, false); T += 4000; draw(0, 700, 1900, 700, 1600, 200, false, true);
    IS(G.downs == 4 && G.ups == 4);
    /* In a text: the list still scrolls, from higher up; a swipe to the left deletes one word; a slow one, a short one, one to the right and a slanting one nothing. */
    fresh(0); draw(0, 700, 1900, 700, 1600, 200, true, true);
    IS(G.downs == 1 && G.y0 > 740 && G.y0 < 790);
    fresh(0); draw(0, 1100, 1700, 700, 1720, 250, true, true);
    IS(G.words == 1 && !G.downs);
    draw(0, 1100, 1700, 700, 1720, 1500, true, true); draw(0, 1100, 1700, 900, 1700, 200, true, true); T += 1000; draw(0, 500, 1700, 1000, 1700, 200, true, true); T += 1000; draw(0, 1100, 1700, 780, 1450, 200, true, true);
    IS(G.words == 1 && !G.downs);
    /* Two taps in a text: slides move the cursor, five steps to the right, two lines down, until a key is pressed. */
    fresh(0); draw(0, 700, 1700, 705, 1700, 60, true, true); T += 150; draw(0, 710, 1705, 712, 1705, 60, true, true);
    IS(G.cursor == 1 && !G.downs);
    T += 300; draw(0, 500, 1700, 705, 1700, 400, true, true);
    IS(G.arrows[3] == 5 && !G.arrows[0] && !G.arrows[1] && !G.arrows[2]);
    T += 300; draw(0, 700, 1500, 705, 1710, 400, true, true);
    IS(G.arrows[1] == 2 && !G.arrows[0]);
    keytouch_key(&K, T); IS(!G.cursor); T += 1000; draw(0, 700, 1900, 700, 1600, 200, true, true);
    IS(G.downs == 1 && G.arrows[0] == 0);
    /* Two taps with no text are nothing, and the cursor's time ends by itself. */
    fresh(0); draw(0, 700, 1700, 705, 1700, 60, false, true); T += 150; draw(0, 710, 1705, 712, 1705, 60, false, true); T += 300; draw(0, 700, 1900, 700, 1600, 200, false, true);
    IS(!G.cursor && G.downs == 1);
    fresh(0); draw(0, 700, 1700, 705, 1700, 60, true, true); T += 150; draw(0, 710, 1705, 712, 1705, 60, true, true); T += 6000; draw(0, 700, 1900, 700, 1600, 200, true, true);
    IS(!G.cursor && G.downs == 1);
    /* The phone turned: at 90 its keys are at the right, and along them is up and down. Towards the screen's left edge (upright) is down to the user then. */
    fresh(90); draw(0, 1000, 1700, 500, 1700, 250, false, true);
    IS(G.downs == 1 && G.y > G.y0 + 300 && G.x == G.x0);
    fresh(270); draw(0, 1000, 1700, 500, 1700, 250, false, true);
    IS(G.downs == 1 && G.y < G.y0 - 300 && G.x == G.x0);
    fresh(180); draw(0, 700, 1900, 700, 1600, 250, false, true);
    IS(G.downs == 1 && G.y > G.y0 + 200);
    /* As far as the keys go and further: never off the surface. */
    fresh(0); draw(0, 1439, 5000, 1439, -5000, 300, false, true); IS(G.downs == 1 && G.ups == 1 && G.y < 60);
    fresh(0); draw(0, 0, 1700, 9000, 1700, 300, false, true); IS(G.downs == 1 && G.ups == 1 && G.x > 1200);
    /* Anything at all. */
    fresh(0);
    for (i = 0; i < 1000000 && !G.wrong; i++) {
        const unsigned what = (r = r * 1103515245u + 12345u) / 65536 % 100;
        const int id = (int)((r = r * 1103515245u + 12345u) / 65536 % 3);
        const float x = (float)((r = r * 1103515245u + 12345u) / 65536 % 1440), y = 1450.0f + (float)((r = r * 1103515245u + 12345u) / 65536 % 500);
        T += (long)((r = r * 1103515245u + 12345u) / 65536 % (what == 99 ? 9000 : 40));
        if (what < 15) keytouch_down(&K, id, x, y, T, what & 1);
        else if (what < 75) keytouch_move(&K, id, x, y, T);
        else if (what < 90) keytouch_up(&K, id, x, y, T);
        else if (what < 93) keytouch_key(&K, T);
        else if (what < 97) keytouch_screen(&K, (int)what % 3, id, T);
        else if (what < 99) {
            /* (Two taps, which hardly come about by themselves.) */
            T += 4000;
            draw(id, x, y, x, y, 40, true, true);
            T += 100;
            draw(id, x, y, x, y, 40, true, true);
        } else K.angle = (int)(r / 65536 % 4) * 90;
    }
    for (i = 0; i < 3; i++) keytouch_up(&K, (int)i, 0, 1500, T);
    IS(G.downs > 1000 && G.words > 20 && G.arrows[0] > 100 && G.arrows[1] > 100 && G.arrows[2] > 100 && G.arrows[3] > 100 && !G.is_down && G.downs == G.ups + G.cancels && K.state == KT_NONE && !K.there);
    printf("%d of %d as they are to be; at random %d fingers put down, %d let go of, %d taken back, %d words, %d arrows\n", tried - bad, tried, G.downs, G.ups, G.cancels, G.words,
           G.arrows[0] + G.arrows[1] + G.arrows[2] + G.arrows[3]);
    return bad != 0;
}
