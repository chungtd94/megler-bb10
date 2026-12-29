#!/usr/bin/env python3
"""The Android root as the library's package has it: tools/bb10-root-split.py <the root's tar> <the package's folder> (tools/build-library-qnx.sh).

Of 724 files 136 have all but 3 of the root's 366 MB. Those are files of the package, android-large/, and the phone's root has them by a second name (app/bb10/untar.c, player_links): unpacked of a tar
in the package they were there twice, and an update that changed one of them wrote both anew. The others stay in the tar, android-root.tar, with all the folders. android-large.txt says of each large one its time,
as the tar had it, made of what is in it (tools/bb10-root-tar.py), its size and its name.
"""
import os, re, shutil, sys, tarfile

LARGE = 64 << 10
if len(sys.argv) != 3: sys.exit(__doc__)
source, to = sys.argv[1:]
folder = os.path.join(to, 'android-large')
shutil.rmtree(folder, ignore_errors=True)
lines, small = [], 0
with tarfile.open(source) as t, tarfile.open(os.path.join(to, 'android-root.tar'), 'w', format=tarfile.GNU_FORMAT) as rest:
    for m in t.getmembers():
        name = m.name[2:] if m.name.startswith('./') else m.name
        # (A name that BlackBerry's packager or its installer might not take stays in the tar.)
        if m.isfile() and m.size >= LARGE and re.match(r'^[A-Za-z0-9._+-]+(/[A-Za-z0-9._+-]+)*$', name):
            path = os.path.join(folder, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'wb') as f: shutil.copyfileobj(t.extractfile(m), f, 1 << 20)
            os.utime(path, (m.mtime, m.mtime))
            lines.append('%d %d %s\n' % (m.mtime, m.size, name))
        else:
            rest.addfile(m, t.extractfile(m) if m.isfile() else None)
            small += m.size if m.isfile() else 0
with open(os.path.join(to, 'android-large.txt'), 'w', newline='\n') as f: f.writelines(lines)
print('the root: %d large files, %.1f MB, and %.1f MB in its tar' % (len(lines), sum(int(l.split()[1]) for l in lines) / 1048576, small / 1048576))
