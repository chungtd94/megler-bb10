/*
 * What the framework asks the phone to open, as BlackBerry 10 has it (keyboard.c; tools/phonelinks-test.c). megler.WindowsApps names a phone's own apps and the pages of its settings by Windows' addresses, for each
 * intent that Android has for them; BlackBerry 10 has settings://<page>, of which its libsettings.so knows some thirty, and the addresses that bps/navigator.h lists for its apps. Its clock, its calculator, its weather
 * and its contacts have none.
 */
#ifndef PHONELINKS_H
#define PHONELINKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The phone's own address for `uri`: itself where it needs no other, NULL where the phone has nothing for it. */
static const char *phone_link(const char *uri)
{
    /* (An address that ends with ':' here stands for that one alone, with nothing after it; one with '*' for all that begin so.) */
    static const char *const k[][2] = {
        { "ms-settings:network-wifi*", "settings://wifi" }, { "ms-settings:network-mobilehotspot*", "settings://tethering" }, { "ms-settings:network-vpn*", "settings://vpn" },
        { "ms-settings:network*", "settings://networkconnections" }, { "ms-settings:datausage*", "settings://networkconnections" }, { "ms-settings:bluetooth*", "settings://bluetooth" },
        { "ms-settings:display*", "settings://display" }, { "ms-settings:nightlight*", "settings://display" }, { "ms-settings:personalization*", "settings://display" },
        { "ms-settings:sound*", "settings://sound" }, { "ms-settings:notifications*", "settings://notification" }, { "ms-settings:quiethours*", "settings://notification" },
        { "ms-settings:privacy-location*", "settings://location" }, { "ms-settings:privacy*", "settings://security" }, { "ms-settings:signinoptions*", "settings://password" },
        { "ms-settings:dateandtime*", "settings://datetime" }, { "ms-settings:regionlanguage*", "settings://language" }, { "ms-settings:speech*", "settings://language" },
        { "ms-settings:typing*", "settings://language/keyboard" }, { "ms-settings:easeofaccess*", "settings://accessibility" }, { "ms-settings:about*", "settings://about" },
        { "ms-settings:windowsupdate*", "settings://softwareupdate" }, { "ms-settings:appsfeatures*", "settings://appmgr" }, { "ms-settings:*", "settings://" }, { "ms-settings-*", "settings://" },
        { "mailto:", "pim:application/vnd.blackberry.hub" }, { "sms:", "pim:application/vnd.blackberry.hub" },
        { "outlookcal:*", "calendar://" }, { "bingmaps:*", "maps://" }, { "mswindowsmusic:*", "music://songs" }, { "ms-photos:*", "photos://" }, { "microsoft.windows.camera:*", "camera://" },
    };
    /* (What the phone's browser, phone, mail, messages, maps and media apps take as it is, and Megler's own pages.) */
    static const char *const own[] = { "http:", "https:", "mailto:", "tel:", "sms:", "smsto:", "geo:", "google.navigation:", "rtsp:", "pim:", "megler:", "settings:", "calendar:", "maps:", "music:", "photos:", "videos:",
                                       "camera:", "appworld:", "bbmi:", "file:" };
    size_t i;
    if (!uri) return NULL;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        const size_t n = strlen(k[i][0]);
        if (k[i][0][n - 1] == '*' ? !strncasecmp(uri, k[i][0], n - 1) : !strcasecmp(uri, k[i][0])) return k[i][1];
    }
    for (i = 0; i < sizeof(own) / sizeof(own[0]); i++) if (!strncasecmp(uri, own[i], strlen(own[i]))) return uri;
    return NULL;
}

/*
 * A place on the map, the way to one, or what is looked for there, as BlackBerry 10's own maps are asked (action bb.action.OPEN, type application/vnd.rim.map.action-v1): in the words that its
 * bb::platform::LocationMapInvoker and RouteMapInvoker send (libbbplatform.so of the NDK), "JSON " before them and all. Android's are geo:<latitude>,<longitude>[?q=<latitude>,<longitude>(<name>)|<words>]
 * and google.navigation:q=<the same>[&mode=d|w|b|l][&avoid=<t, h, f>]. false: the address is neither, or names nothing.
 */
#define PHONE_MAP_TYPE "application/vnd.rim.map.action-v1"

typedef struct phone_text {
    char *at;
    size_t n, room;
    bool full;
} phone_text;

static void phone_put(phone_text *t, const char *s)
{
    const size_t n = strlen(s);
    if (t->full || t->n + n >= t->room) { t->full = true; return; }
    memcpy(t->at + t->n, s, n + 1);
    t->n += n;
}

/* (A string of JSON's, its marks round it.) */
static void phone_put_words(phone_text *t, const char *s)
{
    phone_put(t, "\"");
    for (; *s; s++) {
        char c[12] = { 0 };
        if (*s == '"' || *s == '\\') snprintf(c, sizeof(c), "\\%c", *s);
        else if ((unsigned char)*s < 32) snprintf(c, sizeof(c), "\\u%04x", (unsigned)(unsigned char)*s);
        else c[0] = *s;
        phone_put(t, c);
    }
    phone_put(t, "\"");
}

/* (In millionths of a degree, a tenth of a metre: no locale's comma comes between.) */
static void phone_put_degrees(phone_text *t, const char *name, long v)
{
    char c[64];
    const long a = v < 0 ? -v : v;
    snprintf(c, sizeof(c), "\"%s\":%s%ld.%06ld", name, v < 0 ? "-" : "", a / 1000000, a % 1000000);
    phone_put(t, c);
}

static const char *phone_degrees(const char *s, long most, long *out)
{
    long whole = 0, part = 0, unit = 100000;
    bool minus = false, any = false;
    while (*s == ' ') s++;
    if (*s == '-' || *s == '+') minus = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++, any = true) if (whole <= most) whole = whole * 10 + (*s - '0');
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++, any = true, unit /= 10) part += (*s - '0') * unit;
    if (!any || whole > most || whole * 1000000 + part > most * 1000000) return NULL;
    *out = minus ? -(whole * 1000000 + part) : whole * 1000000 + part;
    while (*s == ' ') s++;
    return s;
}

/* "<latitude>,<longitude>": what comes behind it, or NULL. */
static const char *phone_point(const char *s, long at[2])
{
    s = phone_degrees(s, 90, &at[0]);
    return s && *s == ',' ? phone_degrees(s + 1, 180, &at[1]) : NULL;
}

static int phone_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* An address's parameter `name`, of those that begin at `s`, its codes undone. */
static bool phone_param(const char *s, const char *name, char *out, size_t room)
{
    const size_t n = strlen(name);
    size_t k = 0;
    while (s && (strncmp(s, name, n) || s[n] != '=')) {
        s = strchr(s, '&');
        if (s) s++;
    }
    out[0] = 0;
    if (!s) return false;
    for (s += n + 1; *s && *s != '&' && *s != '#'; s++) {
        int c = *s == '+' ? ' ' : (unsigned char)*s;
        if (c == '%' && phone_hex(s[1]) >= 0 && phone_hex(s[2]) >= 0) {
            c = phone_hex(s[1]) << 4 | phone_hex(s[2]);
            s += 2;
        }
        if (c && k + 1 < room) out[k++] = (char)c;
    }
    /* (Cut where a letter of several bytes would be cut through: no half of it.) */
    if (k + 1 == room) while (k && ((unsigned char)out[k - 1] & 0xC0) == 0x80) k--;
    if (k + 1 >= room - 3 && k && (unsigned char)out[k - 1] >= 0xC0) k--;
    out[k] = 0;
    return k > 0;
}

static bool phone_is_map(const char *uri) { return !strncasecmp(uri, "geo:", 4) || !strncasecmp(uri, "google.navigation:", 18); }

static bool phone_map(const char *uri, char *out, size_t room)
{
    const bool way = !strncasecmp(uri, "google.navigation:", 18);
    const char *from = uri + (way ? 18 : 4), *ask, *rest;
    char q[600], name[600] = "", how[16];
    long at[2] = { 0, 0 }, near[2] = { 0, 0 };
    phone_text t = { NULL, 0, 0, false };
    bool place, round;
    t.at = out;
    t.room = room;
    if (!phone_is_map(uri)) return false;
    ask = strchr(from, '?');
    ask = ask ? ask + 1 : way ? from : NULL;
    round = !way && phone_point(from, near) && (near[0] || near[1]);
    if (phone_param(ask, "q", q, sizeof(q)) || (way && phone_param(ask, "ll", q, sizeof(q)))) {
        rest = phone_point(q, at);
        place = rest && (!*rest || *rest == '(');
        if (place && *rest) {
            char *e;
            snprintf(name, sizeof(name), "%s", rest + 1);
            e = strrchr(name, ')');
            if (e) *e = 0;
        }
    } else {
        if (!round) return false;
        place = true;
        memcpy(at, near, sizeof(at));
    }
    phone_put(&t, "JSON {\"view_mode\":");
    if (place && way) {
        phone_put(&t, "\"nav\",\"nav_end\":{");
        if (name[0]) {
            phone_put(&t, "\"properties\":{\"name\":");
            phone_put_words(&t, name);
            phone_put(&t, "},");
        }
        phone_put_degrees(&t, "latitude", at[0]);
        phone_put(&t, ",");
        phone_put_degrees(&t, "longitude", at[1]);
        phone_put(&t, "},\"nav_options\":{\"nav_mode\":\"fastest\"");
        if (phone_param(ask, "avoid", how, sizeof(how))) {
            if (strchr(how, 'h')) phone_put(&t, ",\"avoid_highways\":true");
            if (strchr(how, 't')) phone_put(&t, ",\"avoid_tolls\":true");
        }
        phone_put(&t, phone_param(ask, "mode", how, sizeof(how)) && how[0] == 'w' ? ",\"transport_mode\":\"pedestrian\"}" : ",\"transport_mode\":\"car\"}");
    } else if (place) {
        phone_put(&t, "\"map\",\"placemark\":{");
        phone_put_degrees(&t, "latitude", at[0]);
        phone_put(&t, ",");
        phone_put_degrees(&t, "longitude", at[1]);
        if (name[0]) {
            phone_put(&t, ",\"name\":");
            phone_put_words(&t, name);
        }
        phone_put(&t, ",\"geocode\":false}");
    } else {
        phone_put(&t, "\"map\",\"search\":");
        phone_put_words(&t, q);
        phone_put(&t, ",\"search_pattern\":\"radial\"");
        if (round) {
            phone_put(&t, ",\"search_center\":{");
            phone_put_degrees(&t, "longitude", near[1]);
            phone_put(&t, ",");
            phone_put_degrees(&t, "latitude", near[0]);
            phone_put(&t, "}");
        }
    }
    phone_put(&t, ",\"geolocation\":true}");
    return !t.full;
}

/* What of an address may stand in the log, which users send to others: its kind, and of a page in the web its site; not whom a letter is to, nor what a place is. */
static void phone_link_said(const char *uri, char *out, size_t room)
{
    static const char *const whole[] = { "settings:", "megler:", "calendar:", "maps:", "music:", "photos:", "videos:", "camera:", "pim:" };
    const char *colon = strchr(uri, ':'), *end;
    size_t i;
    for (i = 0; i < sizeof(whole) / sizeof(whole[0]); i++) if (!strncasecmp(uri, whole[i], strlen(whole[i]))) colon = NULL;
    if (!colon) {
        snprintf(out, room, "%s", uri);
        return;
    }
    end = colon + 1;
    if (!strncasecmp(uri, "http", 4) && !strncmp(end, "//", 2)) {
        const char *at = strpbrk(end + 2, "/?#@");
        end = at && *at == '@' ? end : at ? at : end + strlen(end);
    }
    snprintf(out, room, "%.*s%s", (int)(end - uri), uri, *end ? "..." : "");
}

#endif /* PHONELINKS_H */
