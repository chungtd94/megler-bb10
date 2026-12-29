/* The Android root out of its tar (untar.c). */
#ifndef PLAYER_UNTAR_H
#define PLAYER_UNTAR_H

#include <stdbool.h>

/*
 * `tar` into the folder `to`, which is there and empty; what the folder `from` has already (NULL: nothing) is not unpacked again. One line on stdout says how it went.
 * 0: all of it is there; 1: it is not.
 */
int player_untar(const char *tar, const char *to, const char *from);

/*
 * The root's large files, which the package has as files, in `folder` (tools/bb10-root-split.py): each in the new root `to` by a second name. `list` says of each its time, its size and its name. BlackBerry 10's installer
 * leaves a package's files to its own app alone, and with the time it put them there: root gives them the rights and the times they are to have. What gets no second name is copied. One line on stdout says how it went;
 * 0: all of them are there; 1: they are not.
 */
int player_links(const char *folder, const char *list, const char *to);

/*
 * The root in use, `root`, which is whole, brought up to the one that `tar` and those large files make: what is other in it is made beside its place first, then its mark that it is whole (.megler-stamp) goes and all of
 * them are put there; files that a newer root has not go. Whoever asks makes the mark again. 0: done; 1: it is not, and where the mark is still there nothing of the root was changed.
 */
int player_root_update(const char *tar, const char *folder, const char *list, const char *root);
/* A script run as root (tool.c); false where there is no way to root. */
bool player_root(const char *script);

#endif
