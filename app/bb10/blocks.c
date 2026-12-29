/*
 * A package's files by blocks (blocks.h): the map read and written, and a block packed. Both sides are built of this file, the computer's that
 * makes the package (tools/bar-blocks.c) and the phone's that puts it together (update.c), and of the same zlib (core/third_party/zlib): what
 * deflate makes of a block is the same to the byte only then. The map says which zlib it was.
 */
#include "blocks.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define MAGIC "MGBLOCK1"

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

/*
 * MGBLOCK1, zlib's version in 8 bytes, the files' number and the blocks' (4 bytes each); of each file its blocks' number and its name's length (4 and 2 bytes)
 * and its name; of each block its hash (8 bytes), its size and its packed size (3 bytes each) and how it is packed (1).
 */
#define HEAD 24
#define PER_BLOCK 15

bool blk_map_read(blk_map *m, const uint8_t *p, size_t n)
{
    char version[9] = "";
    size_t at = HEAD;
    uint32_t i, k, b = 0;
    memset(m, 0, sizeof(*m));
    if (n < HEAD || memcmp(p, MAGIC, 8)) return false;
    strncpy(version, zlibVersion(), 8);
    if (memcmp(p + 8, version, 8)) return false;
    m->files = get32(p + 16);
    m->blocks = get32(p + 20);
    if (m->files > 4096 || m->blocks > (n - HEAD) / PER_BLOCK) goto bad;
    m->f = (blk_file *)calloc(m->files + 1, sizeof(blk_file));
    m->b = (blk *)calloc((size_t)m->blocks + 1, sizeof(blk));
    if (!m->f || !m->b) goto bad;
    for (i = 0; i < m->files; i++) {
        blk_file *f = &m->f[i];
        uint32_t nl;
        if (n - at < 6) goto bad;
        f->blocks = get32(p + at);
        nl = get16(p + at + 4);
        at += 6;
        if (!nl || nl > 255 || n - at < nl || memchr(p + at, 0, nl) || !(f->name = (char *)malloc(nl + 1))) goto bad;
        memcpy(f->name, p + at, nl);
        f->name[nl] = 0;
        at += nl;
        f->first = b;
        if (f->blocks > m->blocks - b) goto bad;
        b += f->blocks;
    }
    if (b != m->blocks || n - at != (size_t)b * PER_BLOCK) goto bad;
    for (i = 0, b = 0; i < m->files; i++) {
        for (k = 0; k < m->f[i].blocks; k++, b++, at += PER_BLOCK) {
            blk *q = &m->b[b];
            q->hash = get32(p + at) | (uint64_t)get32(p + at + 4) << 32;
            q->size = get16(p + at + 8) | (uint32_t)p[at + 10] << 16;
            q->packed = get16(p + at + 11) | (uint32_t)p[at + 13] << 16;
            q->how = p[at + 14];
            if (!q->size || q->size > BLK_MOST || !q->packed || q->packed > blk_room(q->size) || q->how > 9) goto bad;
            m->f[i].size += q->size;
        }
    }
    return true;
bad:
    blk_map_free(m);
    return false;
}

uint8_t *blk_map_write(const blk_map *m, size_t *n)
{
    size_t size = HEAD + (size_t)m->blocks * PER_BLOCK, at = HEAD;
    uint32_t i;
    uint8_t *p;
    for (i = 0; i < m->files; i++) size += 6 + strlen(m->f[i].name);
    if (!(p = (uint8_t *)calloc(1, size))) return NULL;
    memcpy(p, MAGIC, 8);
    strncpy((char *)p + 8, zlibVersion(), 8);
    put32(p + 16, m->files);
    put32(p + 20, m->blocks);
    for (i = 0; i < m->files; i++) {
        const size_t nl = strlen(m->f[i].name);
        put32(p + at, m->f[i].blocks);
        put16(p + at + 4, (uint32_t)nl);
        memcpy(p + at + 6, m->f[i].name, nl);
        at += 6 + nl;
    }
    for (i = 0; i < m->blocks; i++, at += PER_BLOCK) {
        const blk *q = &m->b[i];
        put32(p + at, (uint32_t)q->hash);
        put32(p + at + 4, (uint32_t)(q->hash >> 32));
        put16(p + at + 8, q->size);
        p[at + 10] = (uint8_t)(q->size >> 16);
        put16(p + at + 11, q->packed);
        p[at + 13] = (uint8_t)(q->packed >> 16);
        p[at + 14] = q->how;
    }
    *n = size;
    return p;
}

void blk_map_free(blk_map *m)
{
    uint32_t i;
    for (i = 0; m->f && i < m->files; i++) free(m->f[i].name);
    free(m->f);
    free(m->b);
    memset(m, 0, sizeof(*m));
}

/* ------------------------------------------------------------------------------------------------------------- a block */

struct blk_packer {
    z_stream z;
};

/* (Deflate's own worst case, and the five bytes that each 64 KB of a block that is not packed have before them.) */
size_t blk_room(size_t size) { return size + (size >> 10) + 64; }

size_t blk_pack(blk_packer **k, int how, const uint8_t *in, size_t size, uint8_t *out)
{
    z_stream *z;
    if (!size || size > BLK_MOST) return 0;
    if (!how) {
        /* As it is, in deflate's stored blocks, of 65535 bytes at most: a byte that says so, the length, and the length again with its bits turned. */
        size_t at = 0, o = 0;
        while (at < size) {
            const uint32_t n = size - at < 65535 ? (uint32_t)(size - at) : 65535;
            out[o] = 0;
            put16(out + o + 1, n);
            put16(out + o + 3, ~n);
            memcpy(out + o + 5, in + at, n);
            o += 5 + n;
            at += n;
        }
        return o;
    }
    if (!*k) {
        if (!(*k = (blk_packer *)calloc(1, sizeof(blk_packer)))) return 0;
        if (deflateInit2(&(*k)->z, how, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
            free(*k);
            *k = NULL;
            return 0;
        }
    }
    z = &(*k)->z;
    /* (From nothing, as if it were the first; the level is another block's still, and nothing is there yet for a change of it to flush.) */
    if (deflateReset(z) != Z_OK || deflateParams(z, how, Z_DEFAULT_STRATEGY) != Z_OK) return 0;
    z->next_in = (Bytef *)in;
    z->avail_in = (uInt)size;
    z->next_out = out;
    z->avail_out = (uInt)blk_room(size);
    /* (Ended on a whole byte, with nothing of it left for the next one's: deflate's empty stored block.) */
    if (deflate(z, Z_SYNC_FLUSH) != Z_OK || z->avail_in || !z->avail_out) return 0;
    return (size_t)z->total_out;
}

void blk_packer_free(blk_packer *k)
{
    if (!k) return;
    deflateEnd(&k->z);
    free(k);
}

/* ------------------------------------------------------------------------------------------------- an entry's local header */

void blk_header(const blk_entry *e, uint8_t *h)
{
    const size_t nl = strlen(e->name);
    memset(h, 0, 30);
    put32(h, 0x04034b50);
    put16(h + 4, 20);
    put16(h + 8, 8);
    put32(h + 10, e->when);
    put32(h + 14, e->crc);
    put32(h + 18, e->packed);
    put32(h + 22, e->size);
    put16(h + 26, (uint32_t)nl);
    memcpy(h + 30, e->name, nl);
}
