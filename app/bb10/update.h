/* A newer Megler's package downloaded in part (update.c). */
#ifndef PLAYER_UPDATE_H
#define PLAYER_UPDATE_H

/*
 * The package at `url`, of `size` bytes and of the SHA-256 `sum` (both as GitHub says), into the file `out`: what of it the Megler installed here has in its own package's
 * folder `installed` (app/native) is made of that, and the rest is downloaded; all of it is, where that cannot be. While it goes on, lines on stdout say how far it is:
 *
 *   part: <bytes that have come> <bytes to come> <the package's>
 *   put: <percent of the new package put together>
 *   whole: <why it is downloaded whole after all>; how far it is then, the file's size says
 *
 *   room: <the phone's free bytes> <the bytes it needs>, where it has not the room
 *
 * and one at the end how it went. 0: all of it is there; 1: it is not.
 *
 * With `files`, a folder, it is tried first without the package: the files alone that are others than the installed Megler's are made there, each under its name in the package, and
 * `files`/files.txt says of them how they are put in the installed ones' place, by root (tool.c, put-in-place). Then that file is there at the end, and `out` is not. Where that
 * cannot be, a line says so ("package: <why>"), and the package is made as above.
 */
int player_update(const char *url, const char *out, const char *sum, long long size, const char *installed, const char *authorities, const char *files);

#endif
