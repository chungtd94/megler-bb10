#!/usr/bin/env python3
"""
app/bb10/png.c and jpeg.c tried on a PC (Linux, or WSL): built for its processor with the address and undefined-behaviour sanitizers, and for ARM with
NEON (arm-linux-gnueabihf-gcc and qemu-arm, where they are there), and compared, pixel for pixel, with what this script knows a file to hold.

    python3 tools/test-pictures.py [a folder to work in]

PNG: every kind of colour and depth, with and without a colour or a palette's entries that are clear, whole and interlaced, all five filters mixed, the
picture's data cut in pieces of any size, at its own size and smaller; files that break off; spoilt ones by the thousand. What is written is read again
by Pillow. JPEG is the player's libjpeg-turbo, in plain C for the PC's processor and with its NEON for ARM. WebP where build/webp has libwebp.
"""
import os, random, struct, subprocess, sys, zlib
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/megler-pictures')
JPEG = os.path.join(ROOT, 'app/bb10/libjpeg-turbo')
R = random.Random(5)
N = np.random.RandomState(5)
ADAM = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]
os.makedirs(WORK, exist_ok=True)


def run(*a, **k):
    r = subprocess.run(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **k)
    return r.returncode, r.stdout.decode('utf-8', 'replace')


# ---------------------------------------------------------------------------------------------------------------- building

def build(name, cc, flags, runner):
    out = os.path.join(WORK, name)
    os.makedirs(out, exist_ok=True)
    inc = ['-I' + os.path.join(ROOT, 'app/bb10'), '-I' + os.path.join(ROOT, 'core/include'), '-I' + os.path.join(ROOT, 'core/third_party/zlib')]
    z = os.path.join(ROOT, 'core/third_party/zlib')
    src = [os.path.join(z, f) for f in ('adler32.c', 'crc32.c', 'deflate.c', 'inflate.c', 'inffast.c', 'inftrees.c', 'trees.c', 'zutil.c')]
    lib = []
    neon = 'arm' in name
    a = os.path.join(out, 'libjpeg.a')
    if not os.path.exists(a) or max(os.path.getmtime(os.path.join(JPEG, f)) for f in os.listdir(JPEG)) > os.path.getmtime(a):
        names = [f for f in sorted(os.listdir(JPEG)) if f.endswith('.c') and f not in ('jccolext.c', 'jdcolext.c', 'jdcol565.c', 'jdmrgext.c', 'jdmrg565.c', 'jstdhuff.c') and (f != 'jsimd_none.c' or not neon)]
        names += ['simd/jsimd_arm.c', 'simd/jsimd_arm_neon.S'] if neon else []
        o = os.path.join(out, 'j')
        os.makedirs(o, exist_ok=True)
        for f in os.listdir(o): os.remove(os.path.join(o, f))
        code, said = run(cc, *[f for f in flags if f.startswith('-m')], '-O2', '-w', '-c', '-I' + JPEG, '-I' + os.path.join(JPEG, 'simd'), *[os.path.join(JPEG, n) for n in names], cwd=o)
        if code: sys.exit(said[-3000:])
        if os.path.exists(a): os.remove(a)
        run('ar', 'cr', a, *[os.path.join(o, f) for f in os.listdir(o)])
    inc += ['-I' + JPEG]
    src.append(os.path.join(ROOT, 'app/bb10/jpeg.c'))
    lib = [a]
    if os.path.exists(os.path.join(ROOT, 'build/webp/src/dec/webp_dec.c')):
        flags = [*flags, '-DMG_HAVE_WEBP=1', '-I' + os.path.join(ROOT, 'build/webp'), '-I' + os.path.join(ROOT, 'core/src')]
        src += sorted(os.path.join(ROOT, 'core/src/webp', f) for f in os.listdir(os.path.join(ROOT, 'core/src/webp')) if f.endswith('.c'))
    exe = os.path.join(out, 'pictures')
    code, said = run(cc, '-std=gnu11', *flags, *inc, '-o', exe, os.path.join(ROOT, 'tools/test-pictures.c'), os.path.join(ROOT, 'app/bb10/png.c'), *src, *lib, '-lm')
    if code: sys.exit(name + ': not built\n' + said[-4000:])
    ours = [l for l in said.split('\n') if 'app/bb10' in l and 'warning' in l]
    print(name + ': built' + (', warnings:\n' + '\n'.join(ours) if ours else ''))
    return [*runner, exe]


# ---------------------------------------------------------------------------------------------------------------- PNG files

def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def pack(samples, depth):
    """A row's samples as its bytes."""
    s = samples.reshape(-1)
    if depth == 16: return s.astype('>u2').tobytes()
    if depth == 8: return s.astype(np.uint8).tobytes()
    bits = ''.join(format(int(v), '0%db' % depth) for v in s)
    bits += '0' * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))


def filtered(rows, step):
    out, up = bytearray(), None
    for row in rows:
        how = R.randrange(5)
        out.append(how)
        up = up or bytes(len(row))
        for i, v in enumerate(row):
            a = row[i - step] if i >= step else 0
            b = up[i]
            c = up[i - step] if i >= step else 0
            out.append((v - (0, a, b, (a + b) // 2, paeth(a, b, c))[how]) & 255)
        up = row
    return bytes(out)


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def png(samples, depth, kind, laced, palette=None, clear=None):
    h, w, ch = samples.shape
    step = max(1, ch * depth // 8)
    if laced:
        data = b''
        for x0, y0, dx, dy in ADAM:
            part = samples[y0::dy, x0::dx]
            if part.size: data += filtered([pack(r, depth) for r in part], step)
    else:
        data = filtered([pack(r, depth) for r in samples], step)
    data = zlib.compress(data, R.choice([1, 6, 9]))
    f = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, kind, 0, 0, laced)) + chunk(b'tEXt', b'Comment\0test')
    if palette is not None: f += chunk(b'PLTE', palette.astype(np.uint8).tobytes())
    if clear is not None: f += chunk(b'tRNS', clear)
    while data:
        n = R.choice([1, 2, 7, 100, 5000, 100000])
        f += chunk(b'IDAT', data[:n])
        data = data[n:]
    return f + chunk(b'IEND', b'')


def whole_rows(data, bytes_a_row):
    """How many of a picture's rows a file that breaks off has."""
    at, z = 8, zlib.decompressobj()
    got = 0
    while at + 8 < len(data):
        n, name = struct.unpack('>I4s', data[at:at + 8])
        if name == b'IDAT': got += len(z.decompress(data[at + 8:at + 8 + n]))
        at += 12 + n
    return got // bytes_a_row


def premultiplied(rgba):
    v = rgba.astype(np.uint32)
    a = v[..., 3:4]
    p = v[..., :3] * a + 128
    p = (p + (p >> 8)) >> 8
    return np.concatenate([p[..., 2:3], p[..., 1:2], p[..., 0:1], a], axis=2).astype(np.uint8)


def smaller(px, w, h):
    H, W = px.shape[:2]
    return px[[(2 * y + 1) * H // (2 * h) for y in range(h)]][:, [(2 * x + 1) * W // (2 * w) for x in range(w)]]


def picture(kind, depth, w, h):
    """Samples, what they are as RGBA, a palette, and what is clear."""
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    top = (1 << depth) - 1
    s = N.randint(0, top + 1, (h, w, ch))
    if R.random() < .5 and w > 4:                       # smooth, as pictures are
        ramp = (np.arange(w)[None, :, None] * 3 + np.arange(h)[:, None, None] * 5 + np.arange(ch)[None, None, :] * 11) % (top + 1)
        s = np.broadcast_to(ramp, (h, w, ch)).copy()
    to8 = (lambda v: v >> 8) if depth == 16 else (lambda v: v * 255 // top)
    palette = clear = None
    full = np.full((h, w, 1), 255)
    if kind == 3:
        n = R.randint(1, top + 1)
        s = s % n
        palette = N.randint(0, 256, (n, 3))
        alpha = np.full(n, 255)
        if R.random() < .6:
            k = R.randint(1, n)
            alpha[:k] = N.randint(0, 256, k)
            clear = alpha[:k].astype(np.uint8).tobytes()
        rgba = np.concatenate([palette[s[..., 0]], alpha[s[..., 0]][..., None]], axis=2)
    elif kind in (0, 2):
        if R.random() < .5:
            key = s[R.randrange(h), R.randrange(w)]
            clear = b''.join(struct.pack('>H', int(v)) for v in key)
            full = np.where((s == key).all(axis=2, keepdims=True), 0, 255)
        c = to8(s)
        rgba = np.concatenate([np.repeat(c, 3, axis=2) if kind == 0 else c, full], axis=2)
    elif kind == 4:
        c = to8(s)
        rgba = np.concatenate([np.repeat(c[..., :1], 3, axis=2), c[..., 1:2]], axis=2)
    else:
        rgba = to8(s)
    return s, rgba, palette, clear


def make():
    lines, files = [], []
    kinds = [(0, 1), (0, 2), (0, 4), (0, 8), (0, 16), (2, 8), (2, 16), (3, 1), (3, 2), (3, 4), (3, 8), (4, 8), (4, 16), (6, 8), (6, 16)]
    i = 0
    for kind, depth in kinds:
        for laced in (0, 1):
            for w, h in ((1, 1), (2, 3), (3, 2), (5, 7), (8, 8), (17, 9), (33, 31), (64, 20), (131, 13)):
                s, rgba, palette, clear = picture(kind, depth, w, h)
                f = os.path.join(WORK, 'p%d-%d-%d-%dx%d.png' % (kind, depth, laced, w, h))
                data = png(s, depth, kind, laced, palette, clear)
                open(f, 'wb').write(data)
                files.append(f)
                px = premultiplied(rgba)
                for tw, th in {(w, h), (max(1, w // 2), max(1, h // 2)), (max(1, w // 4), h), (w, max(1, h // 3)), (w * 2, h + 1)}:
                    i += 1
                    raw = os.path.join(WORK, 'w%d.raw' % i)
                    smaller(px, tw, th).tofile(raw)
                    lines.append('%s %d %d %s %d' % (f, tw, th, raw, th))
                if not laced and h > 6 and w > 6:       # it breaks off
                    i += 1
                    raw = os.path.join(WORK, 'w%d.raw' % i)
                    px.tofile(raw)
                    for k in range(12):
                        g = f[:-4] + '-cut%d.png' % k
                        part = data[:R.randrange(33, len(data))]
                        open(g, 'wb').write(part)
                        lines.append('%s %d %d %s %d' % (g, w, h, raw, whole_rows(part, 1 + (w * s.shape[2] * depth + 7) // 8)))
    junk = os.path.join(WORK, 'junk.png')
    open(junk, 'wb').write(b'\x89PNG\r\n\x1a\n' + b'x' * 60)
    lines.append('%s 4 4 - 0' % junk)
    open(os.path.join(WORK, 'check.txt'), 'w').write('\n'.join(lines) + '\n')
    # (Pillow's word that the files are what they are said to be, where it reads that kind to 8 bits as Android does.)
    seen = 0
    for f in files:
        b = os.path.basename(f)
        if b.startswith(('p2-8', 'p6-8', 'p3-', 'p4-8')):
            with Image.open(f) as im: im.convert('RGBA').load(); seen += 1
    print('%d PNG files, %d readings; Pillow reads the %d it was asked to' % (len(files), len(lines), seen))
    return files


def photo(w, h):
    """Something like a photograph: broad shapes, edges, some grain."""
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    v = np.zeros((h, w, 3), np.float32)
    for k in range(9):
        cx, cy, r = R.random() * w, R.random() * h, (0.1 + R.random() * .4) * w
        v += np.exp(-((x - cx) ** 2 + (y - cy) ** 2) / (2 * r * r))[..., None] * np.array([R.random(), R.random(), R.random()]) * 160
    v += (((x / 60).astype(int) + (y / 45).astype(int)) % 2 * 25)[..., None]
    v += N.normal(0, 3, (h, w, 3))
    return np.clip(v, 0, 255).astype(np.uint8)


def writing(cmds):
    lines, want = [], []
    for i, (w, h, alpha) in enumerate([(1, 1, 0), (3, 5, 1), (16, 16, 0), (37, 41, 1), (200, 120, 0), (200, 120, 1), (720, 400, 0)]):
        rgb = photo(w, h)
        a = N.randint(0, 256, (h, w, 1)) if alpha else np.full((h, w, 1), 255)
        px = premultiplied(np.concatenate([rgb, a], axis=2))
        raw = os.path.join(WORK, 'e%d.raw' % i)
        px.tofile(raw)
        for what in ('png', '85', '100', '20'):
            f = os.path.join(WORK, 'e%d-%s.%s' % (i, what, 'png' if what == 'png' else 'jpg'))
            lines.append('%s %d %d %s %s' % (raw, w, h, what, f))
            want.append((f, px, alpha, what))
    open(os.path.join(WORK, 'write.txt'), 'w').write('\n'.join(lines) + '\n')
    bad = 0
    for cmd in cmds:
        code, said = run(*cmd, 'write', os.path.join(WORK, 'write.txt'))
        print('  ' + said.strip().replace('\n', '\n  '))
        bad += code != 0
        for f, px, alpha, what in want:
            with Image.open(f) as im:
                kind, mode = im.format, im.mode
                got = np.asarray(im.convert('RGBA'))
            if what == 'png':
                # (Multiplied by its alpha again it is what it was; the file has no alpha where the picture has none.)
                same = np.array_equal(premultiplied(got), px) and mode == ('RGBA' if alpha and (px[..., 3] != 255).any() else 'RGB')
                if not same: print('  WRONG', f, mode); bad += 1
            else:
                d = got[..., :3].astype(np.float32) - px[..., [2, 1, 0]]
                db = 10 * np.log10(255 ** 2 / max(1e-9, float((d * d).mean())))
                if kind != 'JPEG' or (not alpha and px.shape[0] > 30 and db < {'85': 34, '100': 38, '20': 27}[what]): print('  WRONG %s: %s, %.1f dB' % (f, kind, db)); bad += 1
    print('what was written is what was given' if not bad else '%d wrong' % bad)
    return bad


def psnr(a, b):
    d = a.astype(np.float32) - b.astype(np.float32)
    return 10 * np.log10(255 ** 2 / max(1e-9, float((d * d).mean())))


def reading_jpeg(cmds):
    """Colour, grey and print's four colours, with their colours halved or not, as Pillow reads them; and at a half, a third and an eighth."""
    lines, want = [], []
    for i, (mode, sampling) in enumerate([('RGB', 0), ('RGB', 2), ('L', -1), ('CMYK', -1)]):
        im = Image.fromarray(photo(333, 217)).convert(mode)
        f = os.path.join(WORK, 'j%d.jpg' % i)
        im.save(f, quality=92, **({'subsampling': sampling} if sampling >= 0 else {}))
        full = np.asarray(Image.open(f).convert('RGB'))
        for w, h in ((333, 217), (166, 108), (111, 72), (41, 27)):
            raw = os.path.join(WORK, 'j%d-%d.raw' % (i, w))
            lines.append('%s %d %d %s' % (f, w, h, raw))
            want.append((raw, w, h, np.asarray(Image.fromarray(full).resize((w, h), Image.BOX)) if w < 333 else full, mode, w == 333))
    open(os.path.join(WORK, 'jread.txt'), 'w').write('\n'.join(lines) + '\n')
    bad = 0
    for cmd in cmds:
        code, said = run(*cmd, 'read', os.path.join(WORK, 'jread.txt'))
        bad += code != 0
        least = {True: 99, False: 99}
        for raw, w, h, right, mode, own in want:
            got = np.fromfile(raw, np.uint8).reshape(h, w, 4)
            db = psnr(got[..., [2, 1, 0]], right)
            least[own] = min(least[own], db)
            if (got[..., 3] != 255).any() or db < (36 if own else 24): print('  WRONG %s (%s): %.1f dB' % (raw, mode, db)); bad += 1
        print('  %s; as Pillow has them to %.1f dB at their own size, %.1f smaller' % (said.strip(), least[True], least[False]))
    return bad


def webp(cmds):
    names = []
    for i, (w, h) in enumerate([(1, 1), (7, 5), (16, 16), (17, 33), (31, 31), (48, 20), (65, 64), (129, 77), (300, 200), (401, 251)]):
        im = Image.fromarray(photo(w, h))
        clear = im.convert('RGBA')
        clear.putalpha(Image.fromarray(N.randint(0, 256, (h, w)).astype(np.uint8) if i % 2 else np.clip(np.mgrid[0:h, 0:w][1] * 255 // max(1, w - 1), 0, 255).astype(np.uint8)))
        for k, (pic, how) in enumerate([(im, dict(quality=q)) for q in (5, 40, 80, 100)] + [(clear, dict(quality=q)) for q in (30, 90)] + [(p, dict(lossless=True, method=m)) for p in (im, clear) for m in (0, 4)]
                                       + [(im.quantize(16).convert('RGB'), dict(lossless=True))]):
            names.append(os.path.join(WORK, 'k%d-%d.webp' % (i, k)))
            pic.save(names[-1], **how)
    big = os.path.join(WORK, 'big.webp')
    Image.fromarray(photo(720, 900)).save(big, quality=80)
    bad = 0
    for cmd in cmds:
        for times, some in ((1, names), (5, [big])):
            code, said = run(*cmd, 'webp', str(times), *some)
            print('  ' + said.strip()[-1200:].replace('\n', '\n  '))
            bad += code != 0
    return bad


files = make()
SAN = ['-g', '-O1', '-Wall', '-Wextra', '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-sanitize=alignment']
arm = run('which', 'arm-linux-gnueabihf-gcc')[0] == 0 and run('which', 'qemu-arm')[0] == 0
with ThreadPoolExecutor() as two:
    jobs = [two.submit(build, 'x86', 'gcc', SAN, [])]
    if arm: jobs.append(two.submit(build, 'arm', 'arm-linux-gnueabihf-gcc', ['-O2', '-Wall', '-Wextra', '-Wno-unused-function', '-mcpu=cortex-a7', '-mfpu=neon-vfpv4', '-mfloat-abi=hard'],
                                   ['qemu-arm', '-cpu', 'cortex-a7', '-L', '/usr/arm-linux-gnueabihf']))
    cmds = [j.result() for j in jobs]
bad = 0
for cmd in cmds:
    code, said = run(*cmd, 'check', os.path.join(WORK, 'check.txt'))
    print('  ' + said.strip()[-1500:].replace('\n', '\n  '))
    bad += code != 0
bad += writing(cmds)
bad += reading_jpeg(cmds)
if os.path.exists(os.path.join(ROOT, 'build/webp/src/dec/webp_dec.c')): bad += webp(cmds)
Image.fromarray(photo(720, 1280)).save(os.path.join(WORK, 'big.png'))
Image.fromarray(photo(1080, 1350)).save(os.path.join(WORK, 'big.jpg'), quality=88)
Image.fromarray(photo(90, 70)).save(os.path.join(WORK, 'small.jpg'), quality=80)
Image.fromarray(photo(90, 70)).save(os.path.join(WORK, 'steps.jpg'), quality=80, progressive=True, subsampling=0)
spoil = [f for f in files if '33x31' in f] + [os.path.join(WORK, f) for f in ('small.jpg', 'steps.jpg')]
jobs = [subprocess.Popen([*cmds[0], 'fuzz', f, '1500', str(k)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for k, f in enumerate(spoil)]
gave = 0
for j, f in zip(jobs, spoil):
    said = j.communicate()[0].decode('utf-8', 'replace')
    if j.returncode: print('  SPOILT', f, said[-1500:]); bad += 1
    else: gave += int(said.split(' readings')[0].split()[-1])
print('%d files spoilt 1500 times each: %d readings gave a picture, %s' % (len(spoil), gave, 'nothing out of place' if not bad else 'SOMETHING WRONG'))
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(bad != 0)
