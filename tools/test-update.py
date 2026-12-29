#!/usr/bin/env python3
"""A newer Megler's package downloaded in part (app/bb10/update.c, app/bb10/blocks.c, tools/bar-blocks.c) tried on a PC, in WSL or Linux:

    python3 tools/test-update.py [a folder to work in]
    python3 tools/test-update.py <a folder to work in> <a package's files> <BAR>   the same with real ones: how long it takes, and what is downloaded

(MEGLER_TEST_CC=arm-linux-gnueabihf-gcc MEGLER_TEST_RUN="qemu-arm -L /usr/arm-linux-gnueabihf": what runs on the phone built for its kind of processor.)

Small packages are made here as tools/build-library-qnx.sh makes a BAR, one with much in common with the other, and the newer one is asked for from HTTPS servers of
this script's own that give parts of it: whole and cut short, over one connection and many, slowly, from another address, and not at all. What comes out has to be the
newer package to the byte, and to have been downloaded in part where that can be. And in place: the files that changed alone, put among the installed ones by the script that root runs on
the phone (app/bb10/tool.c, tool_put), also one that is ended at each of its steps and begun again; what is installed then has to be what the newer package has.
"""
import hashlib, io, os, random, re, shutil, subprocess, sys, time, zipfile
from http.server import BaseHTTPRequestHandler

from fetchtest import BEAR, ROOT, RUN, SHORT, WORK, ZLIB, authority, bearssl, program, run, serve, zlib

random.seed(11)
REAL = sys.argv[2:4] if len(sys.argv) > 3 else None
FILES = {}                                      # what the servers have, by name
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')  # (bar-blocks does one thing and ends: it gives nothing back)


def words(n, seed):
    r = random.Random(seed)
    some = [bytes(r.choices(b'abcdefghijklmnopqrstuvwxyz', k=r.randint(2, 11))) for _ in range(900)]
    out = bytearray()
    while len(out) < n: out += r.choice(some) + b' '
    return bytes(out[:n])


def manifest(files, asks='access_shared,access_internet'):
    version = files.get('version.txt', b'?').decode().strip()
    return ('Archive-Manifest-Version: 1.5\nArchive-Created-By: BlackBerry Elf BAR Packager 1.11\n\nPackage-Name: megler.library\nPackage-Version: %s\nPackage-Version-Id: test%s\n\n'
            'Application-Name: Megler\nApplication-Version: %s\n\nEntry-Point-User-Actions: %s\n\n' % (version, version[::-1], version, asks) +
            ''.join('Archive-Asset-Name: native/%s\nArchive-Asset-SHA-512-Digest: %s\n\n' % (n, hashlib.sha512(x).hexdigest()) for n, x in files.items()))


def package(name, files, pack=True, mapped=True, **asks):
    """A folder of files, as they are installed, with their map; and the BAR of them, packed by blocks or as BlackBerry's packager leaves it."""
    d, bar = os.path.join(WORK, name), os.path.join(WORK, name + '.bar')
    shutil.rmtree(d, ignore_errors=True)
    for n, data in files.items():
        os.makedirs(os.path.dirname(os.path.join(d, n)), exist_ok=True)
        open(os.path.join(d, n), 'wb').write(data)
    open(os.path.join(d, 'bar-descriptor.xml'), 'w').write('<qnx/>')
    if mapped:
        code, said = run(blocks, 'map', d, os.path.join(d, 'blocks.map'), env=ENV)
        if code: sys.exit(said)
    with zipfile.ZipFile(bar + '.packager', 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('META-INF/MANIFEST.MF', manifest(files, **asks))
        for n in (['blocks.map'] if mapped else []) + sorted(files, reverse=True) + ['bar-descriptor.xml']: z.write(os.path.join(d, n), 'native/' + n)
    if pack and mapped:
        code, said = run(blocks, 'pack', bar + '.packager', bar, env=ENV)
        if code: sys.exit(said)
        with zipfile.ZipFile(bar) as z:
            if z.testzip() or {n: z.read('native/' + n) for n in files} != files: sys.exit('bar-blocks: not the files that went in')
    else: shutil.copy(bar + '.packager', bar)
    FILES[name] = open(bar, 'rb').read()
    return d


class Server(BaseHTTPRequestHandler):
    asked, connections = [], set()
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a): pass

    def head(self, code, headers):
        self.send_response(code)
        for k, v in headers.items(): self.send_header(k, v)
        self.end_headers()

    def cut(self):
        self.wfile.flush()
        self.close_connection = True
        self.connection.close()

    def do_GET(self):
        parts, range_ = self.path.split('/')[1:], re.match(r'bytes=(\d+)-(\d*)$', self.headers.get('Range') or '')
        what, name = parts[0], parts[-1]
        Server.asked.append((self.path, range_ and range_.group(0)))
        Server.connections.add(self.client_address)
        times = sum(1 for a in Server.asked if a[0] == self.path)
        if what == 'to':
            self.head(302, {'Location': 'https://localhost:%d/%s' % (self.server.server_port, '/'.join(parts[1:])), 'Content-Length': 0})
            return
        data = FILES[name]
        n = len(data)
        a, b = (int(range_.group(1)), int(range_.group(2) or n - 1)) if range_ else (0, n - 1)
        if what == 'gone' or what == 'expired' and times % 3 == 0:
            self.head(404 if what == 'gone' else 403, {'Content-Length': 0})
            return
        if what == 'noparts' or not range_:
            self.head(200, {'Content-Length': n})
            self.wfile.write(data)
            return
        if what == 'other': n += 1
        if what == 'elsewhere': a += 1; b += 1
        headers = {'Content-Range': 'bytes %d-%d/%d' % (a, b, n), 'Content-Length': b + 1 - a}
        if what == 'close': headers['Connection'] = 'close'
        self.head(206, headers)
        body = data[a:b + 1]
        if what == 'cut' and random.random() < 0.4: self.wfile.write(body[:random.randint(0, len(body))]); self.cut(); return
        if what == 'dies' and times > 2: self.cut(); return
        if what == 'slow' and len(Server.connections) < 4:
            for i in range(0, len(body), 4000): self.wfile.write(body[i:i + 4000]); self.wfile.flush(); time.sleep(0.03)
            return
        self.wfile.write(body)
        if what == 'shy': self.cut()             # ends the connection it said it would keep
        if what == 'close': self.close_connection = True


blocks = program('bar-blocks', '-I' + ZLIB, ROOT + '/tools/bar-blocks.c', ROOT + '/app/bb10/blocks.c', zlib(phone=False), checked=not REAL, phone=False)
main = os.path.join(WORK, 'main-update.c')
open(main, 'w').write('#include "update.h"\n#include <stdarg.h>\n#include <stdio.h>\n#include <stdlib.h>\n'
                      'void player_log(const char *f, ...) { va_list a; va_start(a, f); fputs("log: ", stdout); vprintf(f, a); putchar(10); va_end(a); }\n'
                      'int main(int c, char **v) { (void)c; setvbuf(stdout, NULL, _IOLBF, 0); return player_update(v[1], v[2], v[3][0] == \'-\' ? 0 : v[3], atoll(v[4]), v[5], v[6], c > 7 ? v[7] : 0); }\n')
exe = program('update', '-DMG_HAVE_BEARSSL=1', *SHORT, '-I' + ROOT + '/app/bb10', '-I' + ZLIB, '-I' + BEAR + '/inc', main, *(ROOT + '/app/bb10/%s.c' % n for n in ('update', 'blocks', 'fetch')),
              bearssl(), zlib(), checked=not REAL)
ours = authority('ours')
port = serve('ours', Server)
bad = 0
out = os.path.join(WORK, 'update.bar')


def ask(path, installed, name, sum_=None, to=None, files=None):
    """The program run: how it ended, what it said, and how much the servers were asked for."""
    Server.asked.clear(), Server.connections.clear()
    for f in (out, out + '.new'):
        if os.path.exists(f): os.unlink(f)
    data = FILES[name]
    began = time.time()
    code, said = run(*RUN, exe, 'https://localhost:%d/%s/%s' % (port, path, name), to or out, sum_ or hashlib.sha256(data).hexdigest(), str(len(data)), installed, ours, *([files] if files else []), timeout=600)
    return code, said, time.time() - began


def case(what, path, installed, name, how, want='', most=100, **kw):
    """`how`: 'part', 'whole' or 'fails'; `most`: percent of the package that may be downloaded."""
    global bad
    code, said, took = ask(path, installed, name, **kw)
    lines = [l for l in said.strip().split('\n') if not re.match('(put|part|log): ', l)]
    came = re.search(r'fetch: ([\d.]+) of ([\d.]+) MB downloaded in (\d+) requests', said)
    is_ = 'fails' if code else 'part' if came else 'whole' if any(l.startswith('whole: ') for l in lines) else 'what?'
    share = float(came.group(1)) / float(came.group(2)) * 100 if came else 100
    ok = is_ == how and want in said and share <= most and 'Sanitizer' not in said and 'runtime error' not in said and not os.path.exists(out + '.new')
    if how != 'fails': ok = ok and open(out, 'rb').read() == FILES[name]
    if how == 'part': ok = ok and [int(x) for x in re.findall(r'^put: (\d+)$', said, re.M)][-1:] == [100]
    if not ok: bad += 1
    print('%s %-60s %5.1f s, %3d asked by %2d connections: %s' % ('  ok ' if ok else 'WRONG', what, took, len(Server.asked), len(Server.connections), ' | '.join(lines)[-190:]))
    if not ok: print(said[-1500:])
    return said


def tree(root):
    return {os.path.relpath(os.path.join(d, n), root).replace(os.sep, '/'): open(os.path.join(d, n), 'rb').read() for d, _, names in os.walk(root) for n in names}


def script(files, folder, moves=None):
    """The script that root runs on the phone, tool_put's, by this machine's sh; ended before so many files are put in place, if `moves` says."""
    text = re.search(r'static int tool_put\(.*?snprintf\(script, sizeof\(script\),(.*?)from, package\);', open(ROOT + '/app/bb10/tool.c', encoding='utf-8').read(), re.S).group(1)
    text = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', text)).encode().decode('unicode_escape') % (files, folder)
    if moves is not None: text = 'n=0; mv() { n=$((n+1)); [ $n -gt %d ] && exit 9; command mv "$@"; }\n' % moves + text
    p = subprocess.run(['sh'], input=text, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def place(what, path, old_, name, how, want='', installed=None, ends=False):
    """As case(), but for the files alone: `how`: 'in place', or how it comes out by the package. `installed`: what is there, if other than the package's."""
    global bad
    root, files, new_ = os.path.join(WORK, 'place'), os.path.join(WORK, 'place-new'), FILES[name]
    for d in (root, files): shutil.rmtree(d, ignore_errors=True)
    with zipfile.ZipFile(io.BytesIO(FILES[old_])) as z: z.extractall(root)
    if installed: installed(root)
    code, said, took = ask(path, root + '/native', name, files=files)
    lines = [l for l in said.strip().split('\n') if not re.match('(put|part|log): ', l)]
    there = os.path.exists(files + '/files.txt')
    is_ = 'fails' if code else 'in place' if there else 'package' if open(out, 'rb').read() == new_ else 'what?'
    ok = is_ == how and want in said and 'Sanitizer' not in said and 'runtime error' not in said and not os.path.exists(files + '.new') and (how == 'package') == os.path.exists(out)
    if ok and there:
        with zipfile.ZipFile(io.BytesIO(new_)) as z: wanted = {n: z.read(n) for n in z.namelist()}
        before, rights = tree(root), {n: os.stat(os.path.join(root, n)).st_mode for n in tree(root)}
        steps = range(len(open(files + '/files.txt').read().split('\n'))) if ends else ()
        for moves in steps:
            r, s = script(files, root, moves)
            if tree(root)['native/version.txt'] == before['native/version.txt'] and tree(root)['native/megler-library'] != before['native/megler-library'] and moves + 2 < len(steps): pass
            if r == 0: break
            now = tree(root)
            ok = ok and r == 9 and (now['native/version.txt'] == before['native/version.txt']) and all(now[n] in (before.get(n), wanted.get(n)) for n in now)
        r, s = script(files, root)
        ok = ok and r == 0 and 'result::success' in s and tree(root) == wanted and all(os.stat(os.path.join(root, n)).st_mode == rights[n] for n in wanted if n in rights and 'large/' not in n)
        ok = ok and [f for f in tree(files)] == ['files.txt']
        if name == 'new': two = os.stat(root + '/native/android-large/framework/two.dex'); ok = ok and int(two.st_mtime) == 1632345678 and two.st_mode & 0o777 == 0o664
        if not ok: print('  the script: %d %s; not as wanted: %s' % (r, s[-300:], [n for n in set(wanted) | set(tree(root)) if tree(root).get(n) != wanted.get(n)]))
    if not ok: bad += 1
    print('%s %-60s %5.1f s, %3d asked by %2d connections: %s' % ('  ok ' if ok else 'WRONG', 'in place: ' + what, took, len(Server.asked), len(Server.connections), ' | '.join(lines)[-190:]))
    if not ok: print(said[-1500:])


if REAL:
    folder, bar = REAL
    FILES['real'] = open(bar, 'rb').read()
    case('a real one', 'to/keep', folder, 'real', 'part')
    sys.exit(1 if bad else 0)

noise = random.Random(3).randbytes
tar, lib, apk = words(3_000_000, 1), noise(400_000) + words(500_000, 2), noise(1_500_000) + words(700_000, 4)
old = {'android-root.tar': tar, 'megler-player': lib, 'megler-library': words(90_000, 11), 'icon.png': noise(1_848), 'google/Store.apk': apk, 'assets/main.qml': words(9_000, 5), 'version.txt': b'0.1.0.53\n',
       'gone.txt': words(70_000, 6), 'android-large/lib/one.so': noise(90_000), 'android-large/framework/two.dex': noise(80_000), 'android-large.txt': b'1612345678 90000 lib/one.so\n1622345678 80000 framework/two.dex\n'}
new = dict(old)
del new['gone.txt']
new['android-root.tar'] = tar[:700_001] + b'put in here' + tar[700_001:1_900_000] + tar[1_960_000:] + words(50_000, 7)  # something put in, something taken out, something behind
new['megler-player'] = noise(30_000) + lib[30_000:]
new['megler-library'] = old['megler-library'][:40_000] + b'another' + old['megler-library'][40_000:]
new['version.txt'] = b'0.1.0.54\n'
new['empty'] = b''
new['android-large/framework/two.dex'] = old['android-large/framework/two.dex'][:50_000] + noise(30_000)
new['android-large.txt'] = b'1612345678 90000 lib/one.so\n1632345678 80000 framework/two.dex\n'
new['one'] = b'1'
new['moved/of/old.txt'] = old['gone.txt']                                                                              # by another name
were = package('old', old)
package('new', new)
package('packagers', new, pack=False)
package('nomap', new, mapped=False)
none = package('installed-nomap', old, mapped=False)
package('allnew', {n: words(len(d), 'x' + n) if n != 'version.txt' else d for n, d in new.items()})
package('same', old)
package('old', old)

for path in ('keep', 'close', 'shy', 'to/keep', 'to/to/close'): case('in part: ' + path, path, were, 'new', 'part', most=20)
for i in range(8): case('in part, cut at random places', 'cut/%d' % i, were, 'new', 'part', most=20)
case('in part, sent elsewhere and cut', 'to/cut', were, 'new', 'part', most=20)
case('in part, its address not good any more meanwhile', 'to/expired', were, 'new', 'part', most=20)
case('in part, slowly: left for another connection', 'slow', were, 'new', 'part', most=20)
case('the same package again', 'keep', were, 'same', 'part', most=11)
case('to one with everything new', 'keep', were, 'allnew', 'whole', 'are new')
case('a server that gives no parts', 'noparts', were, 'new', 'whole', 'gives no part')
case('a server that gives another part', 'elsewhere', were, 'new', 'whole', 'another part')
case('a server that has another file', 'other', were, 'new', 'whole', 'another part')
case('the new package without a map', 'keep', were, 'nomap', 'whole', 'has no blocks.map')
case('the new package as the packager leaves it', 'keep', were, 'packagers', 'whole', 'blocks.map is of another one')
case('the package installed here without a map', 'keep', none, 'new', 'whole', 'installed here has no')
case('no such folder', 'keep', were + '-none', 'new', 'whole', 'installed here has no')
case('GitHub says no sum', 'keep', were, 'new', 'whole', 'does not say', sum_='-')
case('another sum', 'keep', were, 'new', 'fails', 'whole: what was put together', sum_='0' * 64)
case('not there', 'gone', were, 'new', 'fails', 'answered 404')
case('it dies on the way', 'dies', were, 'new', 'fails')
case('a full disk', 'keep', were, 'new', 'fails', 'cannot be written', to='/dev/full/x')
damaged = were + '-damaged'
shutil.rmtree(damaged, ignore_errors=True)
shutil.copytree(were, damaged)
with open(damaged + '/android-root.tar', 'r+b') as f: f.seek(2_500_000); f.write(b'\0\0\0\0')
case('a file here with other bytes than its map says', 'keep', damaged, 'new', 'whole', 'whole: ')
os.unlink(damaged + '/android-root.tar')
case('a file here that is not there', 'keep', damaged, 'new', 'part', most=60)
open(damaged + '/android-root.tar', 'wb').write(tar[:-1])
case('a file here of another size', 'keep', damaged, 'new', 'part', most=60)
m = bytearray(open(were + '/blocks.map', 'rb').read())
for what, at, by in (('a map of another deflate', 9, b'8'), ('a map cut short', None, None), ('a map with more blocks than it has', 20, b'\xff')):
    k = bytes(m[:-7]) if at is None else bytes(m[:at] + by + m[at + 1:])
    open(damaged + '/blocks.map', 'wb').write(k)
    case(what, 'keep', damaged, 'new', 'whole', 'installed here has no')
before = bad
for i in range(12):
    k = bytearray(m)
    for _ in range(3): k[random.randrange(24, len(k))] = random.randrange(256)
    open(damaged + '/blocks.map', 'wb').write(k)
    code, said, took = ask('keep', damaged, 'new')
    if code or open(out, 'rb').read() != FILES['new'] or 'Sanitizer' in said or 'runtime error' in said: bad += 1; print('WRONG a map damaged at random\n' + said[-1500:])
print('  ok  maps damaged at random' if bad == before else '')
before = bad
for i in range(25):
    k = bytearray(FILES['new'])
    for _ in range(3): k[len(k) - random.randint(1, 6000)] = random.randrange(256)
    FILES['broken'] = bytes(k)
    code, said, took = ask('keep', were, 'broken')
    if code or open(out, 'rb').read() != FILES['broken'] or 'Sanitizer' in said or 'runtime error' in said: bad += 1; print('WRONG a directory damaged at random\n' + said[-1500:])
print('  ok  directories damaged at random' if bad == before else '')
package('icon', dict(new, **{'icon.png': noise(1_848)}))
package('asks', new, asks='access_shared,access_internet,use_camera')
package('spaces', dict(new, **{'a file of its own.txt': words(500, 12)}))


def damage(root):
    with open(root + '/native/android-root.tar', 'r+b') as f: f.seek(2_500_000); f.write(b'\0\0\0\0')


def rights(root):
    os.chmod(root + '/native/megler-player', 0o775), os.chmod(root + '/native/android-root.tar', 0o640)


for path in ('keep', 'close', 'to/keep', 'cut/0', 'cut/1', 'cut/2', 'slow'): place(path, path, 'old', 'new', 'in place')
place('ended at each step and begun again', 'keep', 'old', 'new', 'in place', installed=rights, ends=True)
place('a name with spaces', 'keep', 'old', 'spaces', 'in place')
place('back to the one before', 'keep', 'new', 'old', 'in place')
place('another icon', 'keep', 'old', 'icon', 'package', 'asks BlackBerry 10')
place('another permission', 'keep', 'old', 'asks', 'package', 'asks BlackBerry 10')
place('a file here with other bytes than its map says', 'keep', 'old', 'new', 'package', 'damaged', installed=damage)
place('a file here that is not there', 'keep', 'old', 'new', 'in place', installed=lambda root: os.unlink(root + '/native/assets/main.qml'))
place('no manifest here', 'keep', 'old', 'new', 'package', 'asks BlackBerry 10', installed=lambda root: os.unlink(root + '/META-INF/MANIFEST.MF'))
place('a server that gives no parts', 'noparts', 'old', 'new', 'package', 'whole: ')
place('the new package without a map', 'keep', 'old', 'nomap', 'package', 'has no blocks.map')
place('it dies on the way', 'dies', 'old', 'new', 'fails')
place('not there', 'gone', 'old', 'new', 'fails', 'answered 404')
before = bad
root, files = os.path.join(WORK, 'place'), os.path.join(WORK, 'place-new')
with zipfile.ZipFile(io.BytesIO(FILES['new'])) as z: wanted = {n: z.read(n) for n in z.namelist()}
for i in range(25):
    k = bytearray(FILES['new'])
    for _ in range(3): k[len(k) - random.randint(1, 6000)] = random.randrange(256)
    FILES['broken'] = bytes(k)
    for d in (root, files): shutil.rmtree(d, ignore_errors=True)
    with zipfile.ZipFile(io.BytesIO(FILES['old'])) as z: z.extractall(root)
    code, said, took = ask('keep', root + '/native', 'broken', files=files)
    there = os.path.exists(files + '/files.txt')
    if code or 'Sanitizer' in said or 'runtime error' in said or not there and open(out, 'rb').read() != FILES['broken']: bad += 1; print('WRONG in place, a directory damaged at random\n' + said[-1500:])
    # (What it makes in place is looked at by the hashes and the sums that the package itself says: a byte of those may be the damaged one, and then nothing is made; of names and times nothing is said.)
    elif there and any(d != wanted[n] for n, d in tree(files).items() if n in wanted): bad += 1; print('WRONG in place, other files than the package has\n' + said[-1500:])
print('  ok  in place, directories damaged at random' if bad == before else '')
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(1 if bad else 0)
