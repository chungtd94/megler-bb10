/*
 * app/bb10/ended.h on a PC: what the note of an app's run before says of its end.
 *
 *   gcc -Wall -Icore/include -Iapp/bb10 tools/ended-test.c -o /tmp/ended-test && /tmp/ended-test <an empty folder>
 */
#include "ended.h"

#include <string.h>

static int g_checks, g_failed;

static void is(int got, int wanted, const char *what)
{
    g_checks++;
    if (got == wanted) return;
    g_failed++;
    printf("FAIL %s: %d, not %d\n", what, got, wanted);
}

static int there(const char *folder)
{
    char path[1100];
    ended_path(path, sizeof(path), folder);
    return access(path, F_OK) == 0;
}

static void text(const char *folder, const char *s)
{
    char path[1100];
    FILE *f;
    ended_path(path, sizeof(path), folder);
    f = fopen(path, "w");
    if (f) fputs(s, f), fclose(f);
}

int main(int argc, char **argv)
{
    const char *d = argc > 1 ? argv[1] : ".";
    const long long day = 1798600000;
    ended_note(d, ENDED_NO_NOTE, 0, 0);
    is(ended_how(d, 1000, day), MEGLER_ENDED_OTHERWISE, "an app that never ran");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    is(there(d), 1, "a note while it is out of sight");
    is(ended_how(d, 1005, day + 5), MEGLER_ENDED_UNSEEN, "ended out of sight, seconds ago");
    is(there(d), 0, "the note goes as it is read");
    is(ended_how(d, 1006, day + 6), MEGLER_ENDED_OTHERWISE, "and counts once");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    is(ended_how(d, 1000 + 3 * 86400, day + 3 * 86400), MEGLER_ENDED_UNSEEN, "ended out of sight, days ago");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    is(ended_how(d, 1600, day + 600 + 200), MEGLER_ENDED_UNSEEN, "the day's clock set right by three minutes meanwhile");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    is(ended_how(d, 90, day + 4000), MEGLER_ENDED_OTHERWISE, "the phone started anew: its clock says less");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    is(ended_how(d, 5000, day + 90000), MEGLER_ENDED_OTHERWISE, "the phone started anew, and longer ago than before");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    ended_note(d, ENDED_NO_NOTE, 1010, day + 10);
    is(ended_how(d, 1020, day + 20), MEGLER_ENDED_OTHERWISE, "seen again, and ended in front");
    ended_note(d, ENDED_OUT_OF_SIGHT, 1000, day);
    ended_note(d, ENDED_CLOSED, 1010, day + 10);
    is(ended_how(d, 1020, day + 20), MEGLER_ENDED_BY_USER, "closed by its user while it was out of sight");
    ended_note(d, ENDED_CLOSED, 1000, day);
    is(ended_how(d, 60, day + 700), MEGLER_ENDED_BY_USER, "closed by its user, and the phone started anew");
    text(d, "");
    is(ended_how(d, 1020, day), MEGLER_ENDED_OTHERWISE, "an empty note");
    text(d, "h 12");
    is(ended_how(d, 1020, day), MEGLER_ENDED_OTHERWISE, "half a note");
    text(d, "x 1000 1798600000\n");
    is(ended_how(d, 1020, day + 20), MEGLER_ENDED_OTHERWISE, "a note of another kind");
    is(there(d), 0, "none is left");
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
