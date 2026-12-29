#!/usr/bin/env python3
"""The Android root unpacked over the one before (app/bb10/untar.c, tools/bb10-root-tar.py) tried on a PC, in WSL or Linux:

    python3 tools/test-untar.py [a folder to work in [the root's tar]]

Folders are made here, packed by tools/bb10-root-tar.py and unpacked by the player's code, with the root before beside it and without: what is there then has to be what went in, a file that
did not change the same file as before, and a tar that is cut short or damaged has to be refused.
"""
import filecmp, os, random, shutil, sys, tarfile
from fetchtest import ROOT, RUN, WORK, program, run

rnd, bad = random.Random(5), 0
main = os.path.join(WORK, 'main-untar.c')
open(main, 'w').write('''#include "untar.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* (Root is this user here; and with NOROOT there is none.) */
bool player_root(const char *script) { FILE *p = getenv("NOROOT") ? NULL : popen("sh", "w"); if (!p) return false; fputs(script, p); return pclose(p) == 0; }
int main(int c, char **v)
{
    if (!strcmp(v[1], "root-update")) return player_root_update(v[2], v[3], v[4], v[5]);
    return !strcmp(v[1], "links") ? player_links(v[2], v[3], v[4]) : player_untar(v[1], v[2], c > 3 ? v[3] : 0);
}
''')
exe = program('untar', '-I' + ROOT + '/app/bb10', main, ROOT + '/app/bb10/untar.c')


def fresh(name):
    d = os.path.join(WORK, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    return d


def write(d, files):
    for n, x in files.items():
        os.makedirs(os.path.dirname(os.path.join(d, n)), exist_ok=True)
        open(os.path.join(d, n), 'wb').write(x)


def names(d): return sorted(os.path.relpath(os.path.join(a, n), d) for a, ds, fs in os.walk(d) for n in ds + fs)


def pack(d):
    code, said = run('python3', ROOT + '/tools/bb10-root-tar.py', d, d + '.tar')
    if code: sys.exit(said)
    return d + '.tar'


def case(what, tar, folder, before=None, same=None, good=True):
    """`folder`: what has to come out; `same`: so many files have to be the very files of `before`."""
    global bad
    to = fresh('to')
    code, said = run(*RUN, exe, tar, to, *([before] if before else []))
    ok = (code == 0) == good and 'Sanitizer' not in said and 'runtime error' not in said
    if ok and good:
        all_ = names(folder)
        ok = names(to) == all_ and all(os.path.isdir(os.path.join(to, n)) or filecmp.cmp(os.path.join(to, n), os.path.join(folder, n), False) for n in all_)
        t = {m.name[2:]: m for m in tarfile.open(tar)}
        ok = ok and all(os.path.isdir(os.path.join(to, n)) or int(os.stat(os.path.join(to, n)).st_mtime) == t[n].mtime for n in all_)
        if before: is_ = sum(os.path.exists(os.path.join(before, n)) and os.path.samefile(os.path.join(to, n), os.path.join(before, n)) for n in all_ if os.path.isfile(os.path.join(to, n)))
        if same is not None: ok = ok and is_ == same
    if not ok: bad += 1
    print('%s %-46s %s' % ('  ok ' if ok else 'WRONG', what, said.strip()[-200:]))
    return to


def keep(to, name):
    d = os.path.join(WORK, name)
    shutil.rmtree(d, ignore_errors=True)
    os.rename(to, d)
    return d


if len(sys.argv) > 2:                            # the real one, by itself and over itself
    real = fresh('real')
    with tarfile.open(sys.argv[2]) as t: t.extractall(real, filter='data')
    n = sum(os.path.isfile(os.path.join(real, x)) for x in names(real))
    first = keep(case('the real one', sys.argv[2], real), 'before')
    case('the real one, over itself', sys.argv[2], real, first, n)
    sys.exit(1 if bad else 0)

old = {'framework/boot.oat': rnd.randbytes(700_000), 'framework/arm/boot.id': b'one', 'empty': b'', 'fonts/a.ttf': rnd.randbytes(511), 'fonts/b.ttf': rnd.randbytes(512), 'fonts/c.ttf': rnd.randbytes(513),
       'big': rnd.randbytes(1_000_003), '/'.join(['a-folder-with-a-long-name'] * 5) + '/file': b'far away', 'gone': b'gone', 'x' * 99: b'99', 'y' * 98: b'98', 'z' * 100: b'100'}
new = dict(old)
del new['gone']
new['framework/arm/boot.id'] = b'two'            # as long as before
new['fonts/b.ttf'] = rnd.randbytes(512)
new['more/of/it'] = b'new'
were, are = fresh('were'), fresh('are')
write(were, old), write(are, new)
os.makedirs(are + '/no-files-in-it')
tar_old, tar_new = pack(were), pack(are)
first = keep(case('unpacked', tar_old, were), 'before')
case('over the one before', tar_new, are, first, len(new) - 3)
case('over itself', tar_old, were, first, len(old))
case('over nothing', tar_new, are, os.path.join(WORK, 'nowhere'), 0)
os.utime(first + '/big', (1, 1))
case('a file of another time is unpacked', tar_old, were, first, len(old) - 1)
os.unlink(first + '/big'), os.makedirs(first + '/big')
case('a folder where the file was', tar_old, were, first, len(old) - 1)
data = open(tar_new, 'rb').read()
cut = os.path.join(WORK, 'cut.tar')
for n in (0, 100, 512, 600, 5000, len(data) // 2):
    open(cut, 'wb').write(data[:n])
    case('cut short at %d' % n, cut, are, good=False)
for i in range(20):
    k = bytearray(data)
    k[rnd.randrange(100)] ^= 1 << rnd.randrange(8)  # in the first header
    open(cut, 'wb').write(k)
    code, said = run(*RUN, exe, cut, fresh('to'))
    if not code or 'Sanitizer' in said: bad += 1; print('WRONG a damaged header taken: ' + said[-600:])
with tarfile.open(cut, 'w', format=tarfile.GNU_FORMAT) as t:
    i = tarfile.TarInfo('./../out'); t.addfile(i)
case('a name that leads out', cut, are, good=False)
with tarfile.open(cut, 'w', format=tarfile.GNU_FORMAT) as t:
    i = tarfile.TarInfo('./link'); i.type, i.linkname = tarfile.SYMTYPE, '/etc'; t.addfile(i)
case('a link', cut, are, good=False)
# The root as the package has it: its large files apart (tools/bb10-root-split.py).
stage, whole = fresh('stage'), fresh('whole')
write(whole, {'framework/boot.oat': rnd.randbytes(300_000), 'framework/arm/a b.art': rnd.randbytes(200_000), 'lib/libone.so': rnd.randbytes(65_536), 'lib/small.so': rnd.randbytes(65_535), 'etc/hosts': b'x',
              "voices/!v/Al'ex": rnd.randbytes(90_000), 'empty/none': b''})
code, said = run('python3', ROOT + '/tools/bb10-root-split.py', pack(whole), stage)
if code: sys.exit(said)


def links(what, want='', noroot=False, change=None, good=True, copies=0, set_=None):
    global bad
    to = fresh('linked')
    code, said = run(*RUN, exe, stage + '/android-root.tar', to)
    if change: change()
    env = dict(os.environ, NOROOT='1') if noroot else None
    code2, said2 = run(*RUN, exe, 'links', stage + '/android-large', stage + '/android-large.txt', to, env=env) if env else run(*RUN, exe, 'links', stage + '/android-large', stage + '/android-large.txt', to)
    same = names(to) == names(whole) and all(open(os.path.join(to, n), 'rb').read() == open(os.path.join(whole, n), 'rb').read() for n in names(whole) if os.path.isfile(os.path.join(whole, n)))
    times = {i.name[2:]: i.mtime for i in tarfile.open(whole + '.tar').getmembers() if i.isfile()}
    same = same and all(int(os.stat(os.path.join(to, n)).st_mtime) == w and os.stat(os.path.join(to, n)).st_mode & 4 for n, w in times.items())
    one = sum(os.stat(os.path.join(to, n)).st_nlink > 1 for n in times if os.path.exists(os.path.join(to, n)))
    ok = code == 0 and (code2 == 0) == good and (not good or same and one == 2 - copies) and want in said2 and 'Sanitizer' not in said2 and 'runtime error' not in said2
    if not ok: bad += 1
    print('%s %-60s %s' % ('  ok ' if ok else 'WRONG', what, said2.strip()[-150:]))


large = sorted(names(stage + '/android-large'))
print('  large:', [n for n in large if '.' in n])


def rights(mode, time=None):
    for n in large:
        p = os.path.join(stage, 'android-large', n)
        if os.path.isfile(p): os.chmod(p, mode), os.utime(p, (time, time) if time else None)


links('its large files by second names', '0 had other rights')
links('with the rights and the times that an installer leaves', '2 had other rights', change=lambda: rights(0o660))
links('once more', '0 had other rights')
links('with no way to root', '2 of them copied', noroot=True, change=lambda: rights(0o660), copies=2)
links('and then with one', '0 of them copied')
links('one of another size', 'is not as the package had it', change=lambda: open(stage + '/android-large/lib/libone.so', 'ab').write(b'x'), good=False)

# The root in use made a newer one: only what is other in it.
one = {'framework/boot.oat': rnd.randbytes(300_000), 'framework/arm/a.art': rnd.randbytes(200_000), 'lib/libone.so': rnd.randbytes(65_536), 'lib/small.so': rnd.randbytes(65_535), 'lib/old.so': b'old', 'gone/for/good': b'x',
       'gone/large.bin': rnd.randbytes(70_000), 'etc/hosts': b'127.0.0.1', 'empty': b''}
one.update({'fonts/%d.ttf' % i: rnd.randbytes(100 + i) for i in range(20)})
two = dict(one)
for n in ('lib/old.so', 'gone/for/good', 'gone/large.bin'): del two[n]
two['framework/boot.oat'] = rnd.randbytes(300_000)      # as large as before
two['lib/small.so'] = rnd.randbytes(65_535)
two['fonts/3.ttf'] = b'another'
two['new/folder/large.bin'] = rnd.randbytes(80_000)
two['new/folder/small'] = b'small'


def staged(files, name):
    whole_, stage_ = fresh(name + '-whole'), fresh(name)
    write(whole_, files)
    code, said = run('python3', ROOT + '/tools/bb10-root-split.py', pack(whole_), stage_)
    if code: sys.exit(said)
    return stage_, {i.name[2:]: i.mtime for i in tarfile.open(whole_ + '.tar').getmembers() if i.isfile()}


def update(what, want, stage_, files, times, good=True, whole_as_it_was=False, before=None, change=None):
    """The root of `one` updated by `stage_`: it has to be `files` then; or, where it is refused with its mark still there, as it was."""
    global bad
    to = fresh('in-use')
    first, _ = before or staged(one, 'first')
    for a in ((exe, first + '/android-root.tar', to), (exe, 'links', first + '/android-large', first + '/android-large.txt', to)):
        code, said = run(*RUN, *a)
        if code: sys.exit(said)
    open(to + '/.megler-stamp', 'w').write('one')
    open(to + '/.nomedia', 'w').close()
    if change: change(to)
    was = {n: os.stat(os.path.join(to, n)).st_ino for n in names(to)}
    code, said = run(*RUN, exe, 'root-update', stage_ + '/android-root.tar', stage_ + '/android-large', stage_ + '/android-large.txt', to)
    ok = (code == 0) == good and want in said and 'Sanitizer' not in said and 'runtime error' not in said and not [n for n in names(to) if n.endswith('.new')]
    if ok and good:
        there = [n for n in names(to) if os.path.isfile(os.path.join(to, n))]
        ok = there == sorted(list(files) + ['.nomedia']) and all(open(os.path.join(to, n), 'rb').read() == b for n, b in files.items())
        ok = ok and all(int(os.stat(os.path.join(to, n)).st_mtime) == w and os.stat(os.path.join(to, n)).st_mode & 4 for n, w in times.items()) and ('gone/for/good' in files or not os.path.exists(to + '/gone'))
        ok = ok and all(os.path.samefile(os.path.join(to, n), os.path.join(stage_, 'android-large', n)) for n in files if os.path.exists(os.path.join(stage_, 'android-large', n)))
        ok = ok and all(was[n] == os.stat(os.path.join(to, n)).st_ino for n in files if one.get(n) == files[n] and not os.path.exists(os.path.join(stage_, 'android-large', n)))
    if ok and whole_as_it_was: ok = {n: os.stat(os.path.join(to, n)).st_ino for n in names(to)} == was
    if not ok: bad += 1
    print('%s %-60s %s' % ('  ok ' if ok else 'WRONG', what, said.strip()[-150:]))


second, when = staged(two, 'second')
update('the root in use made a newer one', '5 of them others', second, two, when)
same_, when_ = staged(one, 'same')
update('the same root, of another package', '0 of them others, 0 MB, and 4 the package\'s again', same_, one, when_)
first_ = staged(one, 'first')
update('the same root, of its own package', '0 of them others, 0 MB, and 0 the package\'s again; 0 gone', first_[0], one, first_[1], before=first_)
third = {n: rnd.randbytes(len(b) + 1) for n, b in one.items()}
update('a root that is another: refused, and as it was', 'a new one is made', staged(third, 'third')[0], third, None, good=False, whole_as_it_was=True)
data = open(second + '/android-root.tar', 'rb').read()
open(second + '/android-root.tar', 'wb').write(data[:len(data) // 2])
update('a tar that is cut short: refused, and as it was', 'cut short', second, two, None, good=False, whole_as_it_was=True)
open(second + '/android-root.tar', 'wb').write(data)
os.rename(second + '/android-large/framework/boot.oat', second + '/away')
update('a large file that is not there: refused, and as it was', 'is not as the package had it', second, two, None, good=False, whole_as_it_was=True)
os.rename(second + '/away', second + '/android-large/framework/boot.oat')


def folder_there(to): os.unlink(to + '/fonts/3.ttf'), os.makedirs(to + '/fonts/3.ttf/full')


update('a folder where a file is to be: refused, no longer whole', 'cannot be put there', second, two, None, good=False, change=folder_there)
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(1 if bad else 0)
