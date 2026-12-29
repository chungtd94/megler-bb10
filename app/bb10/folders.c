/*
 * Megler on BlackBerry 10: the phone's folders in an app's /sdcard (megler_storage_host's links), as the W10M shell's
 * Android Storage (Settings > Android Storage there, StorageHost.cpp) puts the phone's Documents, Downloads, Music,
 * Pictures and Videos where an Android app looks for them. On BB10 they are folders of the shared area every app with
 * access_shared reads and writes, so a link is the folder itself, opened by path with the host layer's own functions (the
 * core's tests do the same with their stand-in, core/tests/mg_storage_tests.c); the layer's flags, kinds and errors are
 * megler.h's (run/mg_run.c checks so). The memory card is one more, "SD Card", while there is one: a file moved between it
 * and the others is copied by the app, as between two disks.
 *
 * Which of them an app sees: Megler's setting megler.folders, the names joined by commas ("Download,Pictures"), else all;
 * an app's own app.<package>.folders over it, "none" for none.
 */
#include "player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host/mg_host.h"

typedef struct folder {
    const char *name;     /* in /sdcard */
    const char *path;     /* on the phone */
} folder;

static const folder k_folders[] = {
    { "Download", "/accounts/1000/shared/downloads" },
    { "Documents", "/accounts/1000/shared/documents" },
    { "Music", "/accounts/1000/shared/music" },
    { "Pictures", "/accounts/1000/shared/photos" },
    { "Movies", "/accounts/1000/shared/videos" },
    { "DCIM", "/accounts/1000/shared/camera" },
    { "Books", "/accounts/1000/shared/books" },
    { "Podcasts", "/accounts/1000/shared/voice" },
    { "SD Card", "/accounts/1000/removable/sdcard" },
};
#define NFOLDERS ((int)(sizeof(k_folders) / sizeof(k_folders[0])))

static megler_storage_link g_links[NFOLDERS];
static const char *g_paths[NFOLDERS];
static int g_count;

static char *path_of(int link, const char *rel)
{
    char *p;
    size_t n;
    if (link < 0 || link >= g_count) return NULL;
    n = strlen(g_paths[link]) + strlen(rel) + 2;
    p = (char *)malloc(n);
    if (!p) return NULL;
    if (rel[0]) snprintf(p, n, "%s/%s", g_paths[link], rel);
    else snprintf(p, n, "%s", g_paths[link]);
    return p;
}

static void *MEGLER_CB f_open(void *user, int link, const char *rel, int flags, int kind, int *err)
{
    char *p = path_of(link, rel);
    void *h;
    (void)user;
    if (!p) { *err = MEGLER_STORAGE_NOT_FOUND; return NULL; }
    h = mg_host_open_handle(p, flags, kind, err);
    free(p);
    return h;
}

static bool MEGLER_CB f_mkdir(void *user, int link, const char *rel, int *err)
{
    char *p = path_of(link, rel);
    bool ok;
    (void)user;
    if (!p) { *err = MEGLER_STORAGE_NOT_FOUND; return false; }
    ok = mg_path_mkdir(p, err);
    free(p);
    return ok;
}

static bool MEGLER_CB f_remove(void *user, int link, const char *rel, bool dir, int *err)
{
    char *p = path_of(link, rel);
    bool ok;
    (void)user;
    if (!p) { *err = MEGLER_STORAGE_NOT_FOUND; return false; }
    ok = dir ? mg_path_rmdir(p, err) : mg_path_remove(p, err);
    free(p);
    return ok;
}

static bool MEGLER_CB f_rename(void *user, int from_link, const char *from, int to_link, const char *to, int *err)
{
    char *a = path_of(from_link, from), *b = path_of(to_link, to);
    bool ok = false;
    (void)user;
    if (!a || !b) *err = MEGLER_STORAGE_NOT_FOUND;
    else ok = mg_path_rename(a, b, err);
    free(a);
    free(b);
    return ok;
}

static bool listed(const char *list, const char *name)
{
    size_t n = strlen(name);
    const char *p = list;
    while ((p = strstr(p, name))) {
        if ((p == list || p[-1] == ',') && (p[n] == ',' || !p[n])) return true;
        p += n;
    }
    return false;
}

bool player_storage_name(const char *path, char *name, size_t cap)
{
    int i;
    for (i = 0; i < g_count; i++) {
        const size_t n = strlen(g_paths[i]);
        if (strncmp(path, g_paths[i], n) || path[n] != '/' || !path[n + 1]) continue;
        return (size_t)snprintf(name, cap, "%s/%s", g_links[i].name, path + n + 1) < cap;
    }
    return false;
}

megler_storage_host player_storage_host(const char *package)
{
    megler_storage_host h;
    char list[512] = "";
    bool all = !player_setting(package, "folders", list, sizeof(list));
    int i;
    memset(&h, 0, sizeof(h));
    g_count = 0;
    if (!all && !strcmp(list, "none")) {
        player_log("storage: none of the phone's folders in /sdcard (the app's setting)");
        return h;
    }
    for (i = 0; i < NFOLDERS; i++) {
        mg_stat st;
        if (!all && !listed(list, k_folders[i].name)) continue;
        if (!mg_path_stat(k_folders[i].path, &st, NULL) || !st.is_dir) continue;
        g_links[g_count].name = k_folders[i].name;
        g_links[g_count].writable = true;
        g_paths[g_count] = k_folders[i].path;
        g_count++;
    }
    h.links = g_links;
    h.link_count = g_count;
    h.open = f_open;
    h.make_folder = f_mkdir;
    h.remove = f_remove;
    h.rename = f_rename;
    {
        char said[400] = "";
        for (i = 0; i < g_count; i++) {
            strcat(said, i ? ", " : "");
            strcat(said, g_links[i].name);
        }
        player_log("storage: the phone's folders in /sdcard: %s", g_count ? said : "none there");
    }
    return h;
}
