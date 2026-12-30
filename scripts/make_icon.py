"""Draws Son's icon: a koi of the pond behind the playlist (Source/UI/Pond.cpp), made of the same characters,
colours and marks. Needs nothing but Python.

    python scripts/make_icon.py        writes Resources/Icon/Son.png and Resources/Icon/SonSmall.png

Son.png is for big sizes. In SonSmall.png the koi is smooth and larger, because characters cannot be read there."""
import math, os, struct, zlib

CW, CH, SPINE = 6, 9, 18
GLYPHS = [[0,0,0,0,0,6,6],[0,4,4,0,4,4,0],[0,0,0,31,0,0,0],[0,4,4,31,4,4,0],[0,21,14,31,14,21,0],[17,17,10,4,10,17,17],
          [31,1,2,4,8,16,31],[14,17,17,31,17,17,17],[31,16,16,30,16,16,31],[14,17,19,21,25,17,14],[14,17,17,14,17,17,14],
          [14,17,23,21,23,16,15],[24,25,2,4,8,19,3],[10,10,31,10,31,10,10],[31,17,21,21,21,17,31]]
GROUND, FAINT, MIDDLE, BRIGHT = (7, 6, 14), (92, 200, 214), (236, 166, 206), (244, 242, 255)

def clamp(v, a=0.0, b=1.0): return max(a, min(b, v))
def smooth(a, b, v):
    t = clamp((v - a) / (b - a)); return t * t * (3 - 2 * t)
def mix(a, b, k): return tuple(x + (y - x) * k for x, y in zip(a, b))
def scramble(x, y, z):
    h = (x * 374761393 + y * 668265263 + z * 2147483647) & 0xffffffff
    h = ((h ^ (h >> 13)) * 1274126177) & 0xffffffff
    return h ^ (h >> 16)
def colour(v): return mix(FAINT, MIDDLE, smooth(.24, .36, v)) if v < .5 else mix(MIDDLE, BRIGHT, smooth(.58, .80, v))
def glyph(v, pick):
    if v < .30: return int(clamp((v - .04) / .065, 0, 3))
    return 4 + pick % 6 if v < .68 else 10 + pick % 5
def towards(p, a, d): return (p[0] + math.cos(a) * d, p[1] + math.sin(a) * d)

def koi(centre, length, heading, bend, phase):
    """The strokes of Scene::drawFish: fins, tail and body, each a list of (point, half width)."""
    body, angles, p = [], [], towards(centre, heading, length * .42)
    for i in range(SPINE):
        u = i / (SPINE - 1)
        back = heading + math.pi - bend * u * 1.5 + .45 * u * u * math.sin(phase * 2 - u * 4)
        w = .092 + .073 * math.sin(u / .36 * math.pi / 2) if u < .36 else .165 - .127 * ((u - .36) / .64) ** 1.15
        angles.append(back); body.append((p, length * w)); p = towards(p, back, length / (SPINE - 1))
    thin = []
    def fin(u, side, angle, size, spread, curl):
        i = round(u * (SPINE - 1)); a = angles[i] - side * angle
        q = towards(body[i][0], angles[i] - side * math.pi / 2, body[i][1] * .7); s = []
        for k in range(7):
            v = k / 6
            s.append((q, length * spread * (.45 + .55 * math.sin(min(1, v * 1.1) * math.pi * .88))))
            q = towards(q, a, length * size / 6); a += side * curl / 6
        thin.append(s)
    for side in (1, -1): fin(.27, side, 1.15, .36, .056, .75); fin(.62, side, .85, .19, .036, .4)
    for side in (1, -1, 0):
        a, q, s = angles[-1] + side * .62, body[SPINE - 2][0], []
        for j in range(9):
            v = j / 8
            s.append((q, length * (.03 + .03 * v if side == 0 else .022 + .052 * math.sin(min(1, v * 1.05) * math.pi * .92))))
            q = towards(q, a, length * (.22 if side == 0 else .5) / 8)
            a += .12 * math.sin(phase * 2 - 4.4 - v * 3.2) - side * .06 - bend * .06
        thin.append(s)
    return thin, body

def fitted(size, share):
    """The koi of the icon, curled up in the middle of a square and as large as `share` of it."""
    pose = (-math.pi / 2 - .30, -1.05, 2.1)
    def box(fish):
        dots = [(p, w) for s in fish[0] + [fish[1]] for p, w in s]
        return min(p[0] - w for p, w in dots), min(p[1] - w for p, w in dots), max(p[0] + w for p, w in dots), max(p[1] + w for p, w in dots)
    l, t, r, b = box(koi((0, 0), 100, *pose)); k = share * size / max(r - l, b - t)
    return koi((size / 2 - (l + r) / 2 * k, size / 2 - (t + b) / 2 * k), 100 * k, *pose)

def nearest(stroke, x, y):
    """How far inside a stroke a place is, and where along and across it."""
    best = (-1000.0, 0.0, 0.0)
    for i in range(len(stroke) - 1):
        (a, wa), (b, wb) = stroke[i], stroke[i + 1]
        dx, dy, px, py = b[0] - a[0], b[1] - a[1], x - a[0], y - a[1]
        t = clamp((px * dx + py * dy) / max(1e-4, dx * dx + dy * dy)); w = wa + (wb - wa) * t
        d = math.hypot(px - dx * t, py - dy * t)
        if w - d > best[0]: best = (w - d, (i + t) / (len(stroke) - 1), math.copysign(d, dx * py - dy * px) / max(1, w))
    return best

def body_light(u, v, seed):
    across = abs(v)
    marks = math.sin(u * 12 + seed * 4 + v * 1.2) + .8 * math.sin(v * 2.7 + seed * 7 + u * 6) + .4 * math.sin(u * 27 - v * 4 + seed)
    light = .50 + .34 * smooth(.15, 1.1, marks) - .06 * smooth(.3, 1.4, -marks)
    if across < .2 and .3 < u < .7: light = max(light, .86)
    if abs(u - .25 - .05 * (1 - v * v)) < .014 and across > .25: light = .24
    if .085 < u < .155 and .45 < across < .88: light = .10
    light -= .26 * smooth(.76, .94, u)
    if across > .84 and .05 < u < .9: light = min(light, .25)
    return light

def light_at(fish, seed, x, y, soft, noise=0.0):
    thin, body = fish
    value = 0.0
    for s in thin:
        room, along, side = nearest(s, x, y)
        if room > -soft / 2:
            value = max(value, (.56 - .32 * along * along + .09 * math.cos(side * 8)) * (.35 + .65 * clamp(room / soft + .5)) + .10 * noise)
    room, along, side = nearest(body, x, y)
    if room > -soft / 2:
        edge = clamp(room / soft + .5); v = max(.08, (body_light(along, side, seed) + .20 * noise) * (.3 + .7 * edge))
        value = v if edge > .45 else max(value, v)
    return value

def blur(cells, w, h, rx, ry):
    for _ in range(3):
        rows = []
        for y in range(h):
            for x in range(w):
                part = [cells[y * w + i] for i in range(max(0, x - rx), min(w, x + rx + 1))]
                rows.append(tuple(sum(c) / (2 * rx + 1) for c in zip(*part)))
        cells = [tuple(sum(c) / (2 * ry + 1) for c in zip(*[rows[j * w + x] for j in range(max(0, y - ry), min(h, y + ry + 1))])) for y in range(h) for x in range(w)]
    return cells

def tile(x, y, size, corner):
    """How far inside the rounded square a place is, in pixels."""
    qx, qy = abs(x - size / 2) - size / 2 + corner, abs(y - size / 2) - size / 2 + corner
    return corner - math.hypot(max(qx, 0), max(qy, 0)) - min(max(qx, qy), 0)

def write_png(path, size, pixels):
    raw = b''.join(b'\0' + bytes(max(0, min(255, round(c))) for p in pixels[y * size:(y + 1) * size] for c in p) for y in range(size))
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

def framed(col, x, y, size, corner, line):
    room = tile(x, y, size, corner)
    rim = clamp(1 - abs(room - line) / line)
    return mix(col, mix(FAINT, MIDDLE, y / size), .55 * rim) + (255 * clamp(room + .5),)

def lay(field, w, h, fx, fy):
    """A value between four cells."""
    x0, y0 = math.floor(fx), math.floor(fy); tx, ty = fx - x0, fy - y0
    g = lambda i, j: field[int(clamp(j, 0, h - 1)) * w + int(clamp(i, 0, w - 1))]
    return mix(mix(g(x0, y0), g(x0 + 1, y0), tx), mix(g(x0, y0 + 1), g(x0 + 1, y0 + 1), tx), ty)

def glow_of(lights, w, h, rx, ry):
    cells = []
    for v in lights:
        a = 0 if v < .22 else min(1, 1.25 * v * v); cells.append(tuple(c * a for c in colour(max(v, 0))) + (a,))
    return blur(cells, w, h, rx, ry)

def big(path, scale=2):
    size = 256; w, h = size // CW + 1, size // CH + 1; ox, oy = -1, -2       # characters are cut by the edge evenly
    fish = fitted(size, .84); seed = 3.0
    light = [light_at(fish, seed, ox + (x + .5) * CW, oy + (y + .5) * CH, 6, (scramble(x, y, 32) & 0xffff) / 65535 - .5) for y in range(h + 1) for x in range(w + 1)]
    w += 1; h += 1
    for i in range(len(light)):
        if light[i] == 0 and scramble(i % w, i // w, 5) % 26 == 0: light[i] = .11
    glow = glow_of(light, w, h, 2, 1)
    logical = []
    for y in range(size):
        for x in range(size):
            cx, cy = (x - ox) // CW, (y - oy) // CH; sx, sy = (x - ox) % CW, (y - oy) % CH
            *c, a = lay(glow, w, h, (x - ox + .5) / CW - .5, (y - oy + .5) / CH - .5)
            col = tuple(g * (1 - min(1, a * .85)) + k * .85 for g, k in zip(GROUND, c)); v = light[cy * w + cx]
            if v > .04 and sx < 5 and 1 <= sy <= 7 and GLYPHS[glyph(v, scramble(cx, cy, 3))][sy - 1] >> (4 - sx) & 1: col = mix(col, colour(v), clamp(.22 + v * 1.7))
            logical.append(col)
    out = [framed(logical[y // scale * size + x // scale], (x + .5) / scale, (y + .5) / scale, size, 46, 1.6) for y in range(size * scale) for x in range(size * scale)]
    write_png(path, size * scale, out)

def small(path, size=96):
    k = size / 256; fish = fitted(256, .88); seed = 3.0; n = 3
    light = [light_at(fish, seed, (x + .5) / k / n, (y + .5) / k / n, 7) for y in range(size * n) for x in range(size * n)]
    coarse = [light[(y * n + 1) * size * n + x * n + 1] for y in range(size) for x in range(size)]
    glow = glow_of(coarse, size, size, 4, 4); out = []
    for y in range(size):
        for x in range(size):
            *c, a = glow[y * size + x]; back = tuple(g * (1 - min(1, a * .8)) + q * .8 for g, q in zip(GROUND, c)); total = (0, 0, 0)
            for j in range(n):
                for i in range(n):
                    v = light[(y * n + j) * size * n + x * n + i]
                    total = tuple(t + q for t, q in zip(total, mix(back, colour(v), smooth(.04, .3, v))))
            out.append(framed(tuple(t / n / n for t in total), (x + .5) / k, (y + .5) / k, 256, 46, 3))
    write_png(path, size, out)

if __name__ == '__main__':
    folder = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'Resources', 'Icon')
    os.makedirs(folder, exist_ok=True)
    big(os.path.join(folder, 'Son.png')); small(os.path.join(folder, 'SonSmall.png'))
