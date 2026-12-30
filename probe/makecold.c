/*
 * Files made cold: in nobody's memory, as after the phone has had other things to do. A file's pages go with its last view (resident.c), so each is looked at and let go of; and what
 * the file system keeps of it goes as others are read.
 *
 *   makecold <a file of 200 MB or more, read for that> <file>...
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    char *b = malloc(1 << 20);
    int i, fd, n = 0;
    for (i = 2; i < argc; i++) {
        void *v;
        if ((fd = open(argv[i], O_RDONLY)) < 0) continue;
        v = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
        if (v != MAP_FAILED) { munmap(v, 4096); n++; }
        close(fd);
    }
    fd = open(argv[1], O_RDONLY);
    for (i = 0; i < 300 && read(fd, b, 1 << 20) > 0; i++) { }
    printf("%d files let go of, %d MB of another read\n", n, i);
    return 0;
}
