/*
 * Megler on BlackBerry 10: a newer Megler's package downloaded in part, as Megler for Windows 10 Mobile does it (megler-w10m app/Megler/shell/OwnDelta.h). Of the 450 MB
 * of a BAR most is what the one before had: Google Play and Android's Settings, the WebView, ART's libraries. From 0.1.0.52 to 0.1.0.53 it is 22 MB that differ.
 *
 *   1. The new package's end is read, a part of the file on GitHub (HTTP's Range): its directory, and the map that says of what blocks each of its files is (blocks.h).
 *   2. The map of the Megler installed here lies in its own package, and beside it the files that it is of, unpacked by BlackBerry 10's installer: a block of the new package
 *      that is one of theirs is read there and packed again, which gives the same bytes. No package of before is kept for that (it is 450 MB, on a phone of 16 GB), where
 *      Windows's keeps one.
 *   3. The other blocks are downloaded, in as few requests as are worth it, into a file beside the new package.
 *   4. The new package is written front to back, of those and these, its SHA-256 made as it is written: it has to be GitHub's.
 *
 * Where any of that cannot be -- the package installed here has no map, or the new one; the server gives no parts; most of it is new; the sum is another -- the whole package
 * is downloaded as before. Not where the network is what failed: it would fail again.
 *
 * And before all that, in place (put_files): BlackBerry 10's installer takes four minutes of a Leap for a package of 450 MB, most of whose files are the ones that are there, and another two went to
 * the making of it. So the files that changed are made alone, of the installed ones' blocks and of what is downloaded, and root puts them where the installer had put theirs (tool.c, tool_put). Not where the
 * package asks BlackBerry 10 for something else than the one before -- a permission, a target of its own, another icon --, which is the installer's to take down.
 *
 * Tried on a PC by tools/test-update.py.
 */
#include "update.h"
#include "blocks.h"
#include "fetch.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#include <zlib.h>
#ifdef __QNXNTO__
#include <sys/syspage.h>
#endif

void player_log(const char *fmt, ...);

#define TAIL (320 << 10)           /* so much of the new package's end is read first: its directory, and its map before it (tools/bar-blocks.c puts it last) */
#define GAP (64 << 10)             /* what lies between two parts to download, if it is less, is downloaded with them */
#define MOST_NEW 70                /* percent of the package: with more than that to download, it is downloaded whole */
#define SLOTS 32                   /* blocks read and packed ahead of the one that is written */
#define WINDOW (1 << 20)           /* so much of an installed file is read at once */

enum { MADE, HAVE, COMES, STAYS }; /* bytes made here (`from`: where in upd.made), a block of the Megler installed here (`from`: its number in the new map), bytes to download; and,
                                      in place, a block of a file that is as it was */
typedef struct piece {
    int kind;
    uint32_t at, length, from;
} piece;

typedef struct place {             /* where a block lies in the files installed here */
    uint64_t hash;
    uint32_t size, file, at;
} place;

typedef struct slot {
    uint8_t *in, *out;
    size_t packed;
    bool ready;
} slot;

typedef struct upd {
    fetch_parts *net;
    long long size;
    const char *installed;
    blk_map have, want;
    place *places;                 /* by their hashes: a table of `mask` + 1, open */
    uint32_t mask;
    blk_entry *entries;
    int nentries;
    piece *p;
    uint32_t pieces, cap;
    uint8_t *made;
    size_t made_n, made_cap;
    long long came, to_come;       /* the download, its reading of the directory with it */
    unsigned long long said_at;
    char why[400];
    bool network;                  /* it was the network that failed */
    bool in_place;                 /* the files that changed are made, not the package */
    uint8_t *same;                 /* by the new map's files: whether the one installed is the same */
    /* the blocks that are packed again, by several threads */
    pthread_mutex_t lock;
    pthread_cond_t more, come, done;         /* a slot is free; a block is read; one is packed */
    uint32_t *again, nagain, read, taken, written; /* pieces of the kind HAVE, in their order; so many of them read, begun to be packed, and written */
    slot slots[SLOTS];
    bool stop, broken;
} upd;

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

static unsigned long long ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + (unsigned long long)(ts.tv_nsec / 1000000);
}

static bool no(upd *u, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (!u->why[0]) vsnprintf(u->why, sizeof(u->why), fmt, ap);
    va_end(ap);
    return false;
}

static uint8_t *file_whole(const char *path, size_t *n)
{
    struct stat st;
    uint8_t *p = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fstat(fileno(f), &st) == 0 && st.st_size > 0 && st.st_size < (16 << 20) && (p = (uint8_t *)malloc((size_t)st.st_size)) &&
        fread(p, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
        free(p);
        p = NULL;
    }
    if (p) *n = (size_t)st.st_size;
    fclose(f);
    return p;
}

/* ------------------------------------------------------------------------------------------------- a part, into memory */

typedef struct into {
    upd *u;
    uint8_t *p;                    /* or */
    FILE *f;
    size_t n;
} into;

static void say(upd *u, bool now)
{
    const unsigned long long t = ms();
    if (!u->to_come || (!now && t - u->said_at < 500)) return;
    u->said_at = t;
    printf("part: %lld %lld %lld\n", u->came, u->to_come, u->size);
}

static bool take(void *user, const void *p, size_t n)
{
    into *i = (into *)user;
    if (i->p) memcpy(i->p + i->n, p, n);
    else if (fwrite(p, 1, n, i->f) != n) return false;
    i->n += n;
    i->u->came += (long long)n;
    say(i->u, false);
    return true;
}

static bool part(upd *u, long long from, long long last, uint8_t *p, FILE *f)
{
    into i = { u, p, f, 0 };
    char why[300] = "";
    const int r = fetch_part(u->net, from, last, take, &i, why, sizeof(why));
    if (r == 1) u->network = true;
    return r == 0 ? true : no(u, "%s", why);
}

/* ------------------------------------------------------------------------------------------------------- what is to be done */

static bool piece_add(upd *u, int kind, uint32_t at, uint32_t length, uint32_t from)
{
    piece *q;
    if (!length) return true;
    if (u->pieces == u->cap) {
        const uint32_t cap = u->cap * 2 + 1024;
        if (!(q = (piece *)realloc(u->p, cap * sizeof(piece)))) return no(u, "no memory");
        u->p = q;
        u->cap = cap;
    }
    q = &u->p[u->pieces++];
    q->kind = kind;
    q->at = at;
    q->length = length;
    q->from = from;
    return true;
}

static bool made_add(upd *u, uint32_t at, const void *p, size_t n)
{
    if (u->made_n + n > u->made_cap) {
        const size_t cap = (u->made_n + n) * 2;
        uint8_t *q = (uint8_t *)realloc(u->made, cap);
        if (!q) return no(u, "no memory");
        u->made = q;
        u->made_cap = cap;
    }
    memcpy(u->made + u->made_n, p, n);
    u->made_n += n;
    return piece_add(u, MADE, at, (uint32_t)n, (uint32_t)(u->made_n - n));
}

/* The blocks of the files installed here, to be found by their hashes. */
static bool places_make(upd *u)
{
    uint32_t i, k, m = 1024;
    while (m < u->have.blocks * 2) m *= 2;
    if (!(u->places = (place *)calloc(m, sizeof(place)))) return no(u, "no memory");
    u->mask = m - 1;
    for (i = 0; i < u->have.files; i++) {
        const blk_file *f = &u->have.f[i];
        struct stat st;
        char path[1100];
        uint32_t at = 0;
        snprintf(path, sizeof(path), "%s/%s", u->installed, f->name);
        /* (A file that is not there, or of another size: nothing of it is taken.) */
        if (f->size > 0xffffffffu || stat(path, &st) != 0 || (uint64_t)st.st_size != f->size) {
            player_log("update: %s is not what this Megler's package says", f->name);
            continue;
        }
        for (k = 0; k < f->blocks; k++) {
            const blk *b = &u->have.b[f->first + k];
            uint32_t q = (uint32_t)b->hash & u->mask;
            while (u->places[q].size && !(u->places[q].hash == b->hash && u->places[q].size == b->size)) q = (q + 1) & u->mask;
            if (!u->places[q].size) {
                u->places[q].hash = b->hash;
                u->places[q].size = b->size;
                u->places[q].file = i;
                u->places[q].at = at;
            }
            at += b->size;
        }
    }
    return true;
}

static const place *place_of(const upd *u, const blk *b)
{
    uint32_t q = (uint32_t)b->hash & u->mask;
    while (u->places[q].size) {
        if (u->places[q].hash == b->hash && u->places[q].size == b->size) return &u->places[q];
        q = (q + 1) & u->mask;
    }
    return NULL;
}

/* The new package's directory out of its end, `tail`, whose first byte is the package's at `base`; and its map, which `tail` has or is downloaded. */
static bool directory(upd *u, const uint8_t *tail, uint32_t base, uint32_t *start)
{
    const uint32_t n = (uint32_t)(u->size - base);
    const uint8_t *end = tail + n - 22;
    const blk_entry *map = NULL;
    uint32_t at, i, nl;
    uint8_t *own = NULL, *bytes = NULL;
    const uint8_t *data;
    z_stream z;
    bool ok = false;
    if (n < 22 || get32(end) != 0x06054b50 || get32(end + 12) + (uint64_t)get32(end + 16) + 22 != (uint64_t)u->size) return no(u, "the new package's end is not one of Megler's");
    *start = get32(end + 16);
    if (*start < base) return no(u, "the new package's directory is longer than Megler's are");
    u->nentries = (int)get16(end + 10);
    if (!(u->entries = (blk_entry *)calloc((size_t)u->nentries + 1, sizeof(blk_entry)))) return no(u, "no memory");
    for (i = 0, at = *start - base; i < (uint32_t)u->nentries; i++) {
        const uint8_t *q = tail + at;
        blk_entry *e = &u->entries[i];
        if (at + 46 > n - 22 || get32(q) != 0x02014b50 || (nl = get16(q + 28)) > 255 || at + 46 + nl > n - 22) return no(u, "the new package's directory cannot be read");
        /* (As tools/bar-blocks.c writes an entry, and no other: its local header is made of what is said here.) */
        if (get16(q + 6) != 20 || get16(q + 8) || get16(q + 10) != 8 || get16(q + 30) || get16(q + 32)) return no(u, "the new package is not packed by blocks");
        memcpy(e->name, q + 46, nl);
        e->when = get32(q + 12);
        e->crc = get32(q + 16);
        e->packed = get32(q + 20);
        e->size = get32(q + 24);
        e->offset = get32(q + 42);
        if (!strcmp(e->name, "native/" BLK_MAP)) map = e;
        at += 46 + nl;
    }
    if (at != n - 22) return no(u, "the new package's directory cannot be read");
    if (!map || map->size > (16 << 20) || map->packed > (16 << 20)) return no(u, "the new package has no " BLK_MAP);
    at = map->offset + (uint32_t)BLK_HEADER(map->name);
    if (at < map->offset || at + (uint64_t)map->packed > *start) return no(u, "the new package's directory cannot be read");
    if (at >= base) data = tail + (at - base);
    else {
        if (!(own = (uint8_t *)malloc(map->packed + 1))) return no(u, "no memory");
        if (!part(u, at, at + (long long)map->packed - 1, own, NULL)) { free(own); return false; }
        data = own;
    }
    memset(&z, 0, sizeof(z));
    if ((bytes = (uint8_t *)malloc(map->size + 1)) && inflateInit2(&z, -15) == Z_OK) {
        z.next_in = (Bytef *)data;
        z.avail_in = map->packed;
        z.next_out = bytes;
        z.avail_out = map->size;
        ok = inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == map->size && blk_map_read(&u->want, bytes, map->size);
        inflateEnd(&z);
    }
    free(bytes);
    free(own);
    return ok ? true : no(u, "the new package's " BLK_MAP " is not one of this Megler's kind");
}

/* An entry's file in the new map; NULL: it is in none (the map itself, and what is not in native/). */
static const blk_file *file_of(const blk_map *m, const char *entry)
{
    uint32_t i;
    if (strncmp(entry, "native/", 7)) return NULL;
    for (i = 0; i < m->files; i++) if (!strcmp(m->f[i].name, entry + 7)) return &m->f[i];
    return NULL;
}

/* Which of the new package's files the installed one has as they are. */
static bool sames_make(upd *u)
{
    uint32_t i, k;
    if (!(u->same = (uint8_t *)calloc(u->want.files + 1, 1))) return no(u, "no memory");
    for (i = 0; i < u->want.files; i++) {
        const blk_file *f = &u->want.f[i], *h = NULL;
        struct stat st;
        char path[1100];
        for (k = 0; k < u->have.files && !h; k++) if (!strcmp(u->have.f[k].name, f->name)) h = &u->have.f[k];
        snprintf(path, sizeof(path), "%s/%s", u->installed, f->name);
        if (!h || h->size != f->size || h->blocks != f->blocks || stat(path, &st) != 0 || (uint64_t)st.st_size != f->size) continue;
        for (k = 0; k < f->blocks && u->have.b[h->first + k].hash == u->want.b[f->first + k].hash && u->have.b[h->first + k].size == u->want.b[f->first + k].size; k++) { }
        u->same[i] = k == f->blocks;
    }
    return true;
}

static int by_offset(const void *a, const void *b)
{
    const blk_entry *x = (const blk_entry *)a, *y = (const blk_entry *)b;
    return x->offset < y->offset ? -1 : x->offset > y->offset;
}

/* The new package piece by piece: the header of each file, its blocks -- what is here, and what is not --, its end, and the directory. */
static bool plan(upd *u, const uint8_t *tail, uint32_t base, uint32_t start)
{
    uint32_t at = 0, i, k;
    int e;
    long long to_come = 0;
    qsort(u->entries, (size_t)u->nentries, sizeof(blk_entry), by_offset);
    for (e = 0; e < u->nentries; e++) {
        const blk_entry *q = &u->entries[e];
        const blk_file *f = file_of(&u->want, q->name);
        uint8_t h[30 + 256];
        uint32_t packed = 0;
        if (q->offset != at || at + BLK_HEADER(q->name) + (uint64_t)q->packed > start) return no(u, "the new package is not laid out as Megler's are");
        blk_header(q, h);
        if (!made_add(u, at, h, BLK_HEADER(q->name))) return false;
        at += (uint32_t)BLK_HEADER(q->name);
        if (!f) {
            if (!piece_add(u, COMES, at, q->packed, 0)) return false;
            at += q->packed;
            continue;
        }
        for (k = 0; k < f->blocks; k++) {
            const blk *b = &u->want.b[f->first + k];
            if (!piece_add(u, u->in_place && u->same[f - u->want.f] ? STAYS : place_of(u, b) ? HAVE : COMES, at + packed, b->packed, f->first + k)) return false;
            packed += b->packed;
        }
        if (packed + BLK_END_SIZE != q->packed || f->size != q->size) return no(u, "the new package's " BLK_MAP " is of another one");
        if (!made_add(u, at + packed, BLK_END, BLK_END_SIZE)) return false;
        at += q->packed;
    }
    if (at != start) return no(u, "the new package is not laid out as Megler's are");
    if (!made_add(u, start, tail + (start - base), (size_t)(u->size - start))) return false;
    /* What has less than GAP between it is one part: what lies between is downloaded with it. */
    for (i = 0; i < u->pieces;) {
        if (u->p[i].kind != COMES) { i++; continue; }
        for (k = i + 1; k < u->pieces && u->p[k].at - (u->p[i].at + u->p[i].length) <= GAP; k++) {
            if (u->p[k].kind == COMES) { uint32_t j; for (j = i + 1; j < k; j++) u->p[j].kind = COMES; break; }
        }
        i = k < u->pieces && u->p[k].kind == COMES ? k : i + 1;
    }
    for (i = 0; i < u->pieces; i++) {
        if (u->p[i].kind == COMES) to_come += u->p[i].length;
        if (u->p[i].kind == HAVE) u->nagain++;
    }
    if (to_come > u->size / 100 * MOST_NEW) return no(u, "%lld of its %lld MB are new", to_come >> 20, u->size >> 20);
    if (!(u->again = (uint32_t *)malloc((u->nagain + 1) * sizeof(uint32_t)))) return no(u, "no memory");
    for (i = 0, k = 0; i < u->pieces; i++) if (u->p[i].kind == HAVE) u->again[k++] = i;
    u->to_come = u->came + to_come;
    fetch_parts_left(u->net, to_come);
    return true;
}

/* All that comes, one part behind the other, into a file. */
static bool download(upd *u, FILE *f)
{
    uint32_t i, k;
    say(u, true);
    for (i = 0; i < u->pieces; i = k) {
        long long last;
        k = i + 1;
        if (u->p[i].kind != COMES) continue;
        last = (long long)u->p[i].at + u->p[i].length;
        for (; k < u->pieces && u->p[k].kind == COMES; k++) last = (long long)u->p[k].at + u->p[k].length;
        if (!part(u, u->p[i].at, last - 1, NULL, f)) return false;
    }
    say(u, true);
    if (fflush(f) != 0 || fseek(f, 0, SEEK_SET) != 0) { u->network = true; return no(u, "the phone has no room for it"); }
    return true;
}

/* --------------------------------------------------------------------------------------------------------- put together */

/*
 * The blocks of the Megler installed here, read ahead of who packs them again. They lie in its files as they do in the new ones, for the most part, so a megabyte is read at a time: read by
 * the packers themselves, a block at a time, between what is written to the same flash, they had half of both of the Leap's processors wait (142 s for 53's package made 54's).
 */
static void *reader(void *arg)
{
    upd *u = (upd *)arg;
    uint8_t *window = (uint8_t *)malloc(WINDOW);
    uint64_t from = 0;
    size_t has = 0;
    int fd = -1;
    uint32_t file = 0;
    pthread_mutex_lock(&u->lock);
    while (!u->stop && u->read != u->nagain) {
        const uint32_t n = u->read;
        const blk *b = &u->want.b[u->p[u->again[n]].from];
        const place *w = place_of(u, b);
        slot *s = &u->slots[n % SLOTS];
        bool ok;
        if (n - u->written >= SLOTS) { pthread_cond_wait(&u->more, &u->lock); continue; }
        pthread_mutex_unlock(&u->lock);
        if (fd < 0 || file != w->file) {
            char path[1100];
            if (fd >= 0) close(fd);
            snprintf(path, sizeof(path), "%s/%s", u->installed, u->have.f[w->file].name);
            fd = open(path, O_RDONLY);
            file = w->file;
            has = 0;
        }
        if (window && b->size <= WINDOW && (w->at < from || w->at + (uint64_t)b->size > from + has)) {
            const ssize_t got = fd >= 0 ? pread(fd, window, WINDOW, (off_t)w->at) : -1;
            from = w->at;
            has = got > 0 ? (size_t)got : 0;
        }
        ok = has && w->at >= from && w->at + (uint64_t)b->size <= from + has;
        if (ok) memcpy(s->in, window + (w->at - from), b->size);
        pthread_mutex_lock(&u->lock);
        if (!ok) u->broken = u->stop = true;
        u->read = n + 1;
        pthread_cond_broadcast(&u->come);
    }
    pthread_cond_broadcast(&u->come);
    pthread_cond_broadcast(&u->done);
    pthread_mutex_unlock(&u->lock);
    if (fd >= 0) close(fd);
    free(window);
    return NULL;
}

/* And packed again, ahead of who writes them. */
static void *packer(void *arg)
{
    upd *u = (upd *)arg;
    blk_packer *k = NULL;
    pthread_mutex_lock(&u->lock);
    while (!u->stop && u->taken != u->nagain) {
        uint32_t n;
        const blk *b;
        slot *s;
        size_t packed;
        if (u->taken == u->read) { pthread_cond_wait(&u->come, &u->lock); continue; }
        n = u->taken++;
        pthread_mutex_unlock(&u->lock);
        s = &u->slots[n % SLOTS];
        b = &u->want.b[u->p[u->again[n]].from];
        packed = blk_pack(&k, b->how, s->in, b->size, s->out);
        pthread_mutex_lock(&u->lock);
        if (packed != b->packed) u->broken = u->stop = true;
        s->packed = packed;
        s->ready = true;
        pthread_cond_broadcast(&u->done);
    }
    pthread_cond_broadcast(&u->done);
    pthread_mutex_unlock(&u->lock);
    blk_packer_free(k);
    return NULL;
}

static int processors(void)
{
#ifdef __QNXNTO__
    const int n = _syspage_ptr->num_cpu;
#else
    const int n = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
    return n < 2 ? 2 : n > 4 ? 4 : n;
}

static bool put_together(upd *u, FILE *came, const char *out, const char *sum)
{
    pthread_t t[5];
    uint8_t *buf = (uint8_t *)malloc(64 << 10);
    fetch_sum *h = fetch_sum_new();
    FILE *f = fopen(out, "wb");
    uint32_t i, n = 0;
    int k, threads = 0, percent = -1;
    long long at = 0;
    bool ok = false;
    char is[65];
    pthread_mutex_init(&u->lock, NULL);
    pthread_cond_init(&u->more, NULL);
    pthread_cond_init(&u->come, NULL);
    pthread_cond_init(&u->done, NULL);
    if (!buf || !h) { no(u, "no memory"); goto over; }
    if (!f) { no(u, "%s cannot be written", out); goto over; }
    setvbuf(f, NULL, _IOFBF, WINDOW);
    for (k = 0; k < SLOTS; k++) {
        u->slots[k].in = (uint8_t *)malloc(BLK_MOST);
        u->slots[k].out = (uint8_t *)malloc(blk_room(BLK_MOST));
        if (!u->slots[k].in || !u->slots[k].out) { no(u, "no memory"); goto over; }
    }
    if (pthread_create(&t[threads], NULL, reader, u) == 0) threads++;
    for (k = processors(); k > 0 && threads; k--) if (pthread_create(&t[threads], NULL, packer, u) == 0) threads++;
    if (threads < 2) { no(u, "no thread"); goto over; }
    for (i = 0; i < u->pieces; i++) {
        const piece *p = &u->p[i];
        const uint8_t *from = u->made + p->from;
        uint32_t left = p->length;
        slot *s = NULL;
        bool broken;
        if (p->at != at) { no(u, "its pieces do not meet"); goto over; }
        if (p->kind == HAVE) {
            s = &u->slots[n % SLOTS];
            pthread_mutex_lock(&u->lock);
            while (!s->ready && !u->broken) pthread_cond_wait(&u->done, &u->lock);
            broken = u->broken;
            pthread_mutex_unlock(&u->lock);
            if (broken) { no(u, "%s of this Megler's package cannot be read, or is damaged", u->have.f[place_of(u, &u->want.b[p->from])->file].name); goto over; }
            from = s->out;
        }
        while (left) {
            uint32_t some = left;
            if (p->kind == COMES) {
                if (some > 64 << 10) some = 64 << 10;
                if (fread(buf, 1, some, came) != some) { no(u, "what was downloaded cannot be read"); goto over; }
                from = buf;
            }
            if (fwrite(from, 1, some, f) != some) { u->network = true; no(u, "the phone has no room for it"); goto over; }
            fetch_sum_add(h, from, some);
            left -= some;
        }
        at += p->length;
        if (s) {
            pthread_mutex_lock(&u->lock);
            s->ready = false;
            u->written = ++n;
            pthread_cond_broadcast(&u->more);
            pthread_mutex_unlock(&u->lock);
        }
        if ((int)(at * 100 / u->size) != percent) printf("put: %d\n", percent = (int)(at * 100 / u->size));
    }
    k = fclose(f);
    f = NULL;
    if (k != 0) { u->network = true; no(u, "the phone has no room for it"); goto over; }
    fetch_sum_text(h, is);
    ok = at == u->size && !strcasecmp(is, sum);
    if (!ok) no(u, "what was put together has the SHA-256 %.12s..., not %.12s...", is, sum);
over:
    pthread_mutex_lock(&u->lock);
    u->stop = true;
    pthread_cond_broadcast(&u->more);
    pthread_cond_broadcast(&u->come);
    pthread_mutex_unlock(&u->lock);
    for (k = 0; k < threads; k++) pthread_join(t[k], NULL);
    for (k = 0; k < SLOTS; k++) { free(u->slots[k].in); free(u->slots[k].out); }
    pthread_cond_destroy(&u->more);
    pthread_cond_destroy(&u->come);
    pthread_cond_destroy(&u->done);
    pthread_mutex_destroy(&u->lock);
    if (f) fclose(f);
    free(h);
    free(buf);
    return ok;
}

/* --------------------------------------------------------------------------------------------------------------- in place */

/* What a package asks of BlackBerry 10, out of its manifest: all but its version and its files' sums. malloc()ed; NULL: there is none. */
static char *asked_of(char *manifest)
{
    static const char *const other[] = { "Package-Version", "Application-Version", "Archive-Created-By" };
    char *line = manifest, *to = manifest;
    size_t i;
    if (!manifest) return NULL;
    while (*line && strncmp(line, "Archive-Asset-Name:", 19)) {
        char *next = strchr(line, '\n');
        const size_t n = next ? (size_t)(next + 1 - line) : strlen(line);
        for (i = 0; i < sizeof(other) / sizeof(other[0]) && strncmp(line, other[i], strlen(other[i])); i++) { }
        if (i == sizeof(other) / sizeof(other[0])) {
            memmove(to, line, n);
            to += n;
        }
        line += n;
    }
    *to = 0;
    return manifest;
}

static char *text_of(const char *path)
{
    size_t n = 0;
    uint8_t *p = file_whole(path, &n);
    char *t = p ? (char *)realloc(p, n + 1) : NULL;
    if (t) t[n] = 0;
    else free(p);
    return t;
}

static void folders_of(char *path)
{
    char *s;
    for (s = path + 1; (s = strchr(s, '/')) != NULL; s++) {
        *s = 0;
        mkdir(path, 0775);
        *s = '/';
    }
}

typedef struct list {
    char *t;
    size_t n, cap;
} list;

static bool list_add(upd *u, list *l, const char *fmt, ...)
{
    char line[400];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof(line)) return no(u, "a file's name is too long");
    if (l->n + (size_t)n + 1 > l->cap) {
        char *q = (char *)realloc(l->t, l->cap = l->cap * 2 + 4096);
        if (!q) return no(u, "no memory");
        l->t = q;
    }
    memcpy(l->t + l->n, line, (size_t)n + 1);
    l->n += (size_t)n;
    return true;
}

/* A file of the package written under `to`, by its name there. */
static FILE *file_begin(upd *u, const char *to, const char *name)
{
    char path[1100];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", to, name);
    folders_of(path);
    remove(path);
    if (!(f = fopen(path, "wb"))) no(u, "%s cannot be written", path);
    else setvbuf(f, NULL, _IOFBF, WINDOW);
    return f;
}

/* It is whole, and the list says so: with the rights that the installed one has. The library itself and what says its version come last: until then it is the one before. */
static bool file_end(upd *u, const char *to, FILE *f, const blk_entry *q, uLong crc, list *early, list *late)
{
    char path[1100], made[1100];
    struct stat st;
    unsigned mode = 0660;
    const bool last = !strcmp(q->name, "native/megler-library") || !strcmp(q->name, "native/version.txt") || !strcmp(q->name, "META-INF/MANIFEST.MF");
    bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f) != 0 || !ok) { u->network = true; return no(u, "the phone has no room for it"); }
    if (crc != q->crc) return no(u, "%s did not come out as the new package has it", q->name);
    snprintf(path, sizeof(path), "%s/%s%s", u->installed, strncmp(q->name, "native/", 7) ? "../" : "", strncmp(q->name, "native/", 7) ? q->name : q->name + 7);
    if (stat(path, &st) == 0) mode = (unsigned)st.st_mode & 0777;
    snprintf(made, sizeof(made), "%s/%s", to, q->name);
    if (chmod(made, (mode_t)mode) != 0) return no(u, "%s cannot have its rights", made);
    return list_add(u, last ? late : early, "file %o %s\n", mode, q->name);
}

static bool came_skip(upd *u, const piece *p, FILE *came)
{
    return p->kind != COMES || fseek(came, (long)p->length, SEEK_CUR) == 0 ? true : no(u, "what was downloaded cannot be read");
}

/* One of the files that are in no map, all of which has come. */
static bool small_file(upd *u, const blk_entry *q, FILE *came, const char *to, list *early, list *late)
{
    uint8_t *in = NULL, *is = NULL;
    z_stream z;
    FILE *f = NULL;
    bool ok = false;
    memset(&z, 0, sizeof(z));
    if (q->packed > (16 << 20) || q->size > (16 << 20)) return no(u, "%s is larger than Megler's are", q->name);
    if (!(in = (uint8_t *)malloc(q->packed + 1)) || !(is = (uint8_t *)malloc(q->size + 1))) no(u, "no memory");
    else if (fread(in, 1, q->packed, came) != q->packed) no(u, "what was downloaded cannot be read");
    else if (inflateInit2(&z, -15) != Z_OK) no(u, "no memory");
    else {
        z.next_in = in;
        z.avail_in = q->packed;
        z.next_out = is;
        z.avail_out = q->size + 1;
        if (inflate(&z, Z_FINISH) != Z_STREAM_END || z.total_out != q->size) no(u, "%s did not come out as the new package has it", q->name);
        else if ((f = file_begin(u, to, q->name)) != NULL) {
            if (fwrite(is, 1, q->size, f) != q->size) { u->network = true; no(u, "the phone has no room for it"); fclose(f); }
            else ok = file_end(u, to, f, q, crc32(crc32(0, NULL, 0), is, q->size), early, late);
        }
        inflateEnd(&z);
    }
    free(in);
    free(is);
    return ok;
}

/* The Android root's large files are to have the times that a list in the package says, and all may read them (untar.c, player_links): these can have both now, which root would give them one by one later. */
static void large_times(const upd *u, const char *to)
{
    char path[1100], line[1100], *name;
    FILE *f;
    snprintf(path, sizeof(path), "%s/native/android-large.txt", to);
    if (!(f = fopen(path, "r"))) {
        snprintf(path, sizeof(path), "%s/android-large.txt", u->installed);
        if (!(f = fopen(path, "r"))) return;
    }
    while (fgets(line, sizeof(line), f)) {
        struct utimbuf times;
        line[strcspn(line, "\r\n")] = 0;
        times.actime = times.modtime = (time_t)strtoll(line, &name, 10);
        strtoll(name, &name, 10);
        if (*name != ' ' || strstr(name, "..")) continue;
        snprintf(path, sizeof(path), "%s/native/android-large/%s", to, name + 1);
        if (chmod(path, 0664) == 0) utime(path, &times);
    }
    fclose(f);
}

/*
 * The files that changed, each under its name in the folder `to`; and last `to`/files.txt, by which root puts them where the installed ones are, and which says that all of them are there:
 *
 *   from <the version installed here> and to <the new one>
 *   file <its rights> <its name in the package>
 *   gone <the name of one that the new package has no more>
 *
 * Every block is looked at by its hash and every file by the CRC-32 of the package's directory: what is on the phone's flash is not taken unseen.
 */
static bool put_files(upd *u, FILE *came, const char *to)
{
    pthread_t t;
    uint8_t *in = (uint8_t *)malloc(blk_room(BLK_MOST)), *out = (uint8_t *)malloc(BLK_MOST);
    char path[1100], now[1100], *version = NULL, *news = NULL, *was = NULL, *is = NULL;
    list early = { NULL, 0, 0 }, late = { NULL, 0, 0 };
    uint32_t i = 0, k, n = 0;
    long long all = 0, done = 0;
    int e, percent = -1, files = 0;
    bool reading = false, open = false, ok = false;
    FILE *f = NULL;
    z_stream z;
    memset(&z, 0, sizeof(z));
    pthread_mutex_init(&u->lock, NULL);
    pthread_cond_init(&u->more, NULL);
    pthread_cond_init(&u->come, NULL);
    pthread_cond_init(&u->done, NULL);
    for (k = 0; k < SLOTS; k++) if (!(u->slots[k].in = (uint8_t *)malloc(BLK_MOST))) { no(u, "no memory"); goto over; }
    if (!in || !out || inflateInit2(&z, -15) != Z_OK) { no(u, "no memory"); goto over; }
    open = true;
    for (k = 0; k < u->want.files; k++) if (!u->same[k]) all += (long long)u->want.f[k].size;
    if (!(reading = pthread_create(&t, NULL, reader, u) == 0)) { no(u, "no thread"); goto over; }
    for (e = 0; e < u->nentries; e++) {
        const blk_entry *q = &u->entries[e];
        const blk_file *b = file_of(&u->want, q->name);
        const bool same = b && u->same[b - u->want.f];
        uLong crc = crc32(0, NULL, 0);
        if (!came_skip(u, &u->p[i++], came)) goto over;
        if (!b) {
            i++;
            if (!small_file(u, q, came, to, &early, &late)) goto over;
            files++;
            continue;
        }
        if (!same && !(f = file_begin(u, to, q->name))) goto over;
        for (k = 0; k < b->blocks; k++) {
            const piece *p = &u->p[i++];
            const blk *w = &u->want.b[b->first + k];
            const uint8_t *bytes = out;
            if (same) {
                if (!came_skip(u, p, came)) goto over;
                continue;
            }
            if (p->kind == COMES) {
                int r;
                if (fread(in, 1, p->length, came) != p->length) { no(u, "what was downloaded cannot be read"); goto over; }
                inflateReset(&z);
                z.next_in = in;
                z.avail_in = p->length;
                z.next_out = out;
                z.avail_out = w->size;
                r = inflate(&z, Z_SYNC_FLUSH);
                if ((r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) || z.total_out != w->size) { no(u, "a part of %s did not come out as the new package has it", q->name); goto over; }
            } else {
                bool broken;
                pthread_mutex_lock(&u->lock);
                while (u->read == n && !u->broken) pthread_cond_wait(&u->come, &u->lock);
                broken = u->broken;
                pthread_mutex_unlock(&u->lock);
                if (broken) { no(u, "%s of this Megler's package cannot be read", u->have.f[place_of(u, w)->file].name); goto over; }
                bytes = u->slots[n % SLOTS].in;
            }
            if (fetch_sum_first(bytes, w->size) != w->hash) { no(u, p->kind == COMES ? "a part of %s did not come out as the new package has it" : "this Megler's package is damaged, where %s has a part of it", q->name); goto over; }
            if (fwrite(bytes, 1, w->size, f) != w->size) { u->network = true; no(u, "the phone has no room for it"); goto over; }
            crc = crc32(crc, bytes, w->size);
            if (p->kind == HAVE) {
                pthread_mutex_lock(&u->lock);
                u->written = ++n;
                pthread_cond_broadcast(&u->more);
                pthread_mutex_unlock(&u->lock);
            }
            done += w->size;
            if ((int)(done * 100 / all) != percent) printf("put: %d\n", percent = (int)(done * 100 / all));
        }
        if (!came_skip(u, &u->p[i++], came)) goto over;
        if (!same) {
            FILE *g = f;
            f = NULL;
            if (!file_end(u, to, g, q, crc, &early, &late)) goto over;
            files++;
        }
    }
    for (k = 0; k < u->have.files; k++) {
        snprintf(now, sizeof(now), "native/%s", u->have.f[k].name);
        if (!file_of(&u->want, now) && !list_add(u, &early, "gone %s\n", now)) goto over;
    }
    snprintf(path, sizeof(path), "%s/version.txt", u->installed);
    version = text_of(path);
    snprintf(path, sizeof(path), "%s/native/version.txt", to);
    news = text_of(path);
    if (!version || !news) { no(u, "no version is said"); goto over; }
    version[strcspn(version, "\r\n")] = news[strcspn(news, "\r\n")] = 0;
    snprintf(path, sizeof(path), "%s/../META-INF/MANIFEST.MF", u->installed);
    was = asked_of(text_of(path));
    snprintf(path, sizeof(path), "%s/META-INF/MANIFEST.MF", to);
    is = asked_of(text_of(path));
    snprintf(path, sizeof(path), "%s/native/icon.png", to);
    if (!was || !is || strcmp(was, is) || access(path, F_OK) == 0) { no(u, "it asks BlackBerry 10 for something that this one has not"); goto over; }
    large_times(u, to);
    snprintf(path, sizeof(path), "%s/files.txt", to);
    snprintf(now, sizeof(now), "%s/files.new", to);
    if (!(f = fopen(now, "wb"))) { no(u, "%s cannot be written", now); goto over; }
    fprintf(f, "from %s\nto %s\n%s%s", version, news, early.t ? early.t : "", late.t ? late.t : "");
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    f = NULL;
    ok = ok && rename(now, path) == 0;
    if (!ok) { u->network = true; no(u, "the phone has no room for it"); }
    else printf("files: %d of %d, %.1f MB, for %s\n", files, u->nentries, (double)done / 1048576, news);
over:
    pthread_mutex_lock(&u->lock);
    u->stop = true;
    pthread_cond_broadcast(&u->more);
    pthread_mutex_unlock(&u->lock);
    if (reading) pthread_join(t, NULL);
    for (k = 0; k < SLOTS; k++) free(u->slots[k].in);
    pthread_cond_destroy(&u->more);
    pthread_cond_destroy(&u->come);
    pthread_cond_destroy(&u->done);
    pthread_mutex_destroy(&u->lock);
    if (open) inflateEnd(&z);
    if (f) fclose(f);
    free(in);
    free(out);
    free(early.t);
    free(late.t);
    free(version);
    free(news);
    free(was);
    free(is);
    return ok;
}

/* Whether the phone has the room: for what comes and the files that are made of it; or for the package, and for what BlackBerry 10's installer makes of it beside the one that is there. */
static bool room(upd *u, const char *out)
{
    char path[1100], *s;
    struct statvfs v;
    long long needed = (100ll << 20) + u->to_come, free_;
    uint32_t k;
    snprintf(path, sizeof(path), "%s", out);
    if ((s = strrchr(path, '/')) != NULL) *s = 0;
    if (statvfs(path, &v) != 0) return true;
    free_ = (long long)v.f_bavail * (long long)v.f_frsize;
    if (!u->in_place) needed += u->size * 3;
    for (k = 0; u->in_place && k < u->want.files; k++) if (!u->same[k]) needed += (long long)u->want.f[k].size;
    if (free_ >= needed) return true;
    u->network = !u->in_place;     /* (all of it downloaded would need no less) */
    if (!u->in_place) printf("room: %lld %lld\n", free_, needed);
    return no(u, "the phone has %lld MB free, and it needs %lld", free_ >> 20, needed >> 20);
}

static bool in_part(upd *u, const char *url, const char *out, const char *sum, const char *authorities)
{
    const long long base = u->size > TAIL ? u->size - TAIL : 0;
    const unsigned long long began = ms();
    unsigned long long came_at;
    uint8_t *tail = NULL, *bytes;
    char path[1100];
    uint32_t start = 0;
    size_t n = 0;
    FILE *f = NULL;
    bool ok;
    snprintf(path, sizeof(path), "%s/%s", u->installed, BLK_MAP);
    bytes = file_whole(path, &n);
    ok = bytes && blk_map_read(&u->have, bytes, n);
    free(bytes);
    if (!ok) return no(u, "the package of the Megler installed here has no " BLK_MAP);
    if (u->size < 22 || u->size > 0xf0000000ll || !sum) return no(u, "GitHub does not say of what size it is, or of what SHA-256");
    if (!places_make(u)) return false;
    if (!(tail = (uint8_t *)malloc((size_t)(u->size - base))) || !(u->net = fetch_parts_open(url, u->size, authorities))) { free(tail); return no(u, "no memory"); }
    ok = part(u, base, u->size - 1, tail, NULL) && directory(u, tail, (uint32_t)base, &start) && (!u->in_place || sames_make(u)) && plan(u, tail, (uint32_t)base, start) &&
         room(u, out);
    free(tail);
    if (!ok) return false;
    player_log("update%s: %lld of %lld KB are to be downloaded, %u of %u blocks are here", u->in_place ? ", in place" : "", u->to_come >> 10, u->size >> 10, u->nagain, u->want.blocks);
    /* (Beside the package, for as long as it is put together.) */
    snprintf(path, sizeof(path), "%s.new", out);
    if (!(f = fopen(path, "w+b"))) return no(u, "%s cannot be written", path);
    setvbuf(f, NULL, _IOFBF, 256 << 10);
    ok = download(u, f);
    came_at = ms();
    ok = ok && (u->in_place ? put_files(u, f, out) : put_together(u, f, out, sum));
    fclose(f);
    remove(path);
    if (ok) printf("fetch: %.1f of %.1f MB downloaded in %d requests and %.1f s, the rest out of the Megler installed here in %.1f s, %s as it should be\n",
                   (double)u->came / 1048576, (double)u->size / 1048576, fetch_parts_requests(u->net), (double)(came_at - began) / 1000, (double)(ms() - came_at) / 1000,
                   u->in_place ? "each block" : "the SHA-256");
    return ok;
}

static bool one_way(const char *url, const char *out, const char *sum, long long size, const char *installed, const char *authorities, bool in_place, char *why, size_t cap, bool *network)
{
    upd *u = (upd *)calloc(1, sizeof(upd));
    bool ok;
    if (!u) return false;
    u->size = size;
    u->installed = installed;
    u->in_place = in_place;
    ok = in_part(u, url, out, sum, authorities);
    *network = u->network;
    snprintf(why, cap, "%s", u->why);
    fetch_parts_close(u->net);
    blk_map_free(&u->have);
    blk_map_free(&u->want);
    free(u->places);
    free(u->entries);
    free(u->same);
    free(u->p);
    free(u->made);
    free(u->again);
    free(u);
    return ok;
}

int player_update(const char *url, const char *out, const char *sum, long long size, const char *installed, const char *authorities, const char *files)
{
    char why[400] = "no memory";
    bool network = false;
    if (files) {
        char path[1100];
        snprintf(path, sizeof(path), "%s/files.txt", files);
        remove(path);
        if (one_way(url, files, sum, size, installed, authorities, true, why, sizeof(why), &network)) return 0;
        if (network) {
            printf("fetch: %s\n", why);
            return 1;
        }
        player_log("update: not in place: %s", why);
        printf("package: %s\n", why);
        snprintf(why, sizeof(why), "no memory");
    }
    if (one_way(url, out, sum, size, installed, authorities, false, why, sizeof(why), &network)) return 0;
    remove(out);
    if (network) {
        printf("fetch: %s\n", why);
        return 1;
    }
    printf("whole: %s\n", why);
    player_log("update: downloaded whole: %s", why);
    return player_fetch(url, out, sum, authorities);
}
