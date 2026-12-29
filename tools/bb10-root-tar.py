#!/usr/bin/env python3
"""The Android root's tar, as the library's package has it: tools/bb10-root-tar.py <the root's folder> <the tar> (tools/bb10-android-root.sh).

The same files give the same tar to the byte, whenever and wherever it is made: in the order of their names, of nobody's, and each with a time that is made of what is in it. A newer
Megler's root has most of its files as they were, and an update downloads what differs (app/bb10/blocks.h). With the time of their last copy in it they all did.

(The time is not one for all of them: Megler tells a file of the root from another by its size and its time.)
"""
import hashlib, io, os, sys, tarfile

SINCE, SPAN = 1600000000, 1 << 27               # September 2020, and four years of seconds from then


def tar(root, out):
    names = ['.']
    for d, ds, fs in os.walk(root):
        rel = os.path.relpath(d, root).replace(os.sep, '/')
        names += [('./' + rel + '/' if rel != '.' else './') + n for n in ds + fs]
    size = 0
    with tarfile.open(out, 'w', format=tarfile.GNU_FORMAT) as t:
        for n in sorted(names):
            path = os.path.join(root, n)
            i = tarfile.TarInfo(n)
            if os.path.isdir(path):
                i.type, i.mode, i.mtime = tarfile.DIRTYPE, 0o755, SINCE
                t.addfile(i)
                continue
            with open(path, 'rb') as f: data = f.read()
            i.size, i.mode = len(data), 0o644
            i.mtime = SINCE + int.from_bytes(hashlib.sha256(data).digest()[:4], 'big') % SPAN
            t.addfile(i, io.BytesIO(data))
            size += len(data)
    print('%s: %d files and folders, %.1f MB' % (out, len(names), size / 1048576))


if len(sys.argv) != 3 or not os.path.isdir(sys.argv[1]): sys.exit(__doc__)
tar(sys.argv[1], sys.argv[2])
