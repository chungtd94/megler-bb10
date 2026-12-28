/* An HTTPS GET into a file (fetch.c). */
#ifndef PLAYER_FETCH_H
#define PLAYER_FETCH_H

/*
 * `url` into the file `out`, whose SHA-256 has to be `sum` (in hex; NULL: any); the authorities' folder, or NULL for the Android root's.
 * One line on stdout says how it went. 0: all of it is there; 1: it is not.
 */
int player_fetch(const char *url, const char *out, const char *sum, const char *authorities);

#endif
