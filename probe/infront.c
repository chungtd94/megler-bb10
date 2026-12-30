/*
 * An app in front of its user, as the compiles take one for (app/bb10/aot.c): the lock on aot/in-front.lock with a name, for so many seconds, without a window. For trying how a compile gives way.
 *
 *   infront <package> <seconds>
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    struct flock l;
    struct stat s;
    int fd, i, n = argc > 2 ? atoi(argv[2]) : 10;
    if (argc < 2 || (fd = open("/accounts/1000/shared/misc/megler/aot/in-front.lock", O_RDWR | O_CREAT, 0664)) < 0) return 1;
    memset(&l, 0, sizeof(l));
    l.l_type = F_RDLCK;
    l.l_whence = SEEK_SET;
    if (fcntl(fd, F_SETLK, &l) != 0) return 2;
    if (pwrite(fd, argv[1], strlen(argv[1]), 0) > 0) ftruncate(fd, (off_t)strlen(argv[1]));
    for (i = 0; i < n; i++) {
        stat("/proc", &s);
        printf("%s in front, %d s; %u MB to give\n", argv[1], i, (unsigned)(s.st_size >> 20));
        fflush(stdout);
        sleep(1);
    }
    return 0;
}
