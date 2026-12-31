/*
 * How an app's run before this one ended, for the core to bring the app back on the page it was on (megler_run_config.ended_unseen, megler.KeptTask).
 *
 * BlackBerry 10 ends an app that is out of sight when it wants the memory, without a word: the app hears nothing of it, and nor does its next run. So a note lies in the app's data folder from the
 * moment it is out of sight until it is seen again. One that is there as the app starts is of a run that was ended so -- unless the phone was started anew since, after which Android too has no page to
 * come back to. An app that its user closes (NAVIGATOR_EXIT) leaves a note of that, and begins at its first page. One that ends itself, or by a fault of its own, leaves none.
 *
 * A note is a letter, the seconds since the phone's start and those of the day as it was written. Apart from the player for tools/ended-test.c.
 */
#ifndef MEGLER_BB10_ENDED_H
#define MEGLER_BB10_ENDED_H

#include "megler.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { ENDED_NO_NOTE = 0, ENDED_OUT_OF_SIGHT = 'h', ENDED_CLOSED = 'u' };

static void ended_path(char *path, size_t cap, const char *folder) { snprintf(path, cap, "%s/ended", folder); }

/* The note as it is to be from now on, `up` seconds after the phone's start, `day` by the clock. */
static void ended_note(const char *folder, int what, long up, long long day)
{
    char path[1100];
    FILE *f;
    ended_path(path, sizeof(path), folder);
    if (what == ENDED_NO_NOTE) {
        unlink(path);
        return;
    }
    f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%c %ld %lld\n", what, up, day);
    fclose(f);
}

/* MEGLER_ENDED_*, by the note of the run before, which goes with it. */
static int ended_how(const char *folder, long up, long long day)
{
    char path[1100], what = 0;
    long was_up = 0;
    long long was_day = 0;
    int n = 0;
    FILE *f;
    ended_path(path, sizeof(path), folder);
    f = fopen(path, "r");
    if (!f) return MEGLER_ENDED_OTHERWISE;
    n = fscanf(f, "%c %ld %lld", &what, &was_up, &was_day);
    fclose(f);
    unlink(path);
    if (n != 3) return MEGLER_ENDED_OTHERWISE;
    if (what == ENDED_CLOSED) return MEGLER_ENDED_BY_USER;
    /* (The phone was started again where its clock says less than it did, or where another time has passed by it than by the day's: five minutes are for a day's clock that was set right.) */
    if (what != ENDED_OUT_OF_SIGHT || up < was_up || llabs(day - was_day - (up - was_up)) > 300) return MEGLER_ENDED_OTHERWISE;
    return MEGLER_ENDED_UNSEEN;
}

#endif
