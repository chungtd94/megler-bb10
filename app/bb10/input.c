/*
 * What is not a finger: a mouse, a game controller, a Classic's trackpad and a keyboard of keys (a Bluetooth one's, a Q10's or a Passport's own), as BlackBerry
 * 10's Screen tells of them, for an app as Android has them (megler_mouse, megler_gamepad_axes, megler_device_key, megler_key_meta,
 * and Android's list of input devices, megler_input_device).
 *
 * A key goes to a text field as text (keyboard.c), as the touch keyboard's does -- BlackBerry's sends the same events -- and as a key where no
 * field has the focus, or with Ctrl held.
 */
#include "player.h"

#include <bps/deviceinfo.h>
#include <screen/screen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/keycodes.h>

/* ------------------------------------------------------------------------------------------------------------ keys */

static int meta_of(int mods)
{
    return (mods & (KEYMOD_SHIFT | KEYMOD_SHIFT_LOCK) ? 0x41 : 0) | (mods & (KEYMOD_ALT | KEYMOD_ALTGR) ? 0x12 : 0) | (mods & KEYMOD_CTRL ? 0x3000 : 0) | (mods & KEYMOD_CAPS_LOCK ? 0x100000 : 0) |
           (mods & KEYMOD_NUM_LOCK ? 0x200000 : 0);
}

/* Whether the phone has keys of its own: a Q10, a Q5, a Passport, a Classic. */
bool player_has_keys(void)
{
    static int has = -1;
    if (has < 0) {
        deviceinfo_details_t *d = NULL;
        has = 0;
        if (deviceinfo_get_details(&d) == BPS_SUCCESS) {
            has = deviceinfo_details_get_keyboard(d) == DEVICEINFO_KEYBOARD_PRESENT;
            deviceinfo_free_details(&d);
        }
    }
    return has > 0;
}

/*
 * A letter of the phone's own keys as its user has them in BlackBerry 10, which lets one type QWERTY on keys that are printed AZERTY; Screen tells an app of what is printed. The setting megler.letters says which
 * change places: "azerty", A and Q, Z and W; "qwertz", Y and Z.
 */
static int letter(int c)
{
    static const char *pairs;
    const int small = c >= 'A' && c <= 'Z' ? c + 32 : c;
    const char *p;
    if (!pairs) {
        char v[16];
        pairs = !player_has_keys() || !player_setting(NULL, "letters", v, sizeof(v)) ? "" : !strcmp(v, "azerty") ? "aqzw" : !strcmp(v, "qwertz") ? "yz" : "";
        if (pairs[0]) player_log("keys: letters that change places: %s", pairs);
    }
    for (p = pairs; *p; p += 2) if (small == p[0] || small == p[1]) return c - small + (small == p[0] ? p[1] : p[0]);
    return c;
}

/*
 * A key's symbol, whole: a Q10 tells of some keys that are no text by their low byte alone (Shift 0xE1 for 0xF0E1, Alt 0xE9, Sym 0xD3, Delete 0xFF), with the same on the cap, or
 * nothing. A letter of that number (0xE9) has a cap of its own there; on a phone without keys, whose keyboards are the one on the screen and a Bluetooth one, it is always a letter.
 */
int player_key_norm(int sym, int cap)
{
    if (sym >= 0x80 && sym < 0x100 && (cap == 0 || cap == sym) && player_has_keys())
        switch (sym) {
        case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE9: case 0xEA: case 0xD3: case 0xFF: return 0xF000 + sym;
        }
    return letter(sym);
}

/* Android's KEYCODE_* of a key by what is on its cap; 0: none. */
static int android_key(int cap)
{
    static const struct { int cap, key; } some[] = {
        { ' ', 62 }, { ',', 55 }, { '.', 56 }, { '-', 69 }, { '=', 70 }, { '[', 71 }, { ']', 72 }, { '\\', 73 }, { ';', 74 }, { '\'', 75 }, { '/', 76 }, { '@', 77 }, { '+', 81 },
        { '*', 17 }, { '#', 18 }, { '`', 68 }, { '$', 0 },
        { KEYCODE_TAB, 61 }, { KEYCODE_RETURN, 66 }, { KEYCODE_KP_ENTER, 160 }, { KEYCODE_BACKSPACE, 67 }, { KEYCODE_DELETE, 112 }, { KEYCODE_ESCAPE, 111 }, { KEYCODE_INSERT, 124 },
        { KEYCODE_UP, 19 }, { KEYCODE_DOWN, 20 }, { KEYCODE_LEFT, 21 }, { KEYCODE_RIGHT, 22 }, { KEYCODE_HOME, 122 }, { KEYCODE_END, 123 }, { KEYCODE_PG_UP, 92 }, { KEYCODE_PG_DOWN, 93 },
        { KEYCODE_LEFT_SHIFT, 59 }, { KEYCODE_RIGHT_SHIFT, 60 }, { KEYCODE_LEFT_ALT, 57 }, { KEYCODE_RIGHT_ALT, 58 }, { KEYCODE_LEFT_CTRL, 113 }, { KEYCODE_RIGHT_CTRL, 114 },
        { KEYCODE_CAPS_LOCK, 115 }, { KEYCODE_F1, 131 }, { KEYCODE_F2, 132 }, { KEYCODE_F3, 133 }, { KEYCODE_F4, 134 }, { KEYCODE_F5, 135 }, { KEYCODE_F6, 136 }, { KEYCODE_F7, 137 },
        { KEYCODE_F8, 138 }, { KEYCODE_F9, 139 }, { KEYCODE_F10, 140 }, { KEYCODE_F11, 141 }, { KEYCODE_F12, 142 },
        /* A Classic's BlackBerry key, which is the menu's, and Sym (0xF0D3: BB10 has no name for it). */
        { KEYCODE_MENU, 82 }, { 0xF0D3, 63 },
        /* A browser's: back, forward, load again, find, bookmarks. */
        { KEYCODE_AC_BACK, 4 }, { KEYCODE_AC_FORWARD, 125 }, { KEYCODE_AC_REFRESH, 285 }, { KEYCODE_AC_FIND, 84 }, { KEYCODE_AC_BOOKMARKS, 174 },
        /* The phone's own at its side, which BB10 goes by itself too. (Its power key no app of Android's is ever told of.) */
        { KEYCODE_VOLUME_UP, 24 }, { KEYCODE_VOLUME_DOWN, 25 }, { KEYCODE_MENU_VALUE_INCREASE, 24 }, { KEYCODE_MENU_VALUE_DECREASE, 25 }, { KEYCODE_MUTE, 164 },
        /* A keyboard's for what plays (media_key). */
        { KEYCODE_PLAY, 126 }, { KEYCODE_PLAY_PAUSE, 85 }, { KEYCODE_STOP, 86 }, { KEYCODE_SCAN_NEXT, 87 }, { KEYCODE_SCAN_PREVIOUS, 88 }, { KEYCODE_REWIND, 89 },
        { KEYCODE_FAST_FORWARD, 90 }, { KEYCODE_RECORD, 130 }, { KEYCODE_CONSUMER_KEYS + 0x11, 127 },
    };
    size_t i;
    if (cap >= 'a' && cap <= 'z') return 29 + cap - 'a';
    if (cap >= 'A' && cap <= 'Z') return 29 + cap - 'A';
    if (cap >= '0' && cap <= '9') return 7 + cap - '0';
    for (i = 0; i < sizeof(some) / sizeof(some[0]); i++) if (some[i].cap == cap) return some[i].key;
    return 0;
}

/* Android's keys for what plays: play, pause, stop, next, previous, back and on, record. */
static bool media_key(int key) { return key == 126 || key == 127 || (key >= 85 && key <= 90) || key == 130; }

/* Android's key for a character, and the meta with which it is that one (Shift's, for what stands above another: '?' over '/'); 0: none. */
int player_android_key(unsigned c, int *extra)
{
    static const char above[] = "!1\"'$4%5&7(9)0:;<,>.?/^6_-{[|\\}]~`";
    const char *p;
    int key = android_key((int)c);
    *extra = 0;
    for (p = above; !key && *p; p += 2) if ((unsigned char)p[0] == c) {
        key = android_key(p[1]);
        *extra = 0x41;
    }
    return key;
}

/* A key by Android's number, pressed or let go of, with the phone's modifiers as Android's meta and `extra` more. */
bool player_input_android_key(int key, bool down, int mods, int extra)
{
    static bool said;
    if (!key) return false;
    /* (While the app is the phone's player BB10 brings it these by itself, nowplaying.c, whoever's they are: twice, and it plays on.) */
    if (media_key(key) && player_nowplaying_has()) return true;
    if (!said) {
        said = true;
        megler_input_device(MEGLER_DEVICE_ID_KEYBOARD, MEGLER_DEVICE_KEYBOARD, true, "Keyboard", 0, 0);
        player_log("input: a keyboard of keys");
    }
    megler_key_meta(key, down, meta_of(mods) | extra);
    return true;
}

/* A key as a key, not text: false when Android has none for it. */
bool player_input_key(screen_event_t sev, int extra)
{
    static int told;
    int flags = 0, cap = 0, sym = 0, mods = 0, key;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_FLAGS, &flags);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_CAP, &cap);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_SYM, &sym);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
    sym = player_key_norm(sym, cap);
    cap = player_key_norm(cap, sym);
    key = android_key(flags & KEY_CAP_VALID ? cap : sym);
    if (!key && (flags & KEY_SYM_VALID)) key = android_key(sym);
    /* (Of the keys that are no text, for phones nobody here has. A letter's is never in the log: it may be of a password.) */
    if (sym >= 0xF000 && sym < 0xF900 && told < 40) {
        told++;
        player_log("input: the key 0x%x (cap 0x%x, flags 0x%x, with 0x%x): Android's %d", (unsigned)sym, (unsigned)cap, (unsigned)flags, (unsigned)mods, key);
    }
    return player_input_android_key(key, (flags & KEY_DOWN) != 0, mods, extra);
}

/* ------------------------------------------------------------------------------------------------------------ a mouse */

static void mouse_event(screen_event_t sev)
{
    static bool said;
    static int had;
    int buttons = 0, at[2] = { 0, 0 }, wheel = 0, sideways = 0, now;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_BUTTONS, &buttons);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_SOURCE_POSITION, at);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_MOUSE_WHEEL, &wheel);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_MOUSE_HORIZONTAL_WHEEL, &sideways);
    if (!said) {
        said = true;
        megler_input_device(MEGLER_DEVICE_ID_MOUSE, MEGLER_DEVICE_MOUSE, true, "Mouse", 0, 0);
        player_log("input: a mouse, at %d,%d", at[0], at[1]);
    }
    now = (buttons & SCREEN_LEFT_MOUSE_BUTTON ? MEGLER_BUTTON_PRIMARY : 0) | (buttons & SCREEN_RIGHT_MOUSE_BUTTON ? MEGLER_BUTTON_SECONDARY : 0) |
          (buttons & SCREEN_MIDDLE_MOUSE_BUTTON ? MEGLER_BUTTON_TERTIARY : 0);
    if (wheel) megler_mouse(MEGLER_MOUSE_WHEEL, (float)at[0], (float)at[1], (float)wheel);
    if (sideways) megler_mouse(MEGLER_MOUSE_HWHEEL, (float)at[0], (float)at[1], (float)sideways);
    if (now || now != had) megler_mouse(MEGLER_MOUSE_BUTTONS, (float)at[0], (float)at[1], (float)now);
    else if (!wheel && !sideways) megler_mouse(MEGLER_MOUSE_HOVER, (float)at[0], (float)at[1], 0);
    had = now;
}

/* ------------------------------------------------------------------------------------------------- game controllers */

#define PADS 4
static struct {
    screen_device_t device;                      /* NULL: no such pad */
    int buttons;
    float axes[MEGLER_GAMEPAD_AXES];
} g_pads[PADS];

static int pad_of(screen_device_t device)
{
    char name[128] = "";
    int vendor = 0, product = 0, i, slot = -1;
    for (i = 0; i < PADS; i++) {
        if (g_pads[i].device == device) return i;
        if (!g_pads[i].device && slot < 0) slot = i;
    }
    if (slot < 0) return -1;
    memset(&g_pads[slot], 0, sizeof(g_pads[slot]));
    g_pads[slot].device = device;
    screen_get_device_property_cv(device, SCREEN_PROPERTY_ID_STRING, (int)sizeof(name) - 1, name);
    screen_get_device_property_iv(device, SCREEN_PROPERTY_VENDOR, &vendor);
    screen_get_device_property_iv(device, SCREEN_PROPERTY_PRODUCT, &product);
    if (!name[0]) snprintf(name, sizeof(name), "Game controller");
    megler_input_device(MEGLER_DEVICE_ID_GAMEPADS + slot, MEGLER_DEVICE_GAMEPAD, true, name, vendor, product);
    player_log("input: a game controller, %s (%04x:%04x)", name, vendor, product);
    return slot;
}

/*
 * A Classic's trackpad is a joystick to Screen, one without a name (below), which a controller has. Asked of each device once in a row: it has 130 events a second. Its maker and its product
 * are said in the log alone: that the one seen had none is by a question for a number, and Screen has them as texts.
 */
static bool is_trackpad(screen_device_t device)
{
    static screen_device_t last;
    static bool is;
    char name[128] = "", vendor[64] = "", product[64] = "";
    int kind = 0;
    if (device == last) return is;
    last = device;
    is = false;
    if (screen_get_device_property_iv(device, SCREEN_PROPERTY_TYPE, &kind) != 0 || kind != SCREEN_EVENT_JOYSTICK) return false;
    screen_get_device_property_cv(device, SCREEN_PROPERTY_ID_STRING, (int)sizeof(name) - 1, name);
    if (name[0]) return false;
    screen_get_device_property_cv(device, SCREEN_PROPERTY_VENDOR, (int)sizeof(vendor) - 1, vendor);
    screen_get_device_property_cv(device, SCREEN_PROPERTY_PRODUCT, (int)sizeof(product) - 1, product);
    player_log("input: a joystick without a name, the phone's trackpad (its maker \"%s\", its product \"%s\")", vendor, product);
    return is = true;
}

static bool is_pad(screen_device_t device)
{
    int kind = 0;
    return screen_get_device_property_iv(device, SCREEN_PROPERTY_TYPE, &kind) == 0 && (kind == SCREEN_EVENT_GAMEPAD || kind == SCREEN_EVENT_JOYSTICK) && !is_trackpad(device);
}

static float stick(int v) { return v <= -127 ? -1.0f : v >= 127 ? 1.0f : v > -8 && v < 8 ? 0.0f : (float)v / 127.0f; }

static void pad_event(screen_event_t sev, int type)
{
    static const struct { int button, key; } keys[] = {
        { SCREEN_A_GAME_BUTTON, 96 }, { SCREEN_B_GAME_BUTTON, 97 }, { SCREEN_C_GAME_BUTTON, 98 }, { SCREEN_X_GAME_BUTTON, 99 }, { SCREEN_Y_GAME_BUTTON, 100 }, { SCREEN_Z_GAME_BUTTON, 101 },
        { SCREEN_L1_GAME_BUTTON, 102 }, { SCREEN_R1_GAME_BUTTON, 103 }, { SCREEN_L2_GAME_BUTTON, 104 }, { SCREEN_R2_GAME_BUTTON, 105 }, { SCREEN_L3_GAME_BUTTON, 106 },
        { SCREEN_R3_GAME_BUTTON, 107 }, { SCREEN_MENU1_GAME_BUTTON, 109 }, { SCREEN_MENU2_GAME_BUTTON, 108 }, { SCREEN_MENU3_GAME_BUTTON, 110 },
        { SCREEN_DPAD_UP_GAME_BUTTON, 19 }, { SCREEN_DPAD_DOWN_GAME_BUTTON, 20 }, { SCREEN_DPAD_LEFT_GAME_BUTTON, 21 }, { SCREEN_DPAD_RIGHT_GAME_BUTTON, 22 },
    };
    screen_device_t device = NULL;
    int buttons = 0, left[3] = { 0, 0, 0 }, right[3] = { 0, 0, 0 }, slot, changed;
    float axes[MEGLER_GAMEPAD_AXES];
    size_t i;
    if (screen_get_event_property_pv(sev, SCREEN_PROPERTY_DEVICE, (void **)&device) != 0 || !device || (slot = pad_of(device)) < 0) return;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_BUTTONS, &buttons);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_ANALOG0, left);
    if (type == SCREEN_EVENT_GAMEPAD) screen_get_event_property_iv(sev, SCREEN_PROPERTY_ANALOG1, right);
    changed = buttons ^ g_pads[slot].buttons;
    g_pads[slot].buttons = buttons;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (changed & keys[i].button) megler_device_key(MEGLER_DEVICE_ID_GAMEPADS + slot, keys[i].key, (buttons & keys[i].button) != 0, 0);
    axes[MEGLER_AXIS_X] = stick(left[0]);
    axes[MEGLER_AXIS_Y] = stick(left[1]);
    axes[MEGLER_AXIS_Z] = stick(right[0]);
    axes[MEGLER_AXIS_RZ] = stick(right[1]);
    axes[MEGLER_AXIS_LTRIGGER] = buttons & SCREEN_L2_GAME_BUTTON ? 1.0f : 0.0f;
    axes[MEGLER_AXIS_RTRIGGER] = buttons & SCREEN_R2_GAME_BUTTON ? 1.0f : 0.0f;
    axes[MEGLER_AXIS_HAT_X] = (float)(!!(buttons & SCREEN_DPAD_RIGHT_GAME_BUTTON) - !!(buttons & SCREEN_DPAD_LEFT_GAME_BUTTON));
    axes[MEGLER_AXIS_HAT_Y] = (float)(!!(buttons & SCREEN_DPAD_DOWN_GAME_BUTTON) - !!(buttons & SCREEN_DPAD_UP_GAME_BUTTON));
    if (memcmp(axes, g_pads[slot].axes, sizeof(axes)) != 0) {
        memcpy(g_pads[slot].axes, axes, sizeof(axes));
        megler_gamepad_axes(MEGLER_DEVICE_ID_GAMEPADS + slot, axes);
    }
}

static void device_event(screen_event_t sev)
{
    screen_device_t device = NULL;
    int there = 1, i;
    if (screen_get_event_property_pv(sev, SCREEN_PROPERTY_DEVICE, (void **)&device) != 0 || !device) return;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_ATTACHED, &there);
    if (there) {
        if (is_pad(device)) pad_of(device);
        return;
    }
    for (i = 0; i < PADS; i++)
        if (g_pads[i].device == device) {
            megler_input_device(MEGLER_DEVICE_ID_GAMEPADS + i, MEGLER_DEVICE_GAMEPAD, false, NULL, 0, 0);
            player_log("input: the game controller %d is gone", i + 1);
            g_pads[i].device = NULL;
        }
}

/* An app lists the controllers as it starts: those there are, before their first event. */
void player_input_begin(void)
{
    int n = 0, i;
    screen_device_t devices[32];
    if (screen_get_context_property_iv(g_player.ctx, SCREEN_PROPERTY_DEVICE_COUNT, &n) != 0 || n <= 0 || n > 32) return;
    if (screen_get_context_property_pv(g_player.ctx, SCREEN_PROPERTY_DEVICES, (void **)devices) != 0) return;
    for (i = 0; i < n; i++)
        if (is_pad(devices[i])) pad_of(devices[i]);
}

/* ------------------------------------------------------------------------------------------------------- a trackpad */

/*
 * A Classic's, by Alex Nguyen's measuring on one: a joystick of no name whose events say how far a finger went over it since the last one (SCREEN_PROPERTY_DISPLACEMENT; its sticks stay at
 * nothing), 2 to 7 counts each and 130 a second as a finger walks, and whether it is pressed (the button A). To Android it is a phone's own arrow keys (KEYCODE_DPAD_*), one for each 60
 * counts, some ten a second, or for 30 where the finger goes fast; its press is the middle one's (KEYCODE_DPAD_CENTER), and in a text field the arrows are the cursor's.
 */
#define TRACK_STEP 60
#define TRACK_FAST 12                            /* counts of one event */

static void track_arrows(int key, int n)
{
    if (n > 8) n = 8;
    while (n-- > 0) {
        if (player_keyboard_arrow(key)) continue;
        megler_key_meta(key, true, 0);
        megler_key_meta(key, false, 0);
    }
}

static void track_event(screen_event_t sev)
{
    static int x, y, told;
    static bool pressed;
    int went[2] = { 0, 0 }, buttons = 0, step, n;
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_DISPLACEMENT, went);
    screen_get_event_property_iv(sev, SCREEN_PROPERTY_BUTTONS, &buttons);
    if (!told) megler_input_device(MEGLER_DEVICE_ID_KEYBOARD, MEGLER_DEVICE_KEYBOARD, true, "Keyboard", 0, 0);
    if (told < 4) {
        told++;
        player_log("input: a trackpad: went %d,%d, buttons %#x", went[0], went[1], (unsigned)buttons);
    }
    step = abs(went[0]) + abs(went[1]) >= TRACK_FAST ? TRACK_STEP / 2 : TRACK_STEP;
    x += went[0];
    y += went[1];
    /* (One way at a time, the one it went further.) */
    if (abs(x) >= abs(y)) {
        if ((n = x / step)) track_arrows(n > 0 ? 22 : 21, abs(n)), x -= n * step, y = 0;
    } else if ((n = y / step)) {
        track_arrows(n > 0 ? 20 : 19, abs(n)), y -= n * step, x = 0;
    }
    if ((buttons != 0) != pressed) {
        pressed = !pressed;
        x = y = 0;
        megler_key_meta(23, pressed, 0);
    }
}

bool player_input_screen(screen_event_t sev, int type)
{
    static unsigned known;
    screen_device_t device = NULL;
    switch (type) {
    case SCREEN_EVENT_POINTER: mouse_event(sev); return true;
    case SCREEN_EVENT_JOYSTICK:
        if (screen_get_event_property_pv(sev, SCREEN_PROPERTY_DEVICE, (void **)&device) == 0 && device && is_trackpad(device)) {
            track_event(sev);
            return true;
        }
        /* fall through */
    case SCREEN_EVENT_GAMEPAD: pad_event(sev, type); return true;
    case SCREEN_EVENT_DEVICE: device_event(sev); return true;
    default:
        /* (Of other phones than the one this was made on: what they send that nobody here takes is said once.) */
        if (type >= SCREEN_EVENT_JOG && type < 32 && !(known & (1u << type))) {
            known |= 1u << type;
            if (type == SCREEN_EVENT_JOG || type == SCREEN_EVENT_GESTURE || type == SCREEN_EVENT_INPUT_CONTROL) player_log("input: an event of the kind %d, which nothing is made of", type);
        }
        return false;
    }
}
