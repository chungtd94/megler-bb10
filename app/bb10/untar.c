/*
 * Megler on BlackBerry 10: the Android root out of the library's package, unpacked where an update brought another one (megler-lib.sh, android-root). It is 360 MB in 790 files, a
 * minute of a Leap's; of a newer Megler's most are the ones that are there. Such a file gets a second name in the new root's folder, and only the others are unpacked.
 *
 * Which ones they are, their sizes and times say: a file's time in that tar is made of what is in it (tools/bb10-root-tar.py), not of when it was made, and other bytes have another time.
 * A root unpacked of a tar of before 0.1.0.53 has times of those days, which none of these is: it is unpacked anew once.
 *
 * A second name is a write to the flash, though, 50 ms of a Leap's each, 37 s for the 725 files of a root (Megler's log, 2026-12-28). So where the root in use is whole, only what a newer one has otherwise is changed in
 * it, some ten to thirty files (player_root_update): 4 s. A new root's folder is for a phone that has none, or one that an update did not come to the end of.
 *
 * Tried on a PC by tools/test-untar.py.
 */
#include "untar.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#define BUFFER (256u << 10)

static int fail(const char *what, const char *of)
{
    printf("untar: %s: %s%s%s\n", of, what, errno ? ": " : "", errno ? strerror(errno) : "");
    return 1;
}

/* An octal number of a header's; -1 where it is none. */
static long long octal(const char *p, int n)
{
    long long v = 0;
    int i = 0, digits = 0;
    while (i < n && p[i] == ' ') i++;
    for (; i < n && p[i] >= '0' && p[i] <= '7'; i++, digits++) v = v * 8 + (p[i] - '0');
    return digits && (i == n || p[i] == ' ' || !p[i]) ? v : -1;
}

/* A header's sum: its bytes, those of the sum itself taken as spaces. */
static bool sum_right(const unsigned char *h)
{
    long long sum = 0;
    int i;
    for (i = 0; i < 512; i++) sum += i >= 148 && i < 156 ? ' ' : h[i];
    return octal((const char *)h + 148, 8) == sum;
}

static bool read_all(int fd, void *p, size_t n)
{
    size_t got = 0;
    while (got < n) {
        const ssize_t r = read(fd, (char *)p + got, n - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { if (!r) errno = 0; return false; }
        got += (size_t)r;
    }
    return true;
}

/* A name in the archive that stays in the folder: "./framework/arm/boot.oat". */
static bool name_right(const char *n)
{
    if (n[0] == '/' || !n[0]) return false;
    while (*n) {
        if (n[0] == '.' && n[1] == '.' && (n[2] == '/' || !n[2])) return false;
        n = strchr(n, '/');
        if (!n) break;
        n++;
    }
    return true;
}

typedef struct entry {
    long long size, when;
    int mode;
    bool folder;
} entry;

/* The archive's next file or folder: 1, its name in `name` ("./framework/arm/boot.oat") and what it is in `e`, its bytes the next of `fd`; 0: the end; -1: it is none that is taken, which is said. */
static int entry_next(int fd, const char *tar, char *name, size_t cap, entry *e)
{
    unsigned char h[512];
    name[0] = 0;
    for (;;) {
        errno = 0;
        if (!read_all(fd, h, 512)) { fail("cut short", tar); return -1; }
        if (!h[0]) return 0;                   /* the end: a block of zeros */
        if (!sum_right(h)) { errno = 0; fail("a header that is damaged", tar); return -1; }
        e->size = octal((const char *)h + 124, 12);
        e->when = octal((const char *)h + 136, 12);
        e->mode = (int)octal((const char *)h + 100, 8);
        if (e->size < 0 || e->when < 0 || e->mode < 0) { fail("a header that cannot be read", tar); return -1; }
        if (h[156] == 'L') {                   /* (GNU's: a name of more than 100 bytes before its header) */
            char pad[512];
            if (e->size < 2 || e->size >= (long long)cap || !read_all(fd, name, (size_t)e->size) || (e->size % 512 && !read_all(fd, pad, (size_t)(512 - e->size % 512)))) {
                fail("a name that cannot be read", tar);
                return -1;
            }
            name[e->size] = 0;
            continue;
        }
        if (!name[0]) snprintf(name, cap, "%.100s", (const char *)h);
        if (!name_right(name)) { fail("a name that leads out of the folder", name); return -1; }
        e->folder = h[156] == '5';
        if (!e->folder && h[156] != '0' && h[156]) { fail("neither a file nor a folder", name); return -1; }
        return 1;
    }
}

/* The next `size` bytes of the archive, and what pads them there, as the file `path`, of that time. */
static bool unpacked_to(int fd, const char *tar, const char *path, const entry *e, char *buf)
{
    const int out = open(path, O_WRONLY | O_CREAT | O_TRUNC, (mode_t)(e->mode & 0777));
    long long size = e->size, left = size + (512 - size % 512) % 512;
    struct utimbuf t;
    if (out < 0) { fail("cannot be written", path); return false; }
    while (left > 0) {
        const size_t some = left < (long long)BUFFER ? (size_t)left : BUFFER, own = (long long)some < size ? some : (size_t)size;
        size_t wrote = 0;
        errno = 0;
        if (!read_all(fd, buf, some)) { fail("cut short", tar); close(out); return false; }
        while (wrote < own) {
            const ssize_t n = write(out, buf + wrote, own - wrote);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { fail("cannot be written", path); close(out); return false; }
            wrote += (size_t)n;
        }
        left -= (long long)some;
        size -= (long long)own;
    }
    if (close(out) != 0) { fail("cannot be written", path); return false; }
    t.actime = t.modtime = (time_t)e->when;
    if (utime(path, &t) != 0) { fail("its time cannot be set", path); return false; }
    return true;
}

int player_untar(const char *tar, const char *to, const char *from)
{
    char name[1024], path[1400], had[1400];
    const int fd = open(tar, O_RDONLY);
    char *buf = (char *)malloc(BUFFER);
    long long unpacked = 0, kept = 0;
    int files = 0, same = 0, r = 1, k;
    const time_t began = time(NULL);
    entry e;
    errno = fd < 0 ? errno : 0;
    if (fd < 0 || !buf) { fail(fd < 0 ? "cannot be read" : "no memory", tar); goto over; }
    while ((k = entry_next(fd, tar, name, sizeof(name), &e)) != 0) {
        struct stat st;
        if (k < 0) goto over;
        snprintf(path, sizeof(path), "%s/%s", to, name);
        if (e.folder) {
            if (mkdir(path, (mode_t)(e.mode & 0777)) != 0 && (errno != EEXIST || stat(path, &st) != 0 || !S_ISDIR(st.st_mode))) { fail("no folder", path); goto over; }
            continue;
        }
        files++;
        if (from) {
            snprintf(had, sizeof(had), "%s/%s", from, name);
            if (stat(had, &st) == 0 && S_ISREG(st.st_mode) && (long long)st.st_size == e.size && (long long)st.st_mtime == e.when && link(had, path) == 0) {
                if (lseek(fd, (off_t)(e.size + (512 - e.size % 512) % 512), SEEK_CUR) < 0) { fail("cannot be read", tar); goto over; }
                same++;
                kept += e.size;
                continue;
            }
        }
        if (!unpacked_to(fd, tar, path, &e, buf)) goto over;
        unpacked += e.size;
    }
    printf("untar: %d files, %lld MB unpacked; %d of them, %lld MB, are the ones that were there; %ld s\n", files, unpacked >> 20, same, kept >> 20, (long)(time(NULL) - began));
    r = 0;
over:
    if (fd >= 0) close(fd);
    free(buf);
    return r;
}

/* ------------------------------------------------------------------------------------------------------------- the large ones */

typedef struct large {
    char *name;
    long long size;
    time_t time;
} large;

/* (What tools/bb10-root-split.py lets a large file's name be of: no word of a shell's.) */
#define NAMES "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-/"

static int links_fail(const char *what, const char *of)
{
    printf("links: %s: %s%s%s\n", of, what, errno ? ": " : "", errno ? strerror(errno) : "");
    return 1;
}

static bool copied(const char *from, const char *to, time_t when)
{
    struct utimbuf times;
    char *buffer = (char *)malloc(BUFFER);
    const int in = open(from, O_RDONLY), out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    ssize_t n = 0;
    bool ok = buffer && in >= 0 && out >= 0;
    while (ok && (n = read(in, buffer, BUFFER)) > 0) ok = write(out, buffer, (size_t)n) == n;
    ok = ok && n == 0;
    if (in >= 0) close(in);
    if (out >= 0 && close(out) != 0) ok = false;
    free(buffer);
    times.actime = times.modtime = when;
    return ok && utime(to, &times) == 0;
}

/* The list of them; NULL: it cannot be read (said). `n` how many. */
static large *large_list(const char *list, size_t *n)
{
    large *l = (large *)calloc(1, sizeof(*l));
    size_t cap = 0;
    char line[1200];
    bool right = l != NULL;
    FILE *f = fopen(list, "r");
    *n = 0;
    if (!f) links_fail("cannot be read", list);
    while (f && right && fgets(line, sizeof(line), f)) {
        long long when, size;
        int k = 0;
        line[strcspn(line, "\r\n")] = 0;
        errno = 0;
        if (sscanf(line, "%lld %lld %n", &when, &size, &k) < 2 || !k || !line[k] || line[k] == '/' || strstr(line + k, "..") || line[k + strspn(line + k, NAMES)]) {
            links_fail("a line that is none", list);
            right = false;
            break;
        }
        if (*n == cap) {
            large *q = (large *)realloc(l, (cap = cap * 2 + 64) * sizeof(*l));
            if (!q) { links_fail("no memory", list); right = false; break; }
            l = q;
        }
        l[*n].name = strdup(line + k);
        l[*n].size = size;
        l[*n].time = (time_t)when;
        ++*n;
    }
    if (f) fclose(f);
    if (f && right) return l;
    while (*n) free(l[--*n].name);
    free(l);
    return NULL;
}

/* The package's files of that list have the rights and the times they are to have, or root gives them; -1: one is not as the package had it, else how many had others. */
static int large_right(const char *folder, const large *l, size_t n, long long *all)
{
    size_t i, room = 512 + strlen(folder), at;
    char path[1200], *script;
    int set = 0;
    struct stat st;
    for (i = 0; i < n; i++) room += 2 * strlen(l[i].name) + 80;
    if (!(script = (char *)malloc(room))) return links_fail("no memory", folder), -1;
    at = (size_t)snprintf(script, room, "TZ=UTC0; export TZ; cd '%s' || exit 1\nR=\n", folder);
    for (i = 0; i < n; i++) {
        struct tm t;
        snprintf(path, sizeof(path), "%s/%s", folder, l[i].name);
        errno = 0;
        if (stat(path, &st) != 0 || (long long)st.st_size != l[i].size) {
            links_fail("is not as the package had it", path);
            free(script);
            return -1;
        }
        *all += l[i].size;
        if (st.st_mtime == l[i].time && (st.st_mode & S_IROTH)) continue;
        gmtime_r(&l[i].time, &t);
        /* (Both of a file by the same script, but the rights of all by one program: each that is started takes some hundredths of a second.) */
        if (st.st_mtime != l[i].time) at += (size_t)snprintf(script + at, room - at, "touch -t %04d%02d%02d%02d%02d.%02d %s\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, l[i].name);
        if (!(st.st_mode & S_IROTH)) at += (size_t)snprintf(script + at, room - at, "R=\"$R %s\"\n", l[i].name);
        set++;
    }
    snprintf(script + at, room - at, "[ -z \"$R\" ] || chmod 664 $R\n");
    if (set) player_root(script);
    free(script);
    return set;
}

/* The package's large file by the name `to`, a second one, or a copy where it gets none; -1: neither, 0: a second name, 1: a copy. */
static int large_to(const char *folder, const large *l, const char *to)
{
    char path[1200];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", folder, l->name);
    errno = 0;
    if (stat(path, &st) == 0 && st.st_mtime == l->time && (st.st_mode & S_IROTH) && link(path, to) == 0) return 0;
    unlink(to);
    return copied(path, to, l->time) ? 1 : (links_fail("cannot be put there", to), -1);
}

static void folders_of(char *path, size_t root)
{
    char *s;
    for (s = path + root + 1; (s = strchr(s, '/')) != NULL; s++) {
        *s = 0;
        mkdir(path, 0755);
        *s = '/';
    }
}

int player_links(const char *folder, const char *list, const char *to)
{
    const time_t began = time(NULL);
    size_t n = 0, i;
    long long all = 0;
    int copies = 0, set, r = 1;
    char new[1200];
    large *l = large_list(list, &n);
    if (!l) return 1;
    if ((set = large_right(folder, l, n, &all)) < 0) goto over;
    for (i = 0; i < n; i++) {
        int how;
        snprintf(new, sizeof(new), "%s/%s", to, l[i].name);
        folders_of(new, strlen(to));
        if ((how = large_to(folder, &l[i], new)) < 0) goto over;
        copies += how;
    }
    printf("links: %u large files, %lld MB, by second names; %d of them copied, %d had other rights or times; %ld s\n", (unsigned)n, all >> 20, copies, set, (long)(time(NULL) - began));
    r = 0;
over:
    while (n) free(l[--n].name);
    free(l);
    return r;
}

/* ------------------------------------------------------------------------------------------------------ the root in use brought up to date */

typedef struct item {
    char *name;                 /* "framework/arm/boot.oat" */
    entry e;
    off_t at;                   /* where its bytes are in the archive */
    const large *large;         /* or the package's file that it is */
    char *new;                  /* it is another in the root: what it is to be, beside its place */
} item;

static int by_name(const void *a, const void *b) { return strcmp(((const item *)a)->name, ((const item *)b)->name); }

/* The files of the root that a newer one has not: away, and the folders that this leaves empty. Megler's own marks there have names that begin with a dot. */
static int others_away(const char *root, const char *rel, const item *l, size_t n)
{
    char path[1400], name[1200];
    struct dirent *d;
    int gone = 0;
    DIR *o;
    snprintf(path, sizeof(path), "%s%s%s", root, *rel ? "/" : "", rel);
    if (!(o = opendir(path))) return 0;
    while ((d = readdir(o)) != NULL) {
        struct stat st;
        item k;
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) continue;
        snprintf(name, sizeof(name), "%s%s%s", rel, *rel ? "/" : "", d->d_name);
        snprintf(path, sizeof(path), "%s/%s", root, name);
        if (lstat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            const int of_it = others_away(root, name, l, n);
            if (of_it) rmdir(path);             /* (which it is not, where anything is left in it) */
            gone += of_it;
            continue;
        }
        k.name = name;
        if ((!*rel && d->d_name[0] == '.') || bsearch(&k, l, n, sizeof(*l), by_name)) continue;
        if (unlink(path) == 0) gone++;
    }
    closedir(o);
    return gone;
}

static bool item_more(item **l, size_t *n, size_t *cap)
{
    if (*n == *cap) {
        item *q = (item *)realloc(*l, (*cap = *cap * 2 + 256) * sizeof(**l));
        if (!q) return false;
        *l = q;
    }
    memset(&(*l)[*n], 0, sizeof(**l));
    return true;
}

int player_root_update(const char *tar, const char *folder, const char *list, const char *root)
{
    const time_t began = time(NULL);
    const int fd = open(tar, O_RDONLY);
    char *buf = (char *)malloc(BUFFER), name[1024], path[1400], from[1400], beside[1500];
    large *big = NULL;
    item *l = NULL;
    size_t n = 0, cap = 0, nbig = 0, i, changes = 0, again = 0;
    long long all = 0, bytes = 0;
    int r = 1, k, gone;
    entry e;
    struct stat st, of;
    errno = fd < 0 ? errno : 0;
    if (fd < 0 || !buf) { fail(fd < 0 ? "cannot be read" : "no memory", tar); goto over; }
    if (!(big = large_list(list, &nbig)) || large_right(folder, big, nbig, &all) < 0) goto over;
    /* What the newer root is: the archive's files, and the package's. */
    while ((k = entry_next(fd, tar, name, sizeof(name), &e)) != 0) {
        const char *rel = name;
        if (k < 0) goto over;
        while (rel[0] == '.' && rel[1] == '/') rel += 2;
        if (e.folder) {
            snprintf(path, sizeof(path), "%s/%s", root, rel);
            if (rel[0] && strcmp(rel, ".")) mkdir(path, (mode_t)(e.mode & 0777));
            continue;
        }
        if (!item_more(&l, &n, &cap) || !(l[n].name = strdup(rel))) { errno = 0; fail("no memory", tar); goto over; }
        l[n].e = e;
        l[n].at = lseek(fd, 0, SEEK_CUR);
        if (lseek(fd, (off_t)(e.size + (512 - e.size % 512) % 512), SEEK_CUR) < 0) { n++; fail("cannot be read", tar); goto over; }
        n++;
    }
    for (i = 0; i < nbig; i++) {
        if (!item_more(&l, &n, &cap) || !(l[n].name = strdup(big[i].name))) { errno = 0; fail("no memory", list); goto over; }
        l[n].e.size = big[i].size;
        l[n].e.when = (long long)big[i].time;
        l[n].large = &big[i];
        n++;
    }
    qsort(l, n, sizeof(*l), by_name);
    /* Which of them the root has otherwise: by size and time. One of the package's that is a file of its own there, as after BB10's installer, whose files are new ones, gets the package's again: it would be on the phone twice. */
    for (i = 0; i < n; i++) {
        bool same;
        if (i && !strcmp(l[i].name, l[i - 1].name)) { errno = 0; fail("a file that is there twice", l[i].name); goto over; }
        snprintf(path, sizeof(path), "%s/%s", root, l[i].name);
        same = lstat(path, &st) == 0 && S_ISREG(st.st_mode) && (long long)st.st_size == l[i].e.size && (long long)st.st_mtime == l[i].e.when;
        if (same && l[i].large) {
            snprintf(from, sizeof(from), "%s/%s", folder, l[i].name);
            if (stat(from, &of) == 0 && (of.st_ino != st.st_ino || of.st_dev != st.st_dev)) again++;
            else continue;
        } else if (same) {
            continue;
        } else {
            changes++;
        }
        snprintf(from, sizeof(from), "%s", path);
        *(strrchr(from, '/') + 1) = 0;
        snprintf(beside, sizeof(beside), "%s.%ld-%u.new", from, (long)getpid(), (unsigned)i);
        if (!(l[i].new = strdup(beside))) { errno = 0; fail("no memory", list); goto over; }
        if (same) l[i].e.mode = -1;            /* (only by a second name: a copy is what is there) */
    }
    if (changes + again > n / 2) {
        printf("root: %u of %u files are others: a new one is made\n", (unsigned)(changes + again), (unsigned)n);
        goto over;
    }
    /* Each beside its place; then, in one go, the mark that the root is whole away, and all of them there. */
    for (i = 0; i < n; i++) {
        if (!l[i].new) continue;
        snprintf(path, sizeof(path), "%s", l[i].new);
        folders_of(path, strlen(root));
        if (l[i].e.mode < 0) {
            snprintf(from, sizeof(from), "%s/%s", folder, l[i].name);
            if (link(from, l[i].new) != 0) {
                free(l[i].new);
                l[i].new = NULL;
            }
            continue;
        }
        if (l[i].large ? large_to(folder, l[i].large, l[i].new) < 0 : lseek(fd, l[i].at, SEEK_SET) < 0 || !unpacked_to(fd, tar, l[i].new, &l[i].e, buf)) goto over;
        bytes += l[i].e.size;
    }
    snprintf(path, sizeof(path), "%s/.megler-stamp", root);
    unlink(path);
    for (i = 0; i < n; i++) {
        if (!l[i].new) continue;
        snprintf(path, sizeof(path), "%s/%s", root, l[i].name);
        errno = 0;
        if (rename(l[i].new, path) != 0) { fail("cannot be put there", path); goto over; }
        free(l[i].new);
        l[i].new = NULL;
    }
    gone = others_away(root, "", l, n);
    printf("root: %u files, %u of them others, %lld MB, and %u the package's again; %d gone; %ld s\n", (unsigned)n, (unsigned)changes, bytes >> 20, (unsigned)again, gone, (long)(time(NULL) - began));
    r = 0;
over:
    if (fd >= 0) close(fd);
    for (i = 0; i < n; i++) {
        if (l[i].new) unlink(l[i].new);
        free(l[i].new);
        free(l[i].name);
    }
    free(l);
    while (nbig) free(big[--nbig].name);
    free(big);
    free(buf);
    return r;
}
