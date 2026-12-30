/*
 * Whether Screen gives a program the session by which the touches of a Passport's keys come (app/bb10/keys.c), and what the phone's input devices are to it: their numbers (0: the screen's own), kinds and
 * names. Nothing is shown. With a number of seconds it listens so long and says of each touch whose it is by that rule: a window's, the session's of the screen, or the keys' -- never where.
 *
 *   keysession [<seconds>]
 */
#include <errno.h>
#include <screen/screen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv)
{
    static const int below = -1, others_too = SCREEN_SENSITIVITY_MASK_CONTINUE;
    screen_context_t ctx;
    screen_session_t s = NULL;
    screen_device_t d[64];
    screen_event_t ev;
    int n = 0, i, zorder = 99, sensitivity = 99, kind = 0, seconds = argc > 1 ? atoi(argv[1]) : 0, window_s = 0, screen_s = 0, keys = 0, other = 0;
    if (screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT) != 0) { printf("no context: %s\n", strerror(errno)); return 1; }
    screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DEVICE_COUNT, &n);
    printf("%d devices\n", n);
    if (n > 0 && n <= 64 && screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DEVICES, (void **)d) == 0)
        for (i = 0; i < n; i++) {
            char name[128] = "";
            int id = -1, type = -1;
            screen_get_device_property_iv(d[i], SCREEN_PROPERTY_ID, &id);
            screen_get_device_property_iv(d[i], SCREEN_PROPERTY_TYPE, &type);
            screen_get_device_property_cv(d[i], SCREEN_PROPERTY_ID_STRING, sizeof(name) - 1, name);
            printf("  number %d, kind %d, \"%s\"\n", id, type, name);
        }
    if (screen_create_session_type(&s, ctx, SCREEN_EVENT_MTOUCH_TOUCH) != 0) { printf("no session: %s\n", strerror(errno)); return 1; }
    printf("the session made; below all: %s;", screen_set_session_property_iv(s, SCREEN_PROPERTY_ZORDER, &below) ? strerror(errno) : "taken");
    printf(" others too: %s", screen_set_session_property_iv(s, SCREEN_PROPERTY_SENSITIVITY, &others_too) ? strerror(errno) : "taken");
    screen_get_session_property_iv(s, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_get_session_property_iv(s, SCREEN_PROPERTY_SENSITIVITY, &sensitivity);
    screen_get_session_property_iv(s, SCREEN_PROPERTY_TYPE, &kind);
    printf(" (it says %d, 0x%x, of the kind %d)\n", zorder, sensitivity, kind);
    screen_create_event(&ev);
    if (seconds) {
        const time_t end = time(NULL) + seconds;
        while (time(NULL) < end) {
            int type = 0, id = -1;
            void *w = NULL, *es = NULL, *dev = NULL;
            if (screen_get_event(ctx, ev, 200000000ull) != 0) break;
            screen_get_event_property_iv(ev, SCREEN_PROPERTY_TYPE, &type);
            if (type < SCREEN_EVENT_MTOUCH_TOUCH || type > SCREEN_EVENT_MTOUCH_RELEASE) continue;
            if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_WINDOW, &w) == 0 && w) { window_s++; continue; }
            if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_SESSION, &es) != 0 || es != s) { other++; continue; }
            if (screen_get_event_property_pv(ev, SCREEN_PROPERTY_DEVICE, &dev) == 0 && dev) screen_get_device_property_iv(dev, SCREEN_PROPERTY_ID, &id);
            if (id == 0) screen_s++; else keys++;
        }
        printf("in %d s: %d of a window, %d of the screen by the session, %d of the keys, %d others\n", seconds, window_s, screen_s, keys, other);
    }
    screen_destroy_event(ev);
    screen_destroy_session(s);
    screen_destroy_context(ctx);
    return 0;
}
