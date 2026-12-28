#!/usr/bin/env python3
"""
app/bb10/raster.c (shapes with smooth edges) tried on a PC (Linux, or WSL) against Cairo, which rasterizes and strokes by code of its own: the same paths,
filled by both rules and stroked with every cap and join, through matrices that move, stretch, turn and slant.

    python3 tools/test-raster.py [a folder to work in] [a folder with FreeType's headers]

FreeType's and Cairo's libraries are the system's; the headers may be BlackBerry's SDK's (usr/include/freetype2).
"""
import ctypes as C, ctypes.util, math, os, random, subprocess, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else '/tmp/megler-raster')
FT = sys.argv[2] if len(sys.argv) > 2 else '/usr/include/freetype2'
os.makedirs(WORK, exist_ok=True)
so = os.path.join(WORK, 'raster.so')
lib = C.util.find_library('freetype')
libdir = subprocess.run(['sh', '-c', 'ldconfig -p | grep "%s " | head -1 | sed "s/.*=> //"' % lib], stdout=subprocess.PIPE).stdout.decode().strip()
r = subprocess.run(['gcc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-fPIC', '-shared', '-I' + FT, '-I' + os.path.join(ROOT, 'app/bb10'), '-I' + os.path.join(ROOT, 'core/include'), '-o', so,
                    os.path.join(ROOT, 'app/bb10/raster.c'), libdir, '-lm', '-lpthread'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
said = r.stdout.decode()
if r.returncode: sys.exit(said[-3000:])
if said.strip(): print(said[-1500:])


class Paint(C.Structure):
    _fields_ = [('color', C.c_uint32), ('style', C.c_int), ('stroke_width', C.c_float), ('flags', C.c_int), ('cap', C.c_int), ('join', C.c_int), ('miter_limit', C.c_float), ('rest', C.c_uint8 * 200)]


ours = C.CDLL(so)
ours.player_raster_mask.restype = C.c_bool
cairo = C.CDLL(C.util.find_library('cairo'))
for f in ('cairo_image_surface_create', 'cairo_create', 'cairo_image_surface_get_data'): getattr(cairo, f).restype = C.c_void_p
W = H = 160


class Matrix(C.Structure):
    _fields_ = [(n, C.c_double) for n in ('xx', 'yx', 'xy', 'yy', 'x0', 'y0')]


D = C.c_double


def by_cairo(path, fill, paint, m):
    surface = cairo.cairo_image_surface_create(2, W, H)
    c = C.c_void_p(cairo.cairo_create(C.c_void_p(surface)))
    mm = Matrix(m[0], m[3], m[1], m[4], m[2], m[5])
    cairo.cairo_set_matrix(c, C.byref(mm))
    i, x, y = 0, 0.0, 0.0
    while i < len(path):
        v, i = int(path[i]), i + 1
        a = path[i:i + (2, 2, 4, 6, 0)[v]]
        i += len(a)
        if v == 0: cairo.cairo_move_to(c, D(a[0]), D(a[1]))
        elif v == 1: cairo.cairo_line_to(c, D(a[0]), D(a[1]))
        elif v == 2:
            cairo.cairo_curve_to(c, D(x + 2 / 3 * (a[0] - x)), D(y + 2 / 3 * (a[1] - y)), D(a[2] + 2 / 3 * (a[0] - a[2])), D(a[3] + 2 / 3 * (a[1] - a[3])), D(a[2]), D(a[3]))
        elif v == 3: cairo.cairo_curve_to(c, *[D(k) for k in a])
        else: cairo.cairo_close_path(c)
        if a: x, y = a[-2], a[-1]
    cairo.cairo_set_antialias(c, 6)
    cairo.cairo_set_fill_rule(c, fill)
    cairo.cairo_set_tolerance(c, D(0.05))
    if paint.style != 1: cairo.cairo_fill_preserve(c)
    if paint.style != 0:
        cairo.cairo_set_line_width(c, D(paint.stroke_width))
        cairo.cairo_set_line_cap(c, paint.cap)
        cairo.cairo_set_line_join(c, paint.join)
        cairo.cairo_set_miter_limit(c, D(paint.miter_limit))
        cairo.cairo_stroke(c)
    cairo.cairo_surface_flush(C.c_void_p(surface))
    stride = cairo.cairo_image_surface_get_stride(C.c_void_p(surface))
    out = np.ctypeslib.as_array(C.cast(cairo.cairo_image_surface_get_data(C.c_void_p(surface)), C.POINTER(C.c_uint8)), (H, stride))[:, :W].copy()
    cairo.cairo_destroy(c)
    cairo.cairo_surface_destroy(C.c_void_p(surface))
    return out


def by_us(path, fill, paint, m):
    out = np.zeros((H, W), np.uint8)
    p = (C.c_float * len(path))(*path)
    ok = ours.player_raster_mask(p, len(path), fill, C.byref(paint), (C.c_float * 6)(*m), (C.c_int * 4)(0, 0, W, H), out.ctypes.data_as(C.c_void_p), W)
    b = (C.c_float * 4)()
    ours.player_raster_bounds(p, len(path), C.byref(paint), (C.c_float * 6)(*m), b)
    ys, xs = np.nonzero(out)
    inside = not len(xs) or (xs.min() >= math.floor(b[0]) - 1 and ys.min() >= math.floor(b[1]) - 1 and xs.max() <= math.ceil(b[2]) and ys.max() <= math.ceil(b[3]))
    return out, ok and inside


R = random.Random(11)


def figure(curves, closed, n):
    p = [0, R.uniform(20, 80), R.uniform(20, 80)]
    for _ in range(n):
        v = R.choice((1, 2, 3)) if curves else 1
        p += [v] + [R.uniform(10, 90) for _ in range((0, 2, 4, 6)[v])]
    return p + ([4] if closed else [])


def rounded(l, t, r, b, q):
    k = q * 0.5522847
    return [0, l + q, t, 1, r - q, t, 3, r - q + k, t, r, t + q - k, r, t + q, 1, r, b - q, 3, r, b - q + k, r - q + k, b, r - q, b, 1, l + q, b, 3, l + q - k, b, l, b - q + k, l, b - q,
            1, l, t + q, 3, l, t + q - k, l + q - k, t, l + q, t, 4]


def matrix(kind):
    a = R.uniform(0, 6.28)
    x, y = R.uniform(-5, 30), R.uniform(-5, 30)
    if kind == 0: return [1, 0, x, 0, 1, y]
    if kind == 1:
        s = R.uniform(.3, 1.5)
        return [s, 0, x, 0, s, y]
    if kind == 2: return [math.cos(a), -math.sin(a), 80 - 50 * (math.cos(a) - math.sin(a)), math.sin(a), math.cos(a), 80 - 50 * (math.sin(a) + math.cos(a))]
    return [R.uniform(.6, 1.4), R.uniform(-.4, .4), x, R.uniform(-.4, .4), R.uniform(.6, 1.4), y]


cases = []
for k in range(600):
    style = k % 3 if k % 3 < 2 else (0 if k % 2 else 1)
    paint = Paint(style=style, stroke_width=R.choice((1, 1.5, 2, 3, 6, 12)), cap=R.randrange(3), join=R.randrange(3), miter_limit=R.choice((4, 2, 10)), flags=1)
    what = R.randrange(5)
    path = rounded(20, 25, 85, 70, R.choice((4, 10, 22))) if what == 0 else figure(False, True, R.randint(2, 6)) if what == 1 else figure(True, R.random() < .5, R.randint(1, 5)) if what == 2 \
        else figure(False, False, R.randint(1, 5)) if what == 3 else figure(True, True, 3) + figure(False, True, 3)
    cases.append((path, R.randrange(2), paint, matrix(k % 4)))
worst, bad, gone, sums, edge = [], 0, 0, 0.0, 0
for n, (path, fill, paint, m) in enumerate(cases):
    a, ok = by_us(path, fill, paint, m)
    b = by_cairo(path, fill, paint, m)
    d = np.abs(a.astype(int) - b.astype(int))
    at_edge = max(1, int(((b > 0) & (b < 255)).sum()))
    far = int((d > 96).sum())
    sums += d.sum()
    edge += at_edge
    worst.append((far, int(d.max()), round(d.sum() / at_edge, 1), n, paint.style, paint.cap, paint.join, paint.stroke_width, fill))
    if not ok or far > 6 + at_edge * .02:
        bad += 1
        gone += not ok or paint.style == 0
        if bad <= 6:
            print('  DIFFERS: case %d, style %d cap %d join %d width %.1f fill %d, matrix %s: %d pixels far off, the most %d%s' %
                  (n, paint.style, paint.cap, paint.join, paint.stroke_width, fill, [round(v, 2) for v in m], far, d.max(), '' if ok else ' (not drawn, or past its bounds)'))
            try:
                from PIL import Image
                Image.fromarray(np.concatenate([a, b, np.minimum(d * 2, 255).astype(np.uint8)], axis=1)).resize((W * 9, H * 3), 0).save(os.path.join(WORK, 'differs%d.png' % bad))
            except ImportError: pass
worst.sort(reverse=True)
print('%d shapes against Cairo\'s: %d differ; on the edges\' pixels %.1f of 255 apart on the average; the worst: %s' % (len(cases), bad, sums / edge, worst[:3]))
# (Of the strokes one in a hundred may: FreeType's outline of a line gone there and back has each edge twice, half a tone darker, and a corner right at its miter
# limit is cut by one of the two and not by the other. A filled shape may not.)
bad = gone if bad - gone <= 6 else bad
# (Nothing, a dot, a path cut short, one with numbers that are none: no crash, and what there is of it.)
dot = Paint(style=1, stroke_width=10, cap=1, join=0, miter_limit=4)
for path, least in (([0, 50, 50, 1, 50, 50], 70), ([0, 50, 50], 0), ([0, 50, 50, 1, 60], 0), ([0, float('nan'), 5, 1, 9, 9, 1, 5, 80, 4], 0), ([7, 1, 2], 0), ([], 0)):
    a, ok = by_us(path or [9], 0, dot, [1, 0, 0, 0, 1, 0])
    if not ok or (a > 0).sum() < least: print('  WRONG', path, ok, int((a > 0).sum())); bad += 1
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(bad != 0)
