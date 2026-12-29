/*
 * A package's files by blocks: what a newer Megler's package has in common with the one that is installed, so that an update downloads what
 * differs (update.c). It is what AppxBlockMap.xml is to the packages of Megler for Windows 10 Mobile, which a BAR has nothing like: a file of
 * the package itself, blocks.map, made as the package is (tools/bar-blocks.c).
 *
 * Each file of the package is cut into blocks where its content says so and not at every so many bytes: something put in or taken out in the
 * middle of a file moves the cuts behind it along, and the blocks after it are the old ones. A block is packed on its own -- its packed bytes
 * depend on its bytes and on how it is packed, and on nothing before it --, and the blocks' packed bytes one behind the other, with two bytes
 * at the end, are the raw deflate stream that a ZIP archive's entry is. So a phone that has the block unpacked, in the files of the Megler
 * installed on it, makes the same packed bytes of it, and the new package comes together byte for byte as GitHub has it, with no package of
 * before kept for it.
 */
#ifndef PLAYER_BLOCKS_H
#define PLAYER_BLOCKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The map's name in the package (native/ in the BAR, app/native/ where it is installed). */
#define BLK_MAP "blocks.map"
/* No block is longer. */
#define BLK_MOST (512u << 10)

typedef struct blk {
    uint64_t hash;                 /* the first eight bytes of its SHA-256 */
    uint32_t size, packed;
    uint8_t how;                   /* 0: as it is (it does not get smaller); else deflate's level */
} blk;

typedef struct blk_file {
    char *name;                    /* in the package's folder, native/: "android-root.tar", "google/Phonesky.apk" */
    uint64_t size;
    uint32_t first, blocks;        /* its blocks, in blk_map.b */
} blk_file;

typedef struct blk_map {
    blk *b;
    blk_file *f;
    uint32_t blocks, files;
} blk_map;

/* A map's bytes read; false (and nothing to free) where they are none, or of a deflate that is not this one. */
bool blk_map_read(blk_map *m, const uint8_t *p, size_t n);
/* A map's bytes (free()); NULL where there is no memory. */
uint8_t *blk_map_write(const blk_map *m, size_t *n);
void blk_map_free(blk_map *m);

/* What a block of `size` bytes takes at most, packed. */
size_t blk_room(size_t size);
/* One block packed; 0 where it could not be. `k` is kept between them (blk_packer_free at the end), one for each thread. */
typedef struct blk_packer blk_packer;
size_t blk_pack(blk_packer **k, int how, const uint8_t *in, size_t size, uint8_t *out);
void blk_packer_free(blk_packer *k);

/* What stands behind a file's last block: the deflate stream's end, an empty last block. */
#define BLK_END "\x03\x00"
#define BLK_END_SIZE 2

/* A ZIP archive's entry, and its local header as tools/bar-blocks.c writes it: no extra field, its sizes in it, nothing behind the data. */
typedef struct blk_entry {
    char name[256];
    uint32_t when;                 /* the file's time and date, as DOS has them */
    uint32_t crc, packed, size, offset;
} blk_entry;
#define BLK_HEADER(name) (30 + strlen(name))
void blk_header(const blk_entry *e, uint8_t *out);

#endif
