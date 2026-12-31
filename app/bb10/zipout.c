/*
 * Megler on BlackBerry 10: a ZIP written file by file. An app's own package is one (tool.c, tool_bar), and so is what Settings' "Save all logs" makes for a report: GitHub takes a .zip with an issue and no .tar.
 */
#include "zipout.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "zlib.h"

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* One file, deflated (as the packager does: method 8), its sizes known before its header. */
void zip_add(zip_out *z, const char *name, const uint8_t *data, size_t size)
{
    zip_entry *e;
    uint8_t h[30];
    uLongf cap = compressBound((uLong)size) + 64;
    uint8_t *packed = (uint8_t *)malloc(cap);
    z_stream st;
    size_t nl = strlen(name);
    if (!z->failed && z->n >= z->cap) {
        zip_entry *more = (zip_entry *)realloc(z->e, (size_t)(z->cap + 64) * sizeof(*more));
        if (more) { z->e = more; z->cap += 64; }
    }
    if (z->failed || z->n >= z->cap || !packed) { z->failed = true; free(packed); return; }
    memset(&st, 0, sizeof(st));
    /* (The player, 8 MB, quickly: at 9 it took the Leap 5 s for each app, for a package that is there for a moment.) */
    if (deflateInit2(&st, size > 1u << 20 ? 1 : 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) { z->failed = true; free(packed); return; }
    st.next_in = (Bytef *)data;
    st.avail_in = (uInt)size;
    st.next_out = packed;
    st.avail_out = (uInt)cap;
    if (deflate(&st, Z_FINISH) != Z_STREAM_END) { deflateEnd(&st); z->failed = true; free(packed); return; }
    e = &z->e[z->n++];
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->crc = (uint32_t)crc32(0, data, (uInt)size);
    e->csize = (uint32_t)st.total_out;
    e->size = (uint32_t)size;
    e->method = 8;
    e->offset = (uint32_t)ftell(z->f);
    deflateEnd(&st);
    memset(h, 0, sizeof(h));
    put32(h, 0x04034b50);
    put16(h + 4, 20);
    put16(h + 8, e->method);
    put16(h + 10, 0);
    put16(h + 12, 0x21);
    put32(h + 14, e->crc);
    put32(h + 18, e->csize);
    put32(h + 22, e->size);
    put16(h + 26, (unsigned)nl);
    if (fwrite(h, 1, 30, z->f) != 30 || fwrite(name, 1, nl, z->f) != nl || fwrite(packed, 1, e->csize, z->f) != e->csize) z->failed = true;
    free(packed);
}

bool zip_finish(zip_out *z)
{
    uint32_t start = (uint32_t)ftell(z->f), size = 0;
    uint8_t h[46], end[22];
    int i;
    for (i = 0; i < z->n; i++) {
        zip_entry *e = &z->e[i];
        size_t nl = strlen(e->name);
        memset(h, 0, sizeof(h));
        put32(h, 0x02014b50);
        put16(h + 4, 20);
        put16(h + 6, 20);
        put16(h + 10, e->method);
        put16(h + 14, 0x21);
        put32(h + 16, e->crc);
        put32(h + 20, e->csize);
        put32(h + 24, e->size);
        put16(h + 28, (unsigned)nl);
        put32(h + 42, e->offset);
        if (fwrite(h, 1, 46, z->f) != 46 || fwrite(e->name, 1, nl, z->f) != nl) z->failed = true;
        size += 46 + (uint32_t)nl;
    }
    memset(end, 0, sizeof(end));
    put32(end, 0x06054b50);
    put16(end + 8, (unsigned)z->n);
    put16(end + 10, (unsigned)z->n);
    put32(end + 12, size);
    put32(end + 16, start);
    if (fwrite(end, 1, 22, z->f) != 22) z->failed = true;
    free(z->e);
    z->e = NULL;
    z->n = z->cap = 0;
    return !z->failed;
}

#ifndef PACK_MOST
#define PACK_MOST (64u << 20)   /* of a longer file its end alone: the newest of a log */
#endif

static void pack_file(zip_out *z, const char *path, const char *name)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data = NULL;
    long size = -1;
    size_t n = 0;
    if (f && fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0) {
        const size_t take = (size_t)size > PACK_MOST ? PACK_MOST : (size_t)size;
        data = (uint8_t *)malloc(take + 1);
        /* (A log is written on meanwhile, or begun anew: what is there now is taken, no more than it had.) */
        if (data && fseek(f, size - (long)take, SEEK_SET) == 0) n = fread(data, 1, take, f);
    }
    if (f) fclose(f);
    if (!data) fprintf(stderr, "pack: %s: not read (errno %d)\n", name, errno);
    else zip_add(z, name, data, n);
    free(data);
}

static void pack_one(zip_out *z, const char *folder, const char *name, int depth)
{
    char path[1024], next[256];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    if (lstat(path, &st) != 0) {
        fprintf(stderr, "pack: no %s (errno %d)\n", path, errno);
    } else if (S_ISREG(st.st_mode)) {
        pack_file(z, path, name);
    } else if (S_ISDIR(st.st_mode) && depth < 8) {
        DIR *const d = opendir(path);
        struct dirent *e;
        while (d && (e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (snprintf(next, sizeof(next), "%s/%s", name, e->d_name) < (int)sizeof(next)) pack_one(z, folder, next, depth + 1);
        }
        if (d) closedir(d);
    }
}

int player_pack(const char *out, const char *folder, char *const *names, int count)
{
    zip_out z;
    int i, files;
    bool ok;
    memset(&z, 0, sizeof(z));
    if (!(z.f = fopen(out, "wb"))) { fprintf(stderr, "pack: cannot write %s (errno %d)\n", out, errno); return 1; }
    for (i = 0; i < count; i++) pack_one(&z, folder, names[i], 0);
    files = z.n;
    ok = zip_finish(&z);
    ok = fclose(z.f) == 0 && ok;
    if (!ok) {
        fprintf(stderr, "pack: %s was not written whole\n", out);
        unlink(out);
        return 1;
    }
    printf("pack: %d files into %s\n", files, out);
    return 0;
}
