#!/usr/bin/env python3
"""
The BlackBerry player's drawing on the graphics processor (app/bb10/gpu.c) tried on a PC (Linux, or WSL) by its own OpenGL ES, Mesa's: scenes of shapes, outlines, clips with
round corners within one another, layers and pictures, each drawn there and by the player's canvases in memory (smooth.c, which tools/test-smooth.py compares with Cairo).

    python3 tools/test-gpu.py [a folder to work in] [a folder with FreeType's headers]
"""
import ctypes as C, ctypes.util, math, os, random, subprocess, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/megler-gpu')
FT = sys.argv[2] if len(sys.argv) > 2 else '/usr/include/freetype2'
os.makedirs(WORK, exist_ok=True)
so = os.path.join(WORK, 'gpu.so')
libdir = subprocess.run(['sh', '-c', 'ldconfig -p | grep "%s " | head -1 | sed "s/.*=> //"' % C.util.find_library('freetype')], stdout=subprocess.PIPE).stdout.decode().strip()
z = [os.path.join(ROOT, 'core/third_party/zlib', f) for f in ('adler32.c', 'crc32.c', 'deflate.c', 'inflate.c', 'inffast.c', 'inftrees.c', 'trees.c', 'zutil.c', 'compress.c', 'uncompr.c')]
r = subprocess.run(['gcc', '-std=gnu11', '-O1', '-g', '-fPIC', '-shared', '-w', '-DPOSIX_MADV_DISCARD_NP=4', '-Dposix_madvise=t_discard', '-include', 'stddef.h', '-I' + FT] + ['-I' + os.path.join(ROOT, d) for d in ('tools/pc', 'app/bb10', 'core/include', 'core/src', 'core/third_party/zlib')] + ['-o', so] +
                   [os.path.join(ROOT, f) for f in ('tools/test-gpu.c', 'app/bb10/gpu.c', 'app/bb10/shaders.c', 'app/bb10/smooth.c', 'app/bb10/raster.c', 'core/tests/mg_gfx_standin.c')] + z +
                   [libdir, '-lEGL', '-lGLESv2', '-ldl', '-lm', '-lpthread'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
if r.returncode: sys.exit(r.stdout.decode()[-3500:])
os.environ.setdefault('LIBGL_ALWAYS_SOFTWARE', '1')
T = C.CDLL(so)
T.t_canvas.restype = C.c_void_p
T.t_said.restype = C.c_char_p
W, H = 200, 180
F, P, U = C.c_float, C.c_void_p, C.c_uint32
floats = lambda v: (F * max(1, len(v)))(*v)
R = random.Random(int(os.environ.get('SEED', '7')))


def rounded(l, t, r, b, q):
    o = (F * 48)()
    n = T.t_round_path(o, F(l), F(t), F(r), F(b), F(q))
    return list(o[:n])


class Canvas:
    def __init__(self, gpu):
        self.g = gpu
        self.px = np.zeros((H, W, 4), np.uint8)
        self.px[...] = (90, 60, 30, 255)
        self.c = P(T.t_canvas(gpu, self.px.ctypes.data_as(P), W, H))
        if not self.c.value: sys.exit('the canvas did not go to the graphics processor:\n' + T.t_said().decode())
        self.m([1, 0, 0, 0, 1, 0])
    def m(self, m): T.t_matrix(self.g, self.c, floats(m))
    def save(self): T.t_save(self.g, self.c)
    def layer(self, alpha): T.t_layer(self.g, self.c, alpha, 3)
    def blur(self, bounds, alpha, rx, ry, clamp): T.t_layer_blur(self.g, self.c, floats(bounds), alpha, F(rx), F(ry), clamp)
    def restore(self): T.t_restore(self.g, self.c)
    def clip(self, path, op=1): T.t_clip(self.g, self.c, floats(path), len(path), 0, op)
    def color(self, color): T.t_color(self.g, self.c, U(color), 3)
    def path(self, path, fill, color, style, width, cap, join): T.t_path(self.g, self.c, floats(path), len(path), fill, U(color), style, F(width), cap, join)
    def round(self, l, t, r, b, q, color, style, width, gradient): T.t_round(self.g, self.c, F(l), F(t), F(r), F(b), F(q), U(color), style, F(width), 3, gradient)
    def pattern(self, l, t, r, b, q, path, i, tile, m, color, filt):
        im = PICTURES[i]
        T.t_pattern(self.g, self.c, F(l), F(t), F(r), F(b), F(q), path, im.ctypes.data_as(ctypes.c_void_p), im.shape[1], im.shape[0], i + 1, tile, (F * 6)(*m) if m else None, U(color), int(filt))
    def rect(self, l, t, r, b, color, blend, gradient): T.t_round(self.g, self.c, F(l), F(t), F(r), F(b), F(0), U(color), 0, F(0), blend, gradient)
    def bitmap(self, im, id, src, dst, color, filt): T.t_bitmap(self.g, self.c, im.ctypes.data_as(P), im.shape[1], im.shape[0], id, floats(src), floats(dst), U(color), filt)
    def end(self): T.t_end(self.g, self.c); return self.px


def picture(w, h, clear):
    y, x = np.mgrid[0:h, 0:w]
    c = np.stack([(x * 5 + y * 3) % 256, (x * 2 + y * 4) % 256, (x + y) * 3 % 256], 2)
    a = np.where((x - w / 2) ** 2 + (y - h / 2) ** 2 < (min(w, h) / 2) ** 2, 255, 90)[..., None] if clear else np.full((h, w, 1), 255)
    return np.ascontiguousarray(np.concatenate([(c * a + 127) // 255, a], 2).astype(np.uint8))


PICTURES = [picture(40, 30, False), picture(64, 64, True), picture(17, 23, True)]


def figure(closed=True):
    p = [0, R.uniform(10, 190), R.uniform(10, 170)]
    for _ in range(R.randint(2, 5)):
        v = R.choice((1, 3))
        p += [v] + [R.uniform(5, 175) for _ in range(2 if v == 1 else 6)]
    return p + ([4] if closed else [])


def icon(x, y, s):
    """A house with a door and a ring round it, as icons are."""
    return [0, x, y - s, 1, x + s, y, 1, x + s * .7, y, 1, x + s * .7, y + s * .8, 1, x + s * .2, y + s * .8, 1, x + s * .2, y + s * .3, 1, x - s * .2, y + s * .3, 1, x - s * .2, y + s * .8,
            1, x - s * .7, y + s * .8, 1, x - s * .7, y, 1, x - s, y, 4]


def box():
    l, t = R.randint(5, 90), R.randint(5, 80)
    return l, t, l + R.randint(20, 100), t + R.randint(20, 90)


def matrix(turned):
    k = R.randrange(5 if turned else 4)
    if k < 2: return [1, 0, 0, 0, 1, 0]
    if k == 2: return [1, 0, R.uniform(-9, 9), 0, 1, R.uniform(-9, 9)]
    if k == 3: s = R.uniform(.6, 1.3); return [s, 0, R.uniform(-5, 20), 0, s, R.uniform(-5, 20)]
    a = R.uniform(-.6, .6)
    return [math.cos(a), -math.sin(a), 100 - 100 * math.cos(a) + 90 * math.sin(a), math.sin(a), math.cos(a), 90 - 100 * math.sin(a) - 90 * math.cos(a)]


def scene(kind):
    """What a scene is made of: 0 shapes, 1 with clips that have round corners, 2 with layers too, 3 with clips by any path."""
    ops, depth = [], 0
    for _ in range(R.randint(5, 18)):
        k = R.randrange(12)
        color = R.choice((255, 255, 150, 70)) << 24 | R.randrange(1 << 24)
        if k == 0: ops.append(('path', figure(), R.randrange(2), color, 0, 0, 0, 0))
        elif k == 1: ops.append(('path', icon(R.uniform(30, 170), R.uniform(30, 150), R.uniform(8, 25)), 0, color, 0, 0, 0, 0))
        elif k == 2: ops.append(('path', figure(R.random() < .5), 0, color, 1, R.choice((1.5, 3, 8)), R.randrange(3), R.choice((1, 2))))
        elif k == 3: ops.append(('round', *box(), R.choice((3, 8, 16, -1)), color, 0, 0, 0))
        elif k in (4, 5):
            l, t, r, b = box()
            q = R.choice((2, 8, 16, -1))
            if q < 0: r = l + (b - t)
            ops.append(('round', l, t, r, b, q, color, 1, R.choice((1, 2, 5)), 0))
        elif k == 6: ops.append(('round', *box(), R.choice((8, 0)), color | 0xFF000000, 0, 0, 1))
        elif k == 7: ops.append(('m', matrix(kind != 1 or R.random() < .2)))
        elif k == 8 and kind:
            l, t, r, b = box()
            ops.append(('clip', rounded(l, t, r + 40, b + 40, R.choice((0, 6, 14, 30)))) if kind < 3 or R.random() < .5 else ('clip', figure(), R.choice((1, 1, 0))))
        elif k == 9 and depth < 5: ops.append(('layer', R.choice((255, 140))) if kind == 2 and R.random() < .5 else ('save',)); depth += 1
        elif k == 10 and depth: ops.append(('restore',)); ops.append(('m', matrix(False))); depth -= 1
        else:
            i = R.randrange(3)
            im = PICTURES[i]
            l, t, r, b = box()
            ops.append(('bitmap', im, i + 1, [0, 0, im.shape[1], im.shape[0]], [l, t, r, b], R.choice((255, 255, 120)) << 24, R.random() < .2))
    return ops + [('restore',)] * depth


T.t_init()
bad, shown = 0, 0
for kind, name, count, most, mean in ((0, 'shapes, outlines and pictures', 160, 40, 1.6), (1, 'clips with round corners', 200, 40, 1.6), (2, 'and layers', 160, 40, 1.8), (3, 'and clips by any path', 100, 150, 2)):
    worst, wrong = [], 0
    for n in range(count):
        ops, out = scene(kind), []
        if n % 9 == 4: T.player_gpu_trim()     # as where the phone is short of memory: what was not drawn lately is put there again
        for gpu in (0, 1):
            c = Canvas(gpu)
            for op in ops: getattr(c, op[0])(*op[1:])
            out.append(c.end())
        d = np.abs(out[0].astype(int) - out[1].astype(int)).max(axis=2)
        far = int((d > 90).sum())
        worst.append((far, round(float(d.mean()), 2), n))
        # (A line's edges under a turn are further from the same in the two; and a scene's many edges lie on one another.)
        if far > most + 12 * len(ops) or d.mean() > mean:
            wrong += 1
            if shown < 6:
                shown += 1
                print('  DIFFERS: %s, scene %d: %s: %d pixels far off, %.2f on the average' % (name, n, ' '.join(o[0] for o in ops), far, d.mean()))
                try:
                    from PIL import Image
                    Image.fromarray(np.concatenate([out[0][..., [2, 1, 0]], out[1][..., [2, 1, 0]], np.repeat(np.minimum(d * 2, 255)[..., None], 3, 2).astype(np.uint8)], axis=1)).resize((W * 6, H * 2), 0).save(os.path.join(WORK, 'gpu%d.png' % shown))
                except ImportError: pass
    worst.sort(reverse=True)
    print('%s: %d scenes, %d differ; the worst (pixels far off, the average, which): %s; the average of all %.2f of 255' % (name, count, wrong, worst[:3], sum(w[1] for w in worst) / count))
    bad += wrong


# Shapes filled with a picture: the whole canvas in a small one repeated, faces made round, by each tile, under matrices of the picture's and of the canvas's, through clips, in layers, tinted.
worst = []
for n in range(int(os.environ.get('PATTERNS', '260'))):
    ops = [o for o in scene(0) if o[0] != 'm'][:3]
    if n % 6 == 1: ops.append(('clip', rounded(20, 20, 180, 160, 30)))
    if n % 6 == 2: ops.append(('clip', figure()))
    if n % 6 == 3: ops.append(('m', [1.25, 0, 3, 0, 1.25, 5]))
    if n % 6 == 4: ops.append(('m', matrix(True)))
    if n % 6 == 5: ops.append(('layer', R.choice((255, 160))))
    for _ in range(3):
        i, tile, s = R.randrange(3), R.randrange(3), R.choice((1, 1, R.uniform(.5, 3)))
        l, t, r, b = box()
        q = R.choice((0, 0, 9, 20, -1, -1))
        if q < 0: r = l + (b - t)
        whole = R.random() < .3
        m = R.choice((None, [s, 0, l, 0, s, t], [s, 0, R.uniform(-90, 90), 0, s, R.uniform(-90, 90)], [s * .8, -s * .6, l, s * .6, s * .8, t]))
        ops.append(('pattern', *((-1e6, -1e6, 1e6, 1e6, 0, 0) if whole and n % 6 != 4 else (0, 0, W, H, 0, 0) if whole else (l, t, r, b, q, q != 0 and R.random() < .4)), i, tile, m,
                    R.choice((255, 255, 120)) << 24, R.random() < .2))
    if n % 6 == 5: ops.append(('restore',))
    if n % 4 == 1:
        # (A picture with its shadow, again and again, moved by whole pixels, as a list's icons are.)
        i = R.randrange(3)
        im, at = PICTURES[i], [R.uniform(5, 40), R.uniform(5, 40)]
        for k in range(5): ops += [('m', [1, 0, k * 23, 0, 1, k * 11]), ('bitmap', im, i + 1, [0, 0, im.shape[1], im.shape[0]], [at[0], at[1], at[0] + im.shape[1], at[1] + im.shape[0]], 255 << 24, 2)]
    out = []
    for gpu in (0, 1):
        c = Canvas(gpu)
        for op in ops: getattr(c, op[0])(*op[1:])
        out.append(c.end())
    d = np.abs(out[0].astype(int) - out[1].astype(int)).max(axis=2)
    worst.append((int((d > 60).sum()), round(float(d.mean()), 2), n % 6, n))
    if os.environ.get('PATTERN_SHOW') and str(n) in os.environ['PATTERN_SHOW'].split(','):
        from PIL import Image
        Image.fromarray(np.concatenate([out[0][..., [2, 1, 0]], out[1][..., [2, 1, 0]], np.repeat(np.minimum(d * 2, 255)[..., None], 3, 2).astype(np.uint8)], axis=1)).resize((W * 6, H * 2), 0).save(os.path.join(WORK, 'pattern-%d.png' % n))
worst.sort(reverse=True)
wrong = sum(w[0] > 500 or w[1] > 2.2 for w in worst)
bad += wrong
print('shapes filled with a picture: %d scenes, %d differ; the worst (pixels far off, the average, through what, which): %s; the average of all %.2f of 255' % (len(worst), wrong, worst[:8], sum(w[1] for w in worst) / len(worst)))

# Rectangles by each blend mode, of a colour and of a gradient, on the picture and in a layer, through clips: a list's edge that fades is one (a gradient by DST_OUT).
worst = []
for n in range(int(os.environ.get('BLENDS', '228'))):
    blend = n % 19
    ops = [o for o in scene(0) if o[0] != 'm'][:5]
    if n % 2: ops.insert(0, ('layer', R.choice((255, 160))))
    if n % 5 == 1: ops.append(('clip', rounded(20, 20, 180, 160, 30)))
    if n % 5 == 2: ops.append(('clip', figure()))
    if n % 5 == 3: ops.append(('m', [1.25, 0, 3, 0, .8, 5]))
    ops += [('rect', *box(), R.choice((0xFF000000, 0x90000000, 0xFF000000)) | R.randrange(1 << 24), blend, R.randrange(2)) for _ in range(2)]
    if n % 2: ops.append(('restore',))
    out = []
    for gpu in (0, 1):
        c = Canvas(gpu)
        for op in ops: getattr(c, op[0])(*op[1:])
        out.append(c.end())
    d = np.abs(out[0].astype(int) - out[1].astype(int)).max(axis=2)
    worst.append((int((d > 60).sum()), round(float(d.mean()), 2), blend, n))
    if os.environ.get('BLEND_SHOW') and str(n) in os.environ['BLEND_SHOW'].split(','):
        from PIL import Image
        Image.fromarray(np.concatenate([out[0][..., [2, 1, 0]], out[1][..., [2, 1, 0]], np.repeat(np.minimum(d * 2, 255)[..., None], 3, 2).astype(np.uint8)], axis=1)).resize((W * 6, H * 2)).save(os.path.join(WORK, 'blend-%d.png' % n))
worst.sort(reverse=True)
# (An edge between two pixels is smooth in memory and on one of the two here, as every rectangle's is; and so is a path's as a clip. Two rectangles have up to 760 pixels of it.)
wrong = sum(w[0] > 700 or w[1] > 1.7 for w in worst)
bad += wrong
print('rectangles by each blend mode: %d scenes, %d differ; the worst (pixels far off, the average, the mode, which): %s; the average of all %.2f of 255' % (len(worst), wrong, worst[:6], sum(w[1] for w in worst) / len(worst)))

# Blurred layers, by the exact Gaussian of the canvas in memory: any radius, bounds within the canvas and all of it, edges clamped and not, one within another, under a matrix that scales.
worst = []
for n in range(int(os.environ.get('BLURS', '160'))):
    radius, clamp = R.choice((1, 2, 3, 4, 6, 8, 12, 16, 20, 25, 40, 70, 150)), R.randrange(2)
    bounds = R.choice((box(), box(), (0, 0, W, H), (21, 13, 170, 151)))
    ops = [o for o in scene(0) if o[0] != 'm'][:6]
    if n % 3 == 0: ops.insert(0, ('color', R.choice((0xFFE02020, 0xFFFFFFFF, 0x8020A0E0))))
    ops = [('blur', bounds, R.choice((255, 255, 130)), radius, radius, clamp)] + ops + [('restore',)]
    if n % 8 == 5: ops = [('m', matrix(False))] + ops
    if n % 8 == 6: ops = [('blur', (5, 5, 190, 170), 255, 5, 5, 1)] + ops + [('path', figure(), 0, 0xFF20C040, 0, 0, 0, 0), ('restore',)]
    if n % 8 == 7: ops = [('clip', rounded(20, 20, 180, 160, 30))] + ops
    if n % 9 == 4: T.player_gpu_trim()
    out = []
    for gpu in (0, 1):
        c = Canvas(gpu)
        for op in ops: getattr(c, op[0])(*op[1:])
        out.append(c.end())
    d = np.abs(out[0].astype(int) - out[1].astype(int)).max(axis=2)
    worst.append((int(np.percentile(d, 99.5)), int(d.max()), round(float(d.mean()), 2), radius, clamp, n))
    if os.environ.get('BLUR_SHOW') and worst[-1][0] > 12:
        from PIL import Image
        Image.fromarray(np.concatenate([out[0][..., [2, 1, 0]], out[1][..., [2, 1, 0]], np.repeat(np.minimum(d * 8, 255)[..., None], 3, 2).astype(np.uint8)], axis=1)).resize((W * 6, H * 2)).save(os.path.join(WORK, 'blur-%d.png' % n))
worst.sort(reverse=True)
# (Under a matrix that scales, a rectangle's edge can be a pixel away in the two before it is blurred.)
wrong = sum(w[0] > 24 or w[2] > 1.5 for w in worst)
bad += wrong
print('blurred layers: %d, %d differ; the worst (99.5 of 100 pixels within, the furthest, the average; radius, clamped, which): %s; the average of all %.2f of 255' % (len(worst), wrong, worst[:6], sum(w[2] for w in worst) / len(worst)))
for r in sorted({w[3] for w in worst}):
    if os.environ.get('BLUR_SHOW'): print('  radius %d: %s' % (r, [w[:3] for w in worst if w[3] == r][:3]))

# A part of such a layer drawn by itself, through a clip of any kind, is the whole's part: what lies beyond the clip is carried in by the blur (megler.h, save_layer_blur).
worst = []
for n in range(int(os.environ.get('PARTS', '120'))):
    radius, clamp = R.choice((1, 2, 4, 7, 12, 20, 33, 60)), R.randrange(2)
    ops = [o for o in scene(3 if n % 5 == 2 else 0) if o[0] != 'm'][:7]
    ops = [('blur', R.choice((box(), (0, 0, W, H), (21, 13, 170, 151))), R.choice((255, 140)), radius, radius, clamp)] + ops + [('restore',)] * (1 + sum(o[0] in ('save', 'layer') for o in ops) - sum(o[0] == 'restore' for o in ops))
    if n % 7 == 3: ops = [('m', matrix(True))] + ops
    l, t, r, b = box()
    clip = ('clip', ([0, l, t, 1, r, t, 1, r, b, 1, l, b, 4], rounded(l, t, r, b, 9), figure())[n % 3])
    one = []
    for gpu in (0, 1):
        for part in (0, 1):
            c = Canvas(gpu)
            for op in ([clip] if part else []) + ops: getattr(c, op[0])(*op[1:])
            one.append(c.end())
    # (Well within the clip: its edge is smooth in memory, and here where it is round.)
    seen = np.ones((H, W), bool)
    for gpu in (0, 1):
        c = Canvas(gpu)
        c.color(0xFF000000), c.clip(*clip[1:]), c.color(0xFFFFFFFF)
        seen &= c.end()[..., 0] == 255
    for gpu in (0, 1):
        d = np.abs(one[2 * gpu].astype(int) - one[2 * gpu + 1].astype(int)).max(axis=2)[seen]
        if len(d): worst.append((int(d.max()), round(float(d.mean()), 3), 'by the GPU' if gpu else 'in memory', radius, clamp, n))
worst.sort(reverse=True)
wrong = sum(w[0] > 4 for w in worst)
bad += wrong
print('parts of blurred layers: %d, %d differ from the whole; the worst (the furthest, the average, where, radius, clamped, which): %s' % (len(worst), wrong, worst[:6]))

# An app out of sight gives its pictures back (gpu.c, hidden_give): what is drawn in the window afterwards, all of it, is what it would have been.
wrong = 0
for n in range(int(os.environ.get('GIVEN', '60'))):
    before, after = [scene(R.choice((0, 1, 2))) for _ in range(2)]
    whole = [('m', [1, 0, 0, 0, 1, 0]), ('color', 0xFF406080), ('save',)] + after + [('restore',)] * (1 + sum(o[0] in ('save', 'layer', 'blur') for o in after) - sum(o[0] == 'restore' for o in after))
    first = [('save',)] + before + [('restore',)] * (1 + sum(o[0] in ('save', 'layer', 'blur') for o in before) - sum(o[0] == 'restore' for o in before))
    got = []
    for given in (0, 1, 2):
        c = Canvas(1)
        for op in (first if given else []): getattr(c, op[0])(*op[1:])
        for _ in range(given): T.t_give()
        for op in whole: getattr(c, op[0])(*op[1:])
        got.append(c.end().copy())
    if not np.array_equal(got[0], got[1]) or not np.array_equal(got[0], got[2]): wrong += 1
bad += wrong
print('windows drawn again after their pictures were given back: %d, %d differ' % (n + 1, wrong))


def drawn(*ops):
    c = Canvas(1)
    for op in ops: getattr(c, op[0])(*op[1:])
    return c.end()


def check(what, ok):
    global bad
    if not ok: print('  WRONG', what); bad += 1


# (Their edges smooth, which the stencil's are not: pixels that are neither the one colour nor the other at each of the corners, and none along the sides.)
between = lambda px: ((px[..., 0] > 95) & (px[..., 0] < 250))
one = drawn(('clip', rounded(20, 20, 180, 160, 30)), ('color', 0xFFFFFFFF))
corners = [between(one[20:52, 20:52]), between(one[20:52, 148:180]), between(one[128:160, 20:52]), between(one[128:160, 148:180])]
check('a clip with round corners is smooth at each', all(25 < k.sum() < 90 for k in corners) and not between(one[60:120]).any() and one[90, 100, 0] == 255 and one[22, 22, 0] == 90)
check('its corners are alike', np.array_equal(corners[0], corners[1][:, ::-1]) and np.array_equal(corners[0], corners[2][::-1]))
top = rounded(20, 20, 180, 160, 30)
flat = [0, 50, 20, 1, 150, 20, 3, 166.569, 20, 180, 33.431, 180, 50, 1, 180, 160, 1, 20, 160, 1, 20, 50, 3, 20, 33.431, 33.431, 20, 50, 20, 4]
two = drawn(('clip', flat), ('color', 0xFFFFFFFF))
check('two corners round and two not', np.abs(two[20:90].astype(int) - one[20:90]).max() <= 3 and two[158, 22, 0] == 255 and two[158, 177, 0] == 255)
inner = drawn(('clip', rounded(10, 10, 190, 170, 40)), ('save',), ('clip', top), ('color', 0xFFFFFFFF), ('restore',), ('path', [0, 0, 90, 1, 200, 90, 1, 200, 100, 1, 0, 100, 4], 0, 0xFF000000, 0, 0, 0, 0))
check('one within another, and the outer one after it', 25 < between(inner[20:52, 20:52]).sum() < 90 and inner[95, 100, 0] == 0 and inner[95, 5, 0] == 90 and inner[95, 12, 0] == 0)
layered = drawn(('clip', top), ('layer', 255), ('color', 0xFFFFFFFF), ('restore',))
check('a layer put on through it is cut once', np.abs(layered.astype(int) - one).max() <= 2)
said = T.t_said().decode()
if 'not compiled' in said or 'not made' in said: print(said); bad += 1
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(bad != 0)
