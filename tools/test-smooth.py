#!/usr/bin/env python3
"""
The BlackBerry player's canvases in memory (app/bb10/smooth.c, raster.c, over core/tests/mg_gfx_standin.c) tried on a PC (Linux, or WSL): whole scenes -- shapes, strokes,
clips by a path within one another, layers, pictures scaled and turned -- drawn by them and by Cairo, and compared; what Cairo has no like of, by what it has to be.

    python3 tools/test-smooth.py [a folder to work in] [a folder with FreeType's headers]
"""
import ctypes as C, ctypes.util, math, os, random, subprocess, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/megler-smooth')
FT = sys.argv[2] if len(sys.argv) > 2 else '/usr/include/freetype2'
os.makedirs(WORK, exist_ok=True)
so = os.path.join(WORK, 'smooth.so')
libdir = subprocess.run(['sh', '-c', 'ldconfig -p | grep "%s " | head -1 | sed "s/.*=> //"' % C.util.find_library('freetype')], stdout=subprocess.PIPE).stdout.decode().strip()
z = [os.path.join(ROOT, 'core/third_party/zlib', f) for f in ('adler32.c', 'crc32.c', 'deflate.c', 'inflate.c', 'inffast.c', 'inftrees.c', 'trees.c', 'zutil.c', 'compress.c', 'uncompr.c')]
r = subprocess.run(['gcc', '-std=gnu11', '-O1', '-g', '-fPIC', '-shared', '-w', '-I' + FT] + ['-I' + os.path.join(ROOT, d) for d in ('app/bb10', 'core/include', 'core/src', 'core/third_party/zlib')] + ['-o', so] +
                   [os.path.join(ROOT, f) for f in ('tools/test-smooth.c', 'app/bb10/smooth.c', 'app/bb10/raster.c', 'core/tests/mg_gfx_standin.c')] + z + [libdir, '-lm', '-lpthread'],
                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
if r.returncode: sys.exit(r.stdout.decode()[-3500:])
T = C.CDLL(so)
T.t_canvas.restype = C.c_void_p
K = C.CDLL(C.util.find_library('cairo'))
for f in ('cairo_image_surface_create_for_data', 'cairo_create', 'cairo_pattern_create_for_surface', 'cairo_get_source'): getattr(K, f).restype = C.c_void_p
W = H = 150
F, D, P = C.c_float, C.c_double, C.c_void_p


class Matrix(C.Structure):
    _fields_ = [(n, D) for n in ('xx', 'yx', 'xy', 'yy', 'x0', 'y0')]


def floats(v): return (F * max(1, len(v)))(*v)


class Ours:
    def __init__(self, px): self.c = P(T.t_canvas(px.ctypes.data_as(P), W, H)); self.m([1, 0, 0, 0, 1, 0])
    def m(self, m): T.t_matrix(self.c, floats(m))
    def save(self): T.t_save(self.c)
    def layer(self, alpha): T.t_layer(self.c, alpha, 3)
    def restore(self): T.t_restore(self.c)
    def clip(self, path, fill): T.t_clip(self.c, floats(path), len(path), fill, 1)
    def path(self, path, fill, color, style, width, cap, join): T.t_path(self.c, floats(path), len(path), fill, C.c_uint32(color), style, F(width), cap, join, F(4), 3)
    def bitmap(self, im, src, dst, alpha): T.t_bitmap(self.c, im.ctypes.data_as(P), im.shape[1], im.shape[0], floats(src), floats(dst), C.c_uint32(alpha << 24), 3)
    def end(self): T.t_free(self.c)


class Cairo:
    def __init__(self, px):
        self.s = P(K.cairo_image_surface_create_for_data(px.ctypes.data_as(P), 0, W, H, W * 4))
        self.c = P(K.cairo_create(self.s))
        K.cairo_set_antialias(self.c, 6)
        K.cairo_set_tolerance(self.c, D(0.05))
        K.cairo_set_miter_limit(self.c, D(4))
        self.groups = []
    def m(self, m): K.cairo_set_matrix(self.c, C.byref(Matrix(m[0], m[3], m[1], m[4], m[2], m[5])))
    def save(self): K.cairo_save(self.c); self.groups.append(None)
    def layer(self, alpha): K.cairo_save(self.c); K.cairo_push_group(self.c); self.groups.append(alpha)
    def restore(self):
        a = self.groups.pop()
        if a is not None:
            K.cairo_pop_group_to_source(self.c)
            K.cairo_paint_with_alpha(self.c, D(a / 255))
        K.cairo_restore(self.c)
    def trace(self, path):
        K.cairo_new_path(self.c)
        i, x, y = 0, 0.0, 0.0
        while i < len(path):
            v, i = int(path[i]), i + 1
            a = path[i:i + (2, 2, 4, 6, 0)[v]]
            i += len(a)
            if v == 0: K.cairo_move_to(self.c, D(a[0]), D(a[1]))
            elif v == 1: K.cairo_line_to(self.c, D(a[0]), D(a[1]))
            elif v == 3: K.cairo_curve_to(self.c, *[D(k) for k in a])
            else: K.cairo_close_path(self.c)
    def clip(self, path, fill): self.trace(path); K.cairo_set_fill_rule(self.c, fill); K.cairo_clip(self.c)
    def path(self, path, fill, color, style, width, cap, join):
        self.trace(path)
        K.cairo_set_source_rgba(self.c, *[D((color >> s & 255) / 255) for s in (16, 8, 0, 24)])
        K.cairo_set_fill_rule(self.c, fill)
        if style == 0: K.cairo_fill(self.c)
        else:
            K.cairo_set_line_width(self.c, D(width)); K.cairo_set_line_cap(self.c, cap); K.cairo_set_line_join(self.c, join)
            K.cairo_stroke(self.c)
    def bitmap(self, im, src, dst, alpha):
        part = im[int(src[1]):int(src[3]), int(src[0]):int(src[2])].copy()
        s = P(K.cairo_image_surface_create_for_data(part.ctypes.data_as(P), 0, part.shape[1], part.shape[0], part.shape[1] * 4))
        K.cairo_save(self.c)
        K.cairo_rectangle(self.c, D(dst[0]), D(dst[1]), D(dst[2] - dst[0]), D(dst[3] - dst[1]))
        K.cairo_clip(self.c)
        K.cairo_translate(self.c, D(dst[0]), D(dst[1]))
        K.cairo_scale(self.c, D((dst[2] - dst[0]) / part.shape[1]), D((dst[3] - dst[1]) / part.shape[0]))
        K.cairo_set_source_surface(self.c, s, D(0), D(0))
        p = P(K.cairo_get_source(self.c))
        K.cairo_pattern_set_filter(p, 4)
        K.cairo_pattern_set_extend(p, 3)
        K.cairo_paint_with_alpha(self.c, D(alpha / 255))
        K.cairo_restore(self.c)
        K.cairo_surface_flush(self.s)
        K.cairo_surface_destroy(s)
    def end(self): K.cairo_destroy(self.c); K.cairo_surface_flush(self.s); K.cairo_surface_destroy(self.s)


R = random.Random(3)
N = np.random.RandomState(3)


def figure(closed=True):
    p = [0, R.uniform(10, 140), R.uniform(10, 140)]
    for _ in range(R.randint(2, 5)):
        v = R.choice((1, 3))
        p += [v] + [R.uniform(5, 145) for _ in range(2 if v == 1 else 6)]
    return p + ([4] if closed else [])


def circle(x, y, q):
    k = q * 0.5522847
    return [0, x, y - q, 3, x + k, y - q, x + q, y - k, x + q, y, 3, x + q, y + k, x + k, y + q, x, y + q, 3, x - k, y + q, x - q, y + k, x - q, y, 3, x - q, y - k, x - k, y - q, x, y - q, 4]


def picture(w, h, clear):
    y, x = np.mgrid[0:h, 0:w]
    c = np.stack([(x * 9 + y * 3) % 256, (x * 2 + y * 7) % 256, (x * y // 3) % 256], 2)
    a = np.where((x - w / 2) ** 2 + (y - h / 2) ** 2 < (min(w, h) / 2) ** 2, 255, 90)[..., None] if clear else np.full((h, w, 1), 255)
    return np.ascontiguousarray(np.concatenate([(c * a + 127) // 255, a], 2).astype(np.uint8))


def matrix():
    k = R.randrange(4)
    if k < 2: return [1, 0, 0, 0, 1, 0]
    if k == 2: s = R.uniform(.5, 1.3); return [s, 0, R.uniform(-8, 20), 0, s, R.uniform(-8, 20)]
    a = R.uniform(-.6, .6)
    return [math.cos(a), -math.sin(a), 75 - 75 * (math.cos(a) - math.sin(a)), math.sin(a), math.cos(a), 75 - 75 * (math.sin(a) + math.cos(a))]


def scene():
    ops, depth = [], 0
    for _ in range(R.randint(4, 14)):
        k = R.randrange(10)
        color = (R.choice((255, 255, 128, 60)) << 24) | R.randrange(1 << 24)
        if k < 3: ops.append(('path', figure(), R.randrange(2), color, 0, 0, 0, 0))
        elif k == 3: ops.append(('path', figure(R.random() < .5), 0, color, 1, R.choice((1.5, 3, 8)), R.randrange(3), R.choice((1, 2))))
        elif k == 4: ops.append(('m', matrix()))
        elif k == 5: ops.append(('clip', circle(R.uniform(40, 110), R.uniform(40, 110), R.uniform(25, 60)) if R.random() < .6 else figure(), 0))
        elif k == 6 and depth < 4: ops.append(('save',)); depth += 1
        elif k == 7 and depth < 4: ops.append(('layer', R.choice((255, 140)))); depth += 1
        elif k == 8 and depth: ops.append(('restore',)); depth -= 1; ops.append(('m', matrix()))
        else:
            w, h = R.choice(((40, 30), (16, 16), (90, 120)))
            im = picture(w, h, R.random() < .5)
            x, y = R.uniform(0, 80), R.uniform(0, 80)
            dw, dh = R.choice(((60, 45), (33.5, 41.25), (w, h), (100, 20)))
            src = [0, 0, w, h] if R.random() < .6 else [4, 5, w - 3, h - 4]
            ops.append(('bitmap', im, src, [x, y, x + dw, y + dh], R.choice((255, 255, 120))))
    return ops + [('restore',)] * depth


bad = 0
worst = []
T.t_init(1)
for n in range(400):
    ops, out = scene(), []
    for kind in (Ours, Cairo):
        px = np.zeros((H, W, 4), np.uint8)
        px[..., 3] = 255
        c = kind(px)
        for op in ops: getattr(c, op[0])(*op[1:])
        c.end()
        out.append(px)
    d = np.abs(out[0].astype(int) - out[1].astype(int)).max(axis=2)
    far = int((d > 70).sum())
    worst.append((far, round(float(d.mean()), 2), n))
    # (Cairo smooths a picture's own border too, which Android draws on whole pixels: a few of the scenes' pictures lie half way between two.)
    if far > 60 + 60 * sum(o[0] == 'bitmap' for o in ops) or d.mean() > 2.2:
        bad += 1
        if bad <= 5:
            print('  DIFFERS: scene %d, %s: %d pixels far off, %.2f on the average' % (n, ' '.join(o[0] for o in ops), far, d.mean()))
            try:
                from PIL import Image
                Image.fromarray(np.concatenate([out[0][..., [2, 1, 0]], out[1][..., [2, 1, 0]], np.repeat(np.minimum(d * 2, 255)[..., None], 3, 2).astype(np.uint8)], axis=1)).resize((W * 9, H * 3), 0).save(os.path.join(WORK, 'scene%d.png' % bad))
            except ImportError: pass
worst.sort(reverse=True)
print('400 scenes against Cairo\'s: %d differ; the worst (pixels far off, the average, which): %s; the average of all %.2f of 255' % (bad, worst[:3], sum(w[1] for w in worst) / len(worst)))


# ---------------------------------------------------------------------------------------------------- by what it has to be

def ours(*ops):
    px = np.zeros((H, W, 4), np.uint8)
    c = P(T.t_canvas(px.ctypes.data_as(P), W, H))
    T.t_matrix(c, floats([1, 0, 0, 0, 1, 0]))
    for o in ops: o(c, px)
    T.t_free(c)
    return px


def check(what, ok):
    global bad
    if not ok: print('  WRONG', what); bad += 1


ring = circle(75, 75, 50)
fill = lambda color, blend=3: lambda c, px: T.t_round(c, F(0), F(0), F(W), F(H), F(0), F(0), C.c_uint32(color), 0, F(0), blend)
clip = lambda path, op=1: lambda c, px: T.t_clip(c, floats(path), len(path), 0, op)
flush = lambda c, px: T.t_flush(c)
a = ours(clip(ring), fill(0xFFFF0000))
check('a round clip never restored: whole as the canvas goes', a[75, 75, 3] == 255 and a[30, 30, 3] == 0 and 0 < a[25, 75 - 8, 3] < 255)
b = ours(clip(ring), fill(0xFFFF0000), flush, flush)
check('the same flushed twice', np.array_equal(a, b))
seen = []
b = ours(clip(ring), fill(0xFFFF0000), flush, lambda c, px: seen.append(px.copy()))
check('it is in the memory at the flush', np.array_equal(seen[0], a))
b = ours(clip(ring), clip([0, 75, 0, 1, 150, 0, 1, 150, 150, 1, 75, 150, 4]), fill(0xFFFF0000))
check('two clips in one state: half of it', b[75, 40, 3] == 0 and b[75, 100, 3] == 255 and np.array_equal(b[:, 76:], a[:, 76:]))
b = ours(clip(ring, 0), fill(0xFFFF0000))
check('cut out of the clip', np.abs(b[..., 3].astype(int) + a[..., 3] - 255).max() <= 1)
b = ours(fill(0xFF00FF00), clip(ring), fill(0, 0))
check('cleared through a round clip', b[75, 75, 3] == 0 and tuple(b[30, 30]) == (0, 255, 0, 255) and np.abs(b[..., 3].astype(int) + a[..., 3] - 255).max() <= 1)
b = ours(lambda c, px: T.t_round(c, F(25), F(25), F(125), F(125), F(-1), F(0), C.c_uint32(0xFF000000), 0, F(0), 3),
         lambda c, px: T.t_bitmap(c, picture(50, 50, False).ctypes.data_as(P), 50, 50, floats([0, 0, 50, 50]), floats([25, 25, 125, 125]), C.c_uint32(0xFF000000), 5))
check('a picture made round by SRC_IN', b[75, 75, 3] == 255 and b[27, 27, 3] == 0 and 0 < b[25, 67, 3] < 255 and (b[..., :3].max(axis=2) <= b[..., 3].astype(int) + 1).all())
b = ours(lambda c, px: T.t_round(c, F(20), F(20.5), F(60.25), F(60), F(0), F(0), C.c_uint32(0xFFFFFFFF), 0, F(0), 3))
check('a rectangle between pixels', b[40, 40, 3] == 255 and abs(int(b[20, 40, 3]) - 128) < 3 and abs(int(b[40, 60, 3]) - 64) < 3 and b[40, 19, 3] == 0)
# (Without the shell's asking everything is as it was: a path a pixel at a time, whole or not at all.)
T.t_init(0)
b = ours(clip(ring), fill(0xFFFF0000))
check('the stand-in by itself: a clip is its box', b[30, 30, 3] == 255 and b[20, 20, 3] == 0)
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(bad != 0)
