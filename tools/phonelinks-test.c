/*
 * What the phone opens for the addresses the framework asks it by (app/bb10/phonelinks.h): each that megler/WindowsApps.java can give has the phone's own, or is known to have none.
 *
 *   gcc -std=gnu99 -Wall -Iapp/bb10 -o phonelinks-test tools/phonelinks-test.c && ./phonelinks-test core/framework-overlay/megler/WindowsApps.java
 */
#include <stdio.h>
#include <stdlib.h>
#include "phonelinks.h"

static int checks, failed;
static void is(const char *uri, const char *want)
{
    const char *got = phone_link(uri);
    checks++;
    if (want && got ? !strcmp(want, got) : want == got) return;
    failed++;
    printf("FAIL %s: %s, not %s\n", uri, got ? got : "nothing", want ? want : "nothing");
}

/* What BlackBerry 10's maps are asked for an address of a place; want NULL: nothing (the maps are opened as they are). */
static void map(const char *uri, const char *want)
{
    char got[900] = "";
    const bool is_one = phone_map(uri, got, sizeof(got));
    checks++;
    if (want ? is_one && !strcmp(want, got) : !is_one) return;
    failed++;
    printf("FAIL %s: %s, not %s\n", uri, is_one ? got : "nothing", want ? want : "nothing");
}
static void said(const char *uri, const char *want)
{
    char got[300];
    phone_link_said(uri, got, sizeof(got));
    checks++;
    if (!strcmp(got, want)) return;
    failed++;
    printf("FAIL the log says %s, not %s\n", got, want);
}
static void maps(void)
{
#define PLACE(at, more) "JSON {\"view_mode\":\"map\",\"placemark\":{" at more ",\"geocode\":false},\"geolocation\":true}"
#define SEARCH(words, more) "JSON {\"view_mode\":\"map\",\"search\":\"" words "\",\"search_pattern\":\"radial\"" more ",\"geolocation\":true}"
#define WAY(end, more) "JSON {\"view_mode\":\"nav\",\"nav_end\":{" end "},\"nav_options\":{\"nav_mode\":\"fastest\"" more "},\"geolocation\":true}"
#define EIFFEL "\"latitude\":48.858400,\"longitude\":2.294500"
    char uri[2200], out[2048];
    int i;
    map("geo:48.8584,2.2945", PLACE(EIFFEL, ""));
    map("geo:48.8584,2.2945?z=17", PLACE(EIFFEL, ""));
    map("GEO:48.8584,2.2945,35;u=20", PLACE(EIFFEL, ""));
    map("geo:0,0?q=48.8584,2.2945(Eiffel Tower)", PLACE(EIFFEL, ",\"name\":\"Eiffel Tower\""));
    map("geo:0,0?z=3&q=48.8584%2C2.2945%28Tour+%22E%22+%5C+%28Paris%29%29", PLACE(EIFFEL, ",\"name\":\"Tour \\\"E\\\" \\\\ (Paris)\""));
    map("geo:48.8584,2.2945?q=48.8584,2.2945", PLACE(EIFFEL, ""));
    map("geo:-33.856784,+151.215297", PLACE("\"latitude\":-33.856784,\"longitude\":151.215297", ""));
    map("geo:-0.0000014,-0.05", PLACE("\"latitude\":-0.000001,\"longitude\":-0.050000", ""));
    map("geo:0,0?q=pizza", SEARCH("pizza", ""));
    map("geo:0,0?q=ul.+Lenina%2C+1", SEARCH("ul. Lenina, 1", ""));
    map("geo:0,0?q=%D0%9C%D0%BE%D1%81%D0%BA%D0%B2%D0%B0", SEARCH("\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0", ""));
    map("geo:48.8584,2.2945?q=cafe%0A", SEARCH("cafe\\u000a", ",\"search_center\":{\"longitude\":2.294500,\"latitude\":48.858400}"));
    map("geo:0,0?q=10,20 Baker Street", SEARCH("10,20 Baker Street", ""));
    map("geo:0,0?q=95,20", SEARCH("95,20", ""));
    map("geo:0,0", NULL);
    map("geo:0,0?q=", NULL);
    map("geo:", NULL);
    map("geo:91,0", NULL);
    map("geo:0,180.0000011", NULL);
    map("geo:99999999999999999999,1", NULL);
    map("https://example.com/?q=1,2", NULL);
    map("google.navigation:q=48.8584,2.2945", WAY(EIFFEL, ",\"transport_mode\":\"car\""));
    map("google.navigation:q=48.8584,2.2945(Tower)&mode=w&avoid=tf", WAY("\"properties\":{\"name\":\"Tower\"}," EIFFEL, ",\"avoid_tolls\":true,\"transport_mode\":\"pedestrian\""));
    map("google.navigation:q=48.8584,2.2945&avoid=ht&mode=d", WAY(EIFFEL, ",\"avoid_highways\":true,\"avoid_tolls\":true,\"transport_mode\":\"car\""));
    map("google.navigation:///?ll=48.8584,2.2945", WAY(EIFFEL, ",\"transport_mode\":\"car\""));
    map("google.navigation:q=Red+Square", SEARCH("Red Square", ""));
    map("google.navigation:", NULL);
    /* (Words of any length and any bytes: whole letters, no mark left open, or nothing at all.) */
    for (i = 0; i < 700; i++) {
        const int wide = i % 3;
        size_t n = (size_t)sprintf(uri, "geo:0,0?q="), k;
        for (k = 0; k < (size_t)i; k++) n += (size_t)sprintf(uri + n, "%s", wide == 0 ? "a" : wide == 1 ? "\xD0\x9C" : "%22");
        checks++;
        if (phone_map(uri, out, sizeof(out)) ? strncmp(out, "JSON {", 6) || out[strlen(out) - 1] != '}' : i > 0 && i < 600) { failed++; printf("FAIL %d letters of %d bytes: %s\n", i, wide, out); break; }
        for (k = 0; out[k]; k++) {
            const unsigned char c = (unsigned char)out[k];
            const size_t more = c >= 0xC0 ? 1 : 0;
            if (c >= 0x80 && c < 0xC0) { failed++; printf("FAIL half a letter in %d of them\n", i); break; }
            if (more && ((unsigned char)out[k + 1] & 0xC0) != 0x80) { failed++; printf("FAIL a letter cut in %d of them\n", i); break; }
            k += more;
        }
    }
    said("geo:48.8584,2.2945", "geo:...");
    said("mailto:someone@example.com?subject=x", "mailto:...");
    said("tel:", "tel:");
    said("tel:+123", "tel:...");
    said("https://example.com/a?b=c", "https://example.com...");
    said("https://example.com", "https://example.com");
    said("https://me:secret@example.com/", "https:...");
    said("settings://bluetooth", "settings://bluetooth");
    said("megler:storage", "megler:storage");
    said("nothing", "nothing");
}

/* The strings of the Java source that `before` stands right before. */
static int each(const char *text, const char *before, const char *add)
{
    /* (Windows' pages BlackBerry 10 has none for: its settings open at their first page.) */
    static const char *const none[] = { "", "batterysaver", "batterysaver-usagedetails", "printers", "developers" };
    int n = 0;
    const char *p = text;
    while ((p = strstr(p, before)) != NULL) {
        char uri[200];
        const char *q, *got;
        size_t len, i;
        p += strlen(before);
        if (!(q = strchr(p, '"')) || (len = (size_t)(q - p)) > 150) continue;
        snprintf(uri, sizeof(uri), "%s%.*s", add, (int)len, p);
        got = phone_link(uri);
        n++;
        checks++;
        if (!strncmp(uri, "ms-settings:", 12)) {
            bool first = false;
            for (i = 0; i < sizeof(none) / sizeof(none[0]); i++) if (!strcmp(uri + 12, none[i])) first = true;
            if (!got || strncmp(got, "settings://", 11) || first != !got[11]) { failed++; printf("FAIL %s: %s\n", uri, got ? got : "nothing"); }
        } else if (got ? !strncmp(got, "ms-", 3) : strcmp(uri, "ms-clock:") && strcmp(uri, "ms-people:") && strcmp(uri, "calculator:") && strcmp(uri, "msnweather:")) {
            failed++;
            printf("FAIL %s: %s\n", uri, got ? got : "nothing");
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    is("ms-settings:", "settings://");
    is("ms-settings:privacy-location", "settings://location");
    is("ms-settings:network-wifi", "settings://wifi");
    is("ms-settings:network-status", "settings://networkconnections");
    is("ms-settings:typing", "settings://language/keyboard");
    is("ms-settings:printers", "settings://");
    is("ms-settings-connectabledevices:devicediscovery", "settings://");
    is("mailto:", "pim:application/vnd.blackberry.hub");
    is("mailto:a@b.c?subject=x", "mailto:a@b.c?subject=x");
    is("sms:", "pim:application/vnd.blackberry.hub");
    is("sms:+123?body=x", "sms:+123?body=x");
    is("tel:", "tel:");
    is("tel:+123", "tel:+123");
    is("HTTPS://example.com/", "HTTPS://example.com/");
    is("geo:0,0?q=x", "geo:0,0?q=x");
    is("outlookcal:", "calendar://");
    is("mswindowsmusic:", "music://songs");
    is("ms-photos:", "photos://");
    is("bingmaps:", "maps://");
    is("megler:storage", "megler:storage");
    is("settings://bluetooth", "settings://bluetooth");
    is("ms-people:", NULL);
    is("ms-people:savetocontact?FirstName=x", NULL);
    is("ms-clock:", NULL);
    is("calculator:", NULL);
    is("msnweather:", NULL);
    is("tg://resolve?domain=x", NULL);
    is("fb://profile/1", NULL);
    is("whatsapp://send", NULL);
    is("httpsx://", NULL);
    is("", NULL);
    is(NULL, NULL);
    maps();
    if (argc > 1) {
        FILE *f = fopen(argv[1], "rb");
        char *t = calloc(1, 1 << 20);
        int n = 0;
        if (!f || !t || !fread(t, 1, (1 << 20) - 1, f)) { printf("no %s\n", argv[1]); return 1; }
        n += each(t, "        settings(\"", "ms-settings:");
        n += each(t, "        page(\"", "");
        n += each(t, "        APPS.put(Intent.CATEGORY_APP_EMAIL, \"", "") + each(t, "_MESSAGING, \"", "") + each(t, "_CALENDAR, \"", "") + each(t, "_CONTACTS, \"", "") + each(t, "_CALCULATOR, \"", "") + each(t, "_GALLERY, \"", "") +
             each(t, "_MAPS, \"", "") + each(t, "_MUSIC, \"", "") + each(t, "_WEATHER\", \"", "");
        printf("%d addresses of the framework's\n", n);
        free(t);
        fclose(f);
        checks++;
        if (n < 40) { failed++; printf("FAIL: only %d of them were found\n", n); }
    }
    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
