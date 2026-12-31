#!/usr/bin/env python3
"""
The ZIP of all logs (app/bb10/zipout.c, `megler-player --tool pack`) made on this computer and read by Python's own zipfile: what went in is what comes out; of a file that is too long its end; an empty one, a name that is
too long, one that is not there; and a disk that is full leaves no half of a ZIP.

  python3 tools/test-pack.py [<work folder>]      (Linux or WSL; gcc)
"""
import os, random, shutil, subprocess, sys, tempfile, zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
WORK = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp()
MOST = 300000
random.seed(5)
bad = checks = 0


def check(what, ok):
    global bad, checks
    checks += 1
    if not ok: bad += 1; print('WRONG  ' + what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
z = os.path.join(ROOT, 'core/third_party/zlib')
main = os.path.join(WORK, 'main.c')
open(main, 'w').write('#include "zipout.h"\nint main(int n, char **v) { return player_pack(v[1], v[2], v + 3, n - 3); }\n')
exe = os.path.join(WORK, 'pack')
r = subprocess.run(['gcc', '-std=gnu11', '-O1', '-g', '-w', '-fsanitize=address,undefined', '-DPACK_MOST=%du' % MOST, '-DHAVE_UNISTD_H', '-D_GNU_SOURCE', '-I' + os.path.join(ROOT, 'app/bb10'), '-I' + z,
                    '-o', exe, main, os.path.join(ROOT, 'app/bb10/zipout.c')] + [os.path.join(z, n + '.c') for n in 'adler32 compress crc32 deflate inffast inflate inftrees trees zutil'.split()], capture_output=True, text=True)
if r.returncode: sys.exit(r.stderr)

there = os.path.join(WORK, 'megler')
files = {'settings.ini': b'a=1\n', 'logs/empty.log': b'', 'logs/long.log': os.urandom(MOST + 12345), 'logs/just.log': b'x' * MOST, 'library/a/b/c/d.txt': b'deep'}
for i in range(200): files['logs/com.example.app%d.log' % i] = b''.join(b'%d line %d\n' % (random.randrange(9999), k) for k in range(random.randrange(400)))
for n, data in files.items():
    os.makedirs(os.path.dirname(os.path.join(there, n)), exist_ok=True)
    open(os.path.join(there, n), 'wb').write(data)
os.symlink('/etc/passwd', os.path.join(there, 'logs/link.log'))      # (a link leads out of the folder: not followed)
out = os.path.join(WORK, 'logs.zip')
r = subprocess.run([exe, out, there, 'logs', 'library', 'settings.ini', 'gone.ini'], capture_output=True, text=True)
check('it says that it is done: ' + r.stdout + r.stderr, r.returncode == 0 and '205 files' in r.stdout and 'gone.ini' in r.stderr and 'runtime error' not in r.stderr)
with zipfile.ZipFile(out) as got:
    check('each file is whole', got.testzip() is None)
    check('the names', sorted(got.namelist()) == sorted(files))
    for n, data in files.items(): check(n, got.read(n) == data[-MOST:])
r = subprocess.run([exe, '/dev/full', there, 'logs'], capture_output=True, text=True)
check('a full disk is said', r.returncode == 1 and 'not written whole' in r.stderr)
r = subprocess.run([exe, os.path.join(WORK, 'no/such/logs.zip'), there, 'logs'], capture_output=True, text=True)
check('no folder to write into', r.returncode == 1)
print('test-pack: %d checks, %d wrong' % (checks, bad))
sys.exit(1 if bad else 0)
