/*
 * Megler on BlackBerry 10: fingers on the phone's keys. A Passport's keyboard feels them, and its user scrolls by them in all of BlackBerry 10's own apps. What each comes to here is keytouch.h's.
 *
 * Screen does not tell an app of them by itself: where they are there is no window. An app asks by a session of its own for touches, below every window and leaving what it hears to the others, which is
 * how BB10's own controls do it (libbbcascades.so.1, ScreenEventThread: the steps and the numbers are from there, for the NDK says nothing of it to an app of Screen's). What comes by it has no window,
 * the session on it, and a device whose number is not 0; 0 is the screen, whose touches beside the app's window may come the same way and are nobody's here. Until 0.1.0.78 Megler did not ask.
 *
 * On a Passport with 10.3.3.3216 such a touch may name no device at all, and have a place on the display alone, below the screen: Passport Tools' terminal found that, whose session is another kind,
 * the raw one (https://github.com/hedging8563/passport-tools, docs/DEVELOPMENT.md). So a touch without a device is one of the keys' where it began beside the screen, and of its two places the one
 * that it says is good is taken.
 *
 * No Passport was at hand. So the log says that they were asked for, what the first of them was like, each kind of thing they came to once, and in what span of places they are. It never says
 * a single place: on a keyboard that is a letter of what is typed.
 *
 * The flag no-keyboard-gestures in Megler's shared folder leaves all this out; keyboard-gestures asks on any phone.
 */
#include "player.h"
#include "keytouch.h"

#include <bps/bps.h>
#include <bps/vibration.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FLAGS "/accounts/1000/shared/misc/megler/flags/"
#define FINGER 14                                /* the app's finger that the keys move: a number no finger on the screen has */

static screen_session_t g_session;
static keytouch g_keys;
static int g_felt, g_lo[2] = { 1 << 30, 1 << 30 }, g_hi[2] = { -(1 << 30), -(1 << 30) };

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void said_once(int which, const char *what)
{
    static unsigned said;
    if (said & (1u << which)) return;
    said |= 1u << which;
    player_log("keys: %s", what);
}

static void k_finger(int phase, float x, float y)
{
    if (phase == 0) said_once(g_keys.upwards ? 0 : 1, g_keys.upwards ? "a finger went up or down over them: the app scrolls" : "a finger went across them: the app scrolls sideways");
    megler_touch(phase, FINGER, x, y);
}

static void k_arrow(int key, int times)
{
    if (times > 8) times = 8;
    while (times-- > 0) player_keyboard_arrow(key);
}

/* As a keyboard's Backspace with Ctrl held, which Android's fields, a web page's and other libraries' take for a word. */
static void k_delete_word(void)
{
    said_once(2, "a swipe to the left in a text: the word before the cursor is deleted");
    megler_key_meta(67, true, 0x3000);
    megler_key_meta(67, false, 0x3000);
}

static void k_cursor(bool on)
{
    said_once(3, "two taps in a text: slides move its cursor, until a key is pressed or five seconds have gone by without one");
    if (on) vibration_request(VIBRATION_INTENSITY_LOW, 25);
}

void player_keys_begin(void)
{
    static const keytouch_out out = { k_finger, k_arrow, k_delete_word, k_cursor };
    static const int below = -1, others_too = SCREEN_SENSITIVITY_MASK_CONTINUE;
    const bool passport = g_player.screen_w >= 1440 && g_player.screen_h >= 1440;
    g_keys.out = out;
    g_keys.screen_w = g_player.screen_w;
    if ((!passport && access(FLAGS "keyboard-gestures", F_OK) != 0) || access(FLAGS "no-keyboard-gestures", F_OK) == 0) return;
    if (screen_create_session_type(&g_session, g_player.ctx, SCREEN_EVENT_MTOUCH_TOUCH) != 0) {
        player_log("keys: Screen gives no session for their touches (errno %d): the app does not scroll by them", errno);
        g_session = NULL;
        return;
    }
    if (screen_set_session_property_iv(g_session, SCREEN_PROPERTY_ZORDER, &below) != 0) player_log("keys: the session's place is not taken (errno %d)", errno);
    if (screen_set_session_property_iv(g_session, SCREEN_PROPERTY_SENSITIVITY, &others_too) != 0) player_log("keys: the session's sensitivity is not taken (errno %d)", errno);
    player_log("keys: their touches are asked for");
}

/* A finger on the keys, in the screen's pixels: 0 down, 1 moved, 2 up. */
static void felt(int phase, int id, float x, float y)
{
    g_keys.surface_w = g_player.surface_w;
    g_keys.surface_h = g_player.surface_h;
    g_keys.upright_w = g_player.upright_w ? g_player.upright_w : g_player.surface_w;
    g_keys.density = g_player.density;
    g_keys.angle = g_player.angle;
    if (phase == 0) keytouch_down(&g_keys, id, x, y, now_ms(), player_keyboard_typing());
    else if (phase == 1) keytouch_move(&g_keys, id, x, y, now_ms());
    else keytouch_up(&g_keys, id, x, y, now_ms());
}

/* A touch that came by the session: true, whatever became of it. */
bool player_keys_touch(screen_event_t ev, int type)
{
    static unsigned beside;                       /* the fingers without a device that came beside the screen, a bit each */
    screen_window_t window = NULL;
    screen_session_t session = NULL;
    screen_device_t device = NULL;
    int id = 0, number = -1, flags = 0, at[2] = { 0, 0 }, display[2] = { 0, 0 }, i;
    if (!g_session) return false;
    if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_WINDOW, (void **)&window) == 0 && window) return false;
    if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_SESSION, (void **)&session) != 0 || session != g_session) return false;
    if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_DEVICE, (void **)&device) != 0) return true;
    if (device && (screen_get_device_property_iv(device, SCREEN_PROPERTY_ID, &number) != 0 || number == 0)) return true;
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_TOUCH_ID, &id);
    screen_get_event_property_iv(ev, SCREEN_PROPERTY_FLAGS, &flags);
    if (screen_get_event_property_iv(ev, SCREEN_PROPERTY_SOURCE_POSITION, at) != 0) flags = (flags & ~SCREEN_FLAG_SOURCE_POSITION_VALID) | SCREEN_FLAG_POSITION_VALID;
    if ((flags & SCREEN_FLAG_POSITION_VALID) && !(flags & SCREEN_FLAG_SOURCE_POSITION_VALID)) {
        if (screen_get_event_property_iv(ev, SCREEN_PROPERTY_POSITION, display) != 0) return true;
        memcpy(at, display, sizeof(at));
    }
    if (!device) {
        const unsigned bit = 1u << (id & 31);
        if (type == SCREEN_EVENT_MTOUCH_TOUCH) {
            const bool there = at[0] < 0 || at[1] < 0 || at[0] >= g_player.screen_w || at[1] >= g_player.screen_h;
            beside = there ? beside | bit : beside & ~bit;
            if (!there) said_once(4, "a touch with no device came to the screen itself: it is not theirs");
        }
        if (!(beside & bit)) return true;
    }
    if (!g_felt) {
        char name[64] = "";
        int kind = 0;
        if (device) {
            screen_get_device_property_cv(device, SCREEN_PROPERTY_ID_STRING, (int)sizeof(name) - 1, name);
            screen_get_device_property_iv(device, SCREEN_PROPERTY_TYPE, &kind);
        }
        player_log("keys: they feel fingers (the device %d, \"%s\", of the kind %d; flags 0x%x)", number, name, kind, (unsigned)flags);
    }
    for (i = 0; i < 2; i++) {
        if (at[i] < g_lo[i]) g_lo[i] = at[i];
        if (at[i] > g_hi[i]) g_hi[i] = at[i];
    }
    if (++g_felt == 600) player_log("keys: 600 touches and moves lay from %d to %d across and from %d to %d down, on a screen of %dx%d turned %d degrees", g_lo[0], g_hi[0], g_lo[1], g_hi[1],
                                    g_player.screen_w, g_player.screen_h, g_player.angle);
    felt(type == SCREEN_EVENT_MTOUCH_TOUCH ? 0 : type == SCREEN_EVENT_MTOUCH_MOVE ? 1 : 2, id, (float)at[0], (float)at[1]);
    return true;
}

/* A key went down; a finger on the screen itself; Screen gave their fingers to another window, and tells of no end. */
void player_keys_pressed(void) { keytouch_key(&g_keys, now_ms()); }
void player_keys_gone(void) { keytouch_gone(&g_keys); }
void player_keys_screen(int phase, int id) { keytouch_screen(&g_keys, phase, id, now_ms()); }

/* A finger drawn over the keys (the flag tap's line "keys <x1> <y1> <x2> <y2> <ms>"): to see on a phone without such keys what an app makes of it. */
void player_keys_try(float x1, float y1, float x2, float y2, int ms)
{
    const int steps = ms / 16 < 2 ? 2 : ms / 16;
    int k;
    felt(0, 0, x1, y1);
    for (k = 1; k <= steps; k++) {
        usleep(16000);
        felt(k == steps ? 2 : 1, 0, x1 + (x2 - x1) * (float)k / (float)steps, y1 + (y2 - y1) * (float)k / (float)steps);
    }
}
