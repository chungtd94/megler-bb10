#!/usr/bin/env python3
"""
app/bb10/emoji.c tried on a PC (Linux, or WSL): fonts of pictures made here, with every kind of index and of record there is, are opened with the pages that
this touches counted, and each glyph's place, measures and picture compared with what was put in; then they are spoilt by the thousand. All of it with
the address and undefined-behaviour sanitizers.

    python3 tools/test-emoji.py <FreeType 2's headers, usr/include/freetype2 of the NDK> [Android's NotoColorEmoji.ttf] [a folder to work in]
"""
import os, random, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADERS = sys.argv[1]
ANDROIDS = sys.argv[2] if len(sys.argv) > 2 else ''
WORK = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else '/tmp/megler-emoji')
R = random.Random(7)
os.makedirs(WORK, exist_ok=True)
EXE = os.path.join(WORK, 'emoji')
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=0:allow_user_segv_handler=1:handle_segv=1')
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        if failed < 20: print('FAIL', what)


def run(*a):
    r = subprocess.run([EXE, *map(str, a)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ENV)
    return r.returncode, r.stdout.decode('utf-8', 'replace')


def record(kind, m, png):
    """A glyph's record of image format `kind`: its measures (h, w, left, top, advance), the PNG's length, the PNG."""
    small = struct.pack('>BBbbB', *m)
    head = small if kind == 17 else small + bytes([1, 2, 3]) if kind == 18 else b''
    return head + struct.pack('>I', len(png)) + png


def font(index, kind, hmtx):
    """A font whose pictures' index is of format `index` and records of `kind`, and what each glyph of it is: {glyph: (measures, PNG)}."""
    em, ppem, n = R.choice([1000, 2048, 2550]), R.randrange(60, 130), R.randrange(24, 60)
    glyphs, data, subs = {}, bytearray(b'\0\3\0\0'), []
    first = R.randrange(1, 4)
    sizes = [(ppem, True)] if R.random() < .5 else [(ppem - 20, False), (ppem, True)]
    arrays = []
    for size, real in sizes:
        parts, g = [], first
        while g < n - 2:
            last = min(n - 3, g + R.randrange(1, 14))
            ids = list(range(g, last + 1))
            if index in (4, 5): ids = sorted(R.sample(ids, R.randrange(1, len(ids) + 1)))
            base = len(data)
            same = index in (2, 5)
            m = (R.randrange(1, 40), R.randrange(1, 40), R.randrange(-9, 10), R.randrange(-20, 100), R.randrange(1, 200))
            length = R.randrange(1, 60)
            at = []
            for i in ids:
                if not same or kind != 19: m = (R.randrange(1, 40), R.randrange(1, 40), R.randrange(-9, 10), R.randrange(-20, 100), R.randrange(1, 200))
                png = R.randbytes(length if same else R.randrange(0, 90))
                at.append(len(data) - base)
                data.extend(record(kind, m, png))
                if real: glyphs[i] = (m, png)
            at.append(len(data) - base)
            head = struct.pack('>HHI', index, kind, base)
            big = struct.pack('>BBbbBbbB', *m, 1, 2, 3)
            if index == 1: body = b''.join(struct.pack('>I', a) for a in at)
            elif index == 2: body = struct.pack('>I', at[1]) + big
            elif index == 3: body = b''.join(struct.pack('>H', a) for a in at)
            elif index == 4: body = struct.pack('>I', len(ids)) + b''.join(struct.pack('>HH', i, a) for i, a in zip(ids + [0], at))
            else: body = struct.pack('>I', at[1]) + big + struct.pack('>I', len(ids)) + b''.join(struct.pack('>H', i) for i in ids)
            parts.append((g, last, head + body + b'\0' * (-len(body) % 4)))
            g = last + 1 + R.randrange(0, 3)
        arrays.append((size, parts))
    cblc = bytearray(struct.pack('>HHI', R.choice([2, 3]), 0, len(sizes)))
    where = 8 + 48 * len(sizes)
    tail = bytearray()
    for size, parts in arrays:
        at = where + len(tail)
        cblc += struct.pack('>IIII', at, 0, len(parts), 0) + bytes(24) + struct.pack('>HHBBBb', first, n - 1, size, size, 32, 1)
        off, body = 8 * len(parts), b''
        for a, b, p in parts:
            tail += struct.pack('>HHI', a, b, off + len(body))
            body += p
        tail += body
    cblc += tail
    head = bytearray(54)
    struct.pack_into('>H', head, 18, em)
    tables = {b'CBDT': bytes(data), b'CBLC': bytes(cblc), b'head': bytes(head), b'maxp': struct.pack('>IH', 0x5000, n)}
    wide = [R.randrange(1, 3000) for _ in range(R.randrange(1, n))]
    if hmtx:
        tables[b'hhea'] = bytes(34) + struct.pack('>H', len(wide))
        tables[b'hmtx'] = b''.join(struct.pack('>Hh', w, 0) for w in wide)
    out, at, put = bytearray(struct.pack('>IHHHH', 0x10000, len(tables), 0, 0, 0)), 12 + 16 * len(tables), bytearray()
    start = 0
    for tag, b in tables.items():
        if tag == b'CBDT': start = at + len(put)
        out += tag + struct.pack('>III', 0, at + len(put), len(b))
        put += b + b'\0' * (-len(b) % 4)
    out += put
    want = {}
    for i in range(n + 3):
        m, png = glyphs.get(i, (None, b''))
        box = (m[2] / ppem, m[3] / ppem, m[1] / ppem, m[0] / ppem) if png else (0, 0, 0, 0)
        adv = float(wide[min(i, len(wide) - 1)]) if hmtx else m[4] * em / ppem if png else 0
        want[i] = (1 if png else 0, box, adv, png)
    return bytes(out), n, em, want


def told(text):
    """What the program says: the pages the opening touched, the em, {glyph: (has, box, advance, the PNG's place, its length, a picture came)}, all pages."""
    got, opened, em, asked = {}, None, None, None
    for l in text.splitlines():
        w = l.split()
        if l.startswith('opened'): opened, em = int(w[1]), int(w[3])
        elif l.startswith('asked'): asked = int(w[1])
        elif len(w) == 10: got[int(w[0])] = (int(w[1]), tuple(map(float, w[2:6])), float(w[6]), int(w[7]), int(w[8]), int(w[9]))
    return opened, em, got, asked


def one(job):
    index, kind, hmtx, k = job[:4]
    data, n, em, want = job[4]
    name = os.path.join(WORK, f'f{index}-{kind}-{hmtx}-{k}.ttf')
    open(name, 'wb').write(data)
    code, said = run(name, n)
    bad, said2 = run(name, n, k * 1000 + index * 10 + kind, 120)
    return job, name, code, said, bad, said2


cc = subprocess.run(['gcc', '-std=gnu11', '-O1', '-g', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-I' + os.path.join(ROOT, 'tools/pc'), '-I' + os.path.join(ROOT, 'app/bb10'), '-I' + os.path.join(ROOT, 'core/include'), '-isystem', HEADERS, '-o', EXE,
                     os.path.join(ROOT, 'tools/test-emoji.c'), os.path.join(ROOT, 'app/bb10/emoji.c'), '-l:libfreetype.so.6', '-lm'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
if cc.returncode: sys.exit(cc.stdout.decode()[-3000:])
jobs = [(index, kind, hmtx, k, font(index, kind, hmtx)) for index in (1, 2, 3, 4, 5) for kind in (17, 18, 19) for hmtx in (0, 1) for k in range(4) if kind != 19 or index in (2, 5)]
with ThreadPoolExecutor(4) as pool:
    for job, name, code, said, bad, said2 in pool.map(one, jobs):
        data, n, em, want = job[4]
        opened, its_em, got, asked = told(said)
        check(code == 0 and its_em == em, (name, code, said[-900:]))
        for i, (has, box, adv, png) in want.items():
            g = got.get(i)
            if not g:
                check(False, (name, i, 'nothing said'))
                continue
            # (The place is where a file has these bytes: it is asked of the file itself, for two PNGs may be alike.)
            check(g[0] == has and all(abs(a - b) < 2e-4 for a, b in zip(g[1], box)) and abs(g[2] - adv) < 2e-2 * max(1, adv) / 10 and g[5] == has and (not has or data[g[3]:g[3] + g[4]] == png), (name, i, g, (has, box, adv, len(png))))
        check(bad == 0 and said2.strip() == 'over', (name, 'spoilt', bad, said2[-1500:]))
print(f'{len(jobs)} fonts made here, {120 * len(jobs)} spoilt')

if ANDROIDS:
    f = open(ANDROIDS, 'rb').read()
    u16, u32 = lambda o: struct.unpack_from('>H', f, o)[0], lambda o: struct.unpack_from('>I', f, o)[0]
    t = {f[12 + 16 * i:16 + 16 * i]: (u32(20 + 16 * i), u32(24 + 16 * i)) for i in range(u16(4))}
    n, em = u16(t[b'maxp'][0] + 4), u16(t[b'head'][0] + 18)
    code, said = run(ANDROIDS, n)
    opened, its_em, got, asked = told(said)
    check(code == 0 and its_em == em and len(got) == n + 3, (ANDROIDS, code, said[-900:]))
    check(opened is not None and opened <= 12, f'{opened} pages touched as Android\'s font was opened')
    cblc, cbdt = t[b'CBLC'][0], t[b'CBDT'][0]
    array, subs, ppem, pictures = cblc + u32(cblc + 8), u32(cblc + 16), f[cblc + 8 + 45], 0
    for k in range(subs):
        a, b, x = u16(array + 8 * k), u16(array + 8 * k + 2), array + u32(array + 8 * k + 4)
        if (u16(x), u16(x + 2)) != (1, 17): continue
        for i in range(a, b + 1):
            at, size = cbdt + u32(x + 4) + u32(x + 8 + 4 * (i - a)), u32(x + 12 + 4 * (i - a)) - u32(x + 8 + 4 * (i - a))
            if size <= 9: continue
            h, w, l, top = f[at], f[at + 1], struct.unpack_from('b', f, at + 2)[0], struct.unpack_from('b', f, at + 3)[0]
            g = got[i]
            pictures += 1
            check(g[0] == 1 and all(abs(p - q / ppem) < 2e-4 for p, q in zip(g[1], (l, top, w, h))) and g[3] == at + 9 and g[4] == u32(at + 5) and f[g[3]:g[3] + 4] == b'\x89PNG', (i, g, h, w, l, top))
    print(f'Android\'s: {pictures} pictures; {opened} of its {(len(f) + 4095) // 4096} pages touched as it was opened, {asked} with every picture asked for')
print(f'{checks} checks, {failed} failed')
sys.exit(failed != 0)
