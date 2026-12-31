/* A ZIP written file by file (zipout.c): an app's package (tool.c, tool_bar) and all of Megler's logs (`--tool pack`). */
#ifndef PLAYER_ZIPOUT_H
#define PLAYER_ZIPOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct zip_entry {
    char name[256];
    uint32_t crc, csize, size, offset;
    uint16_t method;
} zip_entry;

typedef struct zip_out {
    FILE *f;
    zip_entry *e;
    int n, cap;
    bool failed;
} zip_out;

/* `z->f`, the open file, is the caller's; the rest begins as nothing (memset). */
void zip_add(zip_out *z, const char *name, const uint8_t *data, size_t size);
bool zip_finish(zip_out *z);

/*
 * These files and folders of `folder`, with all that is in them, into the new ZIP `out`. One that cannot be read is left out, and said on stderr. 0: the ZIP is there; 1: it is not, and nothing is left of it.
 */
int player_pack(const char *out, const char *folder, char *const *names, int count);

#endif
