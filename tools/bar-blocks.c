/*
 * A BAR whose files are packed by blocks, so that a newer Megler is downloaded in part (app/bb10/blocks.h says how; app/bb10/update.c does it on the phone).
 * For the computer that builds (tools/build-library-qnx.sh, by tools/bar-blocks.sh):
 *
 *   bar-blocks map <folder> <map>          the files of a folder, all that is in it, cut into blocks; the map is a file of the package like the others and has
 *                                          to be there before the package is made: BlackBerry's packager writes the digest of each into the manifest
 *   bar-blocks pack <BAR> <new BAR>        the packager's BAR written anew: the same files, each packed by the blocks its map names, and the map behind them all, where the phone reads it
 *                                          at once with the directory
 *   bar-blocks parts <BAR> <old map>       what an update from the Megler of that map would download of this BAR
 *
 * It is built with the core's zlib, the player's: a block packed here and on the phone has to come out the same to the byte.
 */
#include "../app/bb10/blocks.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static void die(const char *what, const char *of)
{
    fprintf(stderr, "bar-blocks: %s%s%s\n", what, of ? ": " : "", of ? of : "");
    exit(1);
}

static void *room(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) die("no memory", NULL);
    return p;
}

static uint8_t *whole(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    uint8_t *p;
    if (!f || fstat(fileno(f), &st) != 0) die("cannot be read", path);
    p = (uint8_t *)room((size_t)st.st_size);
    if (fread(p, 1, (size_t)st.st_size, f) != (size_t)st.st_size) die("cannot be read", path);
    fclose(f);
    *n = (size_t)st.st_size;
    return p;
}

/* ------------------------------------------------------------------------------------------------------------ SHA-256 */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };

static void sha_block(uint32_t h[8], const uint8_t *p)
{
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
    uint32_t w[64], v[8], t, u;
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (; i < 64; i++) w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof(v));
    for (i = 0; i < 64; i++) {
        t = v[7] + (R(v[4], 6) ^ R(v[4], 11) ^ R(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        u = (R(v[0], 2) ^ R(v[0], 13) ^ R(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof(v[0]));
        v[4] += t;
        v[0] = t + u;
    }
    for (i = 0; i < 8; i++) h[i] += v[i];
#undef R
}

static uint64_t hash_of(const uint8_t *p, size_t n)
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    uint8_t end[128];
    size_t at, left, k;
    uint64_t hash = 0;
    for (at = 0; n - at >= 64; at += 64) sha_block(h, p + at);
    left = n - at;
    memset(end, 0, sizeof(end));
    memcpy(end, p + at, left);
    end[left] = 0x80;
    k = left < 56 ? 64 : 128;
    for (at = 0; at < 8; at++) end[k - 1 - at] = (uint8_t)((uint64_t)n * 8 >> (8 * at));
    sha_block(h, end);
    if (k == 128) sha_block(h, end + 64);
    /* (Its first eight bytes, the first of them the lowest.) */
    for (at = 0; at < 8; at++) hash |= (uint64_t)(uint8_t)(h[at / 4] >> (24 - 8 * (at % 4))) << (8 * at);
    return hash;
}

/* ---------------------------------------------------------------------------------------------------------- the cuts */

/*
 * Where a file is cut (Xia and others, "FastCDC", 2016): after a byte whose sum with those before it, each of them weighing half as much as the one behind it, has zeros where it is
 * looked at -- so by the 64 bytes before the cut alone, wherever in the file they are. No block is shorter than `least`; up to `usual` one more bit has to be zero, and one less behind it,
 * so that most are about as long as that.
 */
static uint64_t gear[256];

static void gear_make(void)
{
    uint64_t x = 0x9e3779b97f4a7c15ull;
    int i;
    for (i = 0; i < 256; i++) {
        uint64_t z = x += 0x9e3779b97f4a7c15ull;
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ z >> 27) * 0x94d049bb133111ebull;
        gear[i] = z ^ z >> 31;
    }
}

static size_t cut(const uint8_t *p, size_t n, int bits)
{
    const size_t least = (size_t)1 << (bits - 2), usual = (size_t)1 << bits, most = (size_t)1 << (bits + 2);
    const uint64_t more = ~0ull << (63 - bits), fewer = ~0ull << (65 - bits);
    uint64_t h = 0;
    size_t i, mid;
    if (n <= least) return n;
    if (n > most) n = most;
    mid = usual < n ? usual : n;
    for (i = least; i < mid; i++) if (!((h = (h << 1) + gear[p[i]]) & more)) return i + 1;
    for (; i < n; i++) if (!((h = (h << 1) + gear[p[i]]) & fewer)) return i + 1;
    return n;
}

/* ------------------------------------------------------------------------------------------- blocks, by several threads */

typedef struct work {
    const uint8_t *data;           /* the file */
    blk *b;
    const uint64_t *at;            /* where each block is in it */
    uint8_t *out;                  /* packed ones go here, each where `to` says; NULL: how each is packed best is looked for */
    const uint64_t *to;
    uint32_t n, next;
    bool bad;
    pthread_mutex_t lock;
} work;

/*
 * How a block is packed: whichever way costs least, its packed bytes and the time that the phone takes to pack it again, which it does with all of the package that it has already, nine
 * tenths. The time counts as so many 1024ths of the block's size, by what deflate's levels brought a second on a PC (87 MB, 80, 60, 47, 35; and 1500 for a block left as it is), a
 * second of it as much as a megabyte and a half. Of 0.1.0.53's 880 MB it makes 453.8, in 14 seconds of that PC; all by the sixth level they are 451.1, in 25.
 */
static void choose(blk_packer **k, blk *b, const uint8_t *in, uint8_t *tmp)
{
    static const struct { int level; uint32_t takes; } way[6] = { { 0, 1 }, { 1, 18 }, { 2, 19 }, { 4, 26 }, { 5, 33 }, { 6, 44 } };
    uint64_t best = 0;
    int i;
    for (i = 0; i < 6; i++) {
        const size_t size = blk_pack(k, way[i].level, in, b->size, tmp);
        const uint64_t cost = (uint64_t)size * 1024 + (uint64_t)b->size * way[i].takes;
        if (!size) die("a block cannot be packed", NULL);
        if (i && cost >= best) continue;
        best = cost;
        b->packed = (uint32_t)size;
        b->how = (uint8_t)way[i].level;
    }
}

static void *worker(void *arg)
{
    work *w = (work *)arg;
    blk_packer *k = NULL;
    uint8_t *tmp = (uint8_t *)room(blk_room(BLK_MOST));
    for (;;) {
        uint32_t i, end;
        pthread_mutex_lock(&w->lock);
        i = w->next;
        w->next += 16;
        pthread_mutex_unlock(&w->lock);
        if (i >= w->n) break;
        for (end = i + 16 < w->n ? i + 16 : w->n; i < end; i++) {
            blk *b = &w->b[i];
            const uint8_t *in = w->data + w->at[i];
            if (!w->out) {
                b->hash = hash_of(in, b->size);
                choose(&k, b, in, tmp);
            } else {
                if (hash_of(in, b->size) != b->hash || blk_pack(&k, b->how, in, b->size, tmp) != b->packed) w->bad = true;
                else memcpy(w->out + w->to[i], tmp, b->packed);
            }
        }
    }
    blk_packer_free(k);
    free(tmp);
    return NULL;
}

static bool work_all(const uint8_t *data, blk *b, const uint64_t *at, uint8_t *out, const uint64_t *to, uint32_t n)
{
    pthread_t t[4];
    work w;
    int i;
    memset(&w, 0, sizeof(w));
    w.data = data; w.b = b; w.at = at; w.out = out; w.to = to; w.n = n;
    pthread_mutex_init(&w.lock, NULL);
    for (i = 0; i < 4; i++) if (pthread_create(&t[i], NULL, worker, &w) != 0) die("no thread", NULL);
    for (i = 0; i < 4; i++) pthread_join(t[i], NULL);
    return !w.bad;
}

/* -------------------------------------------------------------------------------------------------------------- the map */

static char *names[4096];
static int nnames;

static void walk(const char *root, const char *sub)
{
    char path[2048];
    struct dirent *e;
    DIR *d;
    snprintf(path, sizeof(path), "%s/%s", root, sub);
    if (!(d = opendir(path))) die("no folder", path);
    while ((e = readdir(d))) {
        char name[1024];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(name, sizeof(name), "%s%s%s", sub, *sub ? "/" : "", e->d_name);
        snprintf(path, sizeof(path), "%s/%s", root, name);
        if (stat(path, &st) != 0) die("cannot be read", path);
        if (S_ISDIR(st.st_mode)) { walk(root, name); continue; }
        if (!strcmp(name, BLK_MAP) || !strcmp(name, "bar-descriptor.xml") || !S_ISREG(st.st_mode)) continue;
        if (nnames == 4096 || strlen(name) > 255) die("too many files, or too long a name", name);
        names[nnames++] = strdup(name);
    }
    closedir(d);
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int make_map(const char *folder, const char *out)
{
    blk_map m;
    uint32_t cap = 0;
    uint64_t size = 0, packed = 0;
    size_t n;
    uint8_t *bytes;
    FILE *f;
    int i;
    memset(&m, 0, sizeof(m));
    walk(folder, "");
    qsort(names, (size_t)nnames, sizeof(names[0]), by_name);
    m.f = (blk_file *)calloc((size_t)nnames + 1, sizeof(blk_file));
    for (i = 0; i < nnames; i++) {
        char path[2048];
        blk_file *q = &m.f[m.files++];
        uint8_t *data;
        uint64_t *at;
        size_t len, a = 0;
        uint32_t k;
        /* (The apps that Megler brings are other ones as a whole, or none of them is: long blocks, which pack better.) */
        const int bits = !strncmp(names[i], "google/", 7) || !strncmp(names[i], "platform-apps/", 14) ? 17 : 15;
        snprintf(path, sizeof(path), "%s/%s", folder, names[i]);
        data = whole(path, &len);
        q->name = names[i];
        q->size = len;
        q->first = m.blocks;
        while (a < len) {
            if (m.blocks == cap) if (!(m.b = (blk *)realloc(m.b, (cap = cap * 2 + 4096) * sizeof(blk)))) die("no memory", NULL);
            memset(&m.b[m.blocks], 0, sizeof(blk));
            a += m.b[m.blocks++].size = (uint32_t)cut(data + a, len - a, bits);
        }
        q->blocks = m.blocks - q->first;
        at = (uint64_t *)room(q->blocks * sizeof(*at));
        for (k = 0, a = 0; k < q->blocks; k++) { at[k] = a; a += m.b[q->first + k].size; }
        work_all(data, m.b + q->first, at, NULL, NULL, q->blocks);
        size += len;
        free(at);
        free(data);
    }
    for (n = 0; n < m.blocks; n++) packed += m.b[n].packed;
    if (!(bytes = blk_map_write(&m, &n)) || !(f = fopen(out, "wb")) || fwrite(bytes, 1, n, f) != n || fclose(f) != 0) die("cannot be written", out);
    printf("%s: %u blocks of %u files, %.1f MB, packed %.1f MB; itself %u KB\n", BLK_MAP, m.blocks, m.files, (double)size / 1048576, (double)packed / 1048576, (unsigned)(n >> 10));
    return 0;
}

/* -------------------------------------------------------------------------------------------------------------- the BAR */

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

typedef struct bar {
    uint8_t *p;
    size_t n;
    blk_entry *e;                  /* (one that is not packed: `packed` is `size`) */
    int entries;
} bar;

static void bar_read(bar *b, const char *path)
{
    size_t end, at;
    int i;
    b->p = whole(path, &b->n);
    if (b->n < 22) die("no archive", path);
    for (end = b->n - 22; get32(b->p + end) != 0x06054b50; end--) if (!end) die("no archive", path);
    b->entries = (int)get16(b->p + end + 10);
    b->e = (blk_entry *)calloc((size_t)b->entries + 1, sizeof(blk_entry));
    for (i = 0, at = get32(b->p + end + 16); i < b->entries; i++) {
        const uint8_t *q = b->p + at;
        const uint32_t nl = at + 46 < b->n ? get16(q + 28) : 256;
        if (nl > 255 || get32(q) != 0x02014b50) die("an archive's directory that cannot be read", path);
        memcpy(b->e[i].name, q + 46, nl);
        if (get16(q + 10) != 8 && (get16(q + 10) || get32(q + 20) != get32(q + 24))) die("packed in no known way", b->e[i].name);
        b->e[i].when = get32(q + 12);
        b->e[i].crc = get32(q + 16);
        b->e[i].packed = get32(q + 20);
        b->e[i].size = get32(q + 24);
        b->e[i].offset = get32(q + 42);
        at += 46 + nl + get16(q + 30) + get16(q + 32);
    }
}

/* An entry's bytes, unpacked and its CRC-32 compared. */
static uint8_t *entry_bytes(const bar *b, int i)
{
    const blk_entry *e = &b->e[i];
    const uint8_t *h = b->p + e->offset;
    uint8_t *out = (uint8_t *)room(e->size);
    z_stream z;
    bool as_it_is;
    if ((size_t)e->offset + 30 > b->n || get32(h) != 0x04034b50) die("no local header", e->name);
    as_it_is = !get16(h + 8);
    h += 30 + get16(h + 26) + get16(h + 28);
    if ((size_t)(h - b->p) + e->packed > b->n) die("cut short", e->name);
    if (as_it_is) memcpy(out, h, e->size);
    else {
        memset(&z, 0, sizeof(z));
        z.next_in = (Bytef *)h; z.avail_in = e->packed; z.next_out = out; z.avail_out = e->size;
        if (inflateInit2(&z, -15) != Z_OK || inflate(&z, Z_FINISH) != Z_STREAM_END || z.total_out != e->size || z.avail_in) die("cannot be unpacked", e->name);
        inflateEnd(&z);
    }
    if (crc32(0, out, e->size) != e->crc) die("damaged", e->name);
    return out;
}

/* The map behind the others. */
static int by_order(const void *a, const void *b)
{
    const blk_entry *x = (const blk_entry *)a, *y = (const blk_entry *)b;
    const int m = !strcmp(x->name, "native/" BLK_MAP), n = !strcmp(y->name, "native/" BLK_MAP);
    return m != n ? m - n : x->offset < y->offset ? -1 : x->offset > y->offset;
}

static const blk_file *file_named(const blk_map *m, const char *entry)
{
    uint32_t i;
    if (strncmp(entry, "native/", 7)) return NULL;
    for (i = 0; i < m->files; i++) if (!strcmp(m->f[i].name, entry + 7)) return &m->f[i];
    return NULL;
}

static bool map_of_bar(const bar *b, blk_map *m)
{
    bool ok = false;
    int i;
    for (i = 0; i < b->entries && !ok; i++) {
        uint8_t *p;
        if (strcmp(b->e[i].name, "native/" BLK_MAP)) continue;
        p = entry_bytes(b, i);
        ok = blk_map_read(m, p, b->e[i].size);
        free(p);
    }
    return ok;
}

static int pack(const char *from, const char *to)
{
    bar b, now;
    blk_map m;
    FILE *f = fopen(to, "wb");
    uint8_t h[30 + 256], c[46], end[22];
    uint64_t at = 0;
    uint32_t dir = 0;
    int i;
    if (!f) die("cannot be written", to);
    bar_read(&b, from);
    if (!map_of_bar(&b, &m)) die("no " BLK_MAP " in it", from);
    qsort(b.e, (size_t)b.entries, sizeof(blk_entry), by_order);
    for (i = 0; i < b.entries; i++) {
        blk_entry *e = &b.e[i];
        uint8_t *data = entry_bytes(&b, i), *out;
        const blk_file *q = file_named(&m, e->name);
        blk *bl;
        uint64_t *a, *o, size = 0, packed = 0;
        uint32_t n, k;
        if (q) { bl = m.b + q->first; n = q->blocks; }
        else {
            /* (The manifest, the map: what the map does not name, as well as it goes, by blocks of its own.) */
            blk_packer *kp = NULL;
            uint8_t *tmp = (uint8_t *)room(blk_room(BLK_MOST));
            n = (e->size + BLK_MOST - 1) / BLK_MOST;
            bl = (blk *)calloc(n + 1, sizeof(blk));
            for (k = 0; k < n; k++) {
                bl[k].size = k + 1 < n ? BLK_MOST : e->size - k * BLK_MOST;
                bl[k].how = 9;
                bl[k].hash = hash_of(data + (size_t)k * BLK_MOST, bl[k].size);
                bl[k].packed = (uint32_t)blk_pack(&kp, 9, data + (size_t)k * BLK_MOST, bl[k].size, tmp);
            }
            blk_packer_free(kp);
            free(tmp);
        }
        a = (uint64_t *)room(n * sizeof(*a));
        o = (uint64_t *)room(n * sizeof(*o));
        for (k = 0; k < n; k++) { a[k] = size; o[k] = packed; size += bl[k].size; packed += bl[k].packed; }
        if (size != e->size) die("another size than the map says", e->name);
        out = (uint8_t *)room((size_t)packed + BLK_END_SIZE);
        if (!work_all(data, bl, a, out, o, n)) die("not what the map says", e->name);
        memcpy(out + packed, BLK_END, BLK_END_SIZE);
        packed += BLK_END_SIZE;
        if (at + packed > 0xf0000000u) die("too large a package", to);
        e->packed = (uint32_t)packed;
        e->offset = (uint32_t)at;
        blk_header(e, h);
        if (fwrite(h, 1, BLK_HEADER(e->name), f) != BLK_HEADER(e->name) || fwrite(out, 1, (size_t)packed, f) != packed) die("cannot be written", to);
        at += BLK_HEADER(e->name) + packed;
        if (!q) free(bl);
        free(out); free(a); free(o); free(data);
    }
    for (i = 0; i < b.entries; i++) {
        const blk_entry *e = &b.e[i];
        const size_t nl = strlen(e->name);
        blk_header(e, h);
        memset(c, 0, sizeof(c));
        put32(c, 0x02014b50);
        put16(c + 4, 20);
        memcpy(c + 6, h + 4, 24);          /* from the version it takes to the name's length: as in the local header */
        put32(c + 42, e->offset);
        if (fwrite(c, 1, 46, f) != 46 || fwrite(e->name, 1, nl, f) != nl) die("cannot be written", to);
        dir += 46 + (uint32_t)nl;
    }
    memset(end, 0, sizeof(end));
    put32(end, 0x06054b50);
    put16(end + 8, (uint32_t)b.entries);
    put16(end + 10, (uint32_t)b.entries);
    put32(end + 12, dir);
    put32(end + 16, (uint32_t)at);
    if (fwrite(end, 1, 22, f) != 22 || fclose(f) != 0) die("cannot be written", to);
    /* (Read again and unpacked, each entry's CRC-32 the packager's.) */
    bar_read(&now, to);
    for (i = 0; i < now.entries; i++) {
        if (now.e[i].crc != b.e[i].crc || strcmp(now.e[i].name, b.e[i].name)) die("not what it was", now.e[i].name);
        free(entry_bytes(&now, i));
    }
    printf("%s: %d files, %.1f MB (the packager's: %.1f MB)\n", to, now.entries, (double)now.n / 1048576, (double)b.n / 1048576);
    return 0;
}

static int by_hash(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int parts(const char *path, const char *old)
{
    bar b;
    blk_map m, o;
    size_t n;
    uint8_t *p = whole(old, &n);
    uint64_t *h, all = 0;
    uint32_t i;
    int e;
    bar_read(&b, path);
    if (!map_of_bar(&b, &m) || !blk_map_read(&o, p, n)) die("no " BLK_MAP, path);
    h = (uint64_t *)room(o.blocks * sizeof(*h));
    for (i = 0; i < o.blocks; i++) h[i] = o.b[i].hash;
    qsort(h, o.blocks, sizeof(*h), by_hash);
    for (e = 0; e < b.entries; e++) {
        const blk_file *f = file_named(&m, b.e[e].name);
        uint64_t some = 0;
        if (!f) { all += b.e[e].packed; continue; }
        for (i = 0; i < f->blocks; i++) if (!bsearch(&m.b[f->first + i].hash, h, o.blocks, sizeof(*h), by_hash)) some += m.b[f->first + i].packed;
        if (some) printf("  %-40s %8.2f MB of %.2f\n", f->name, (double)some / 1048576, (double)b.e[e].packed / 1048576);
        all += some;
    }
    printf("%.1f MB of %.1f to be downloaded\n", (double)all / 1048576, (double)b.n / 1048576);
    return 0;
}

int main(int argc, char **argv)
{
    gear_make();
    if (argc == 4 && !strcmp(argv[1], "map")) return make_map(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "pack")) return pack(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "parts")) return parts(argv[2], argv[3]);
    fprintf(stderr, "bar-blocks: map <folder> <map> | pack <BAR> <new BAR> | parts <BAR> <old map>\n");
    return 2;
}
