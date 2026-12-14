#!/usr/bin/env python3
import io, math, struct, sys
from PIL import Image

OR, BK, BG, LN = (255, 130, 0, 255), (0, 0, 0, 255), (23, 11, 3, 255), (45, 22, 6, 255)
N = 44


class Art:
    def __init__(self):
        self.g = [[0] * N for _ in range(N)]

    def put(self, x, y, v=1):
        if 0 <= x < N and 0 <= y < N:
            self.g[y][x] = v

    def fill(self, x, y, w, h, v=1):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.put(xx, yy, v)

    def frame(self, x, y, w, h, t, v=1):
        self.fill(x, y, w, t, v); self.fill(x, y + h - t, w, t, v)
        self.fill(x, y, t, h, v); self.fill(x + w - t, y, t, h, v)

    def disc(self, cx, cy, r0, r1, v=1, a0=None, a1=None):
        for y in range(N):
            for x in range(N):
                dx, dy = x + 0.5 - cx, y + 0.5 - cy
                d = math.hypot(dx, dy)
                if not (r0 <= d < r1):
                    continue
                if a0 is not None:
                    a = math.degrees(math.atan2(dy, dx)) % 360
                    if not (a0 <= a < a1):
                        continue
                self.put(x, y, v)

    def poly(self, pts, v=1):
        for y in range(N):
            for x in range(N):
                px, py = x + 0.5, y + 0.5
                inside = False
                for i in range(len(pts)):
                    (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % len(pts)]
                    if (y0 > py) != (y1 > py) and px < x0 + (py - y0) * (x1 - x0) / (y1 - y0):
                        inside = not inside
                if inside:
                    self.put(x, y, v)


def arrow_bent(a, x, y0, y1, x1):
    a.fill(x, y0, 3, y1 - y0 + 3)
    a.fill(x, y1, x1 - x - 3, 3)
    a.poly([(x1 - 4, y1 - 4), (x1 + 2, y1 + 1.5), (x1 - 4, y1 + 7)])


def monitor(a, x, y, w, h):
    a.frame(x, y, w, h, 3)
    a.fill(x + w // 2 - 2, y + h, 4, 3)
    a.fill(x + w // 2 - 6, y + h + 3, 12, 2)


def k_send(a):
    monitor(a, 3, 3, 20, 14)
    a.fill(7, 7, 8, 2); a.fill(7, 11, 5, 2)
    arrow_bent(a, 11, 21, 28, 20)
    monitor(a, 22, 20, 19, 14)
    a.fill(26, 24, 8, 2); a.fill(26, 28, 5, 2)


def k_drop(a):
    a.frame(12, 2, 20, 40, 3)
    a.fill(18, 6, 8, 2)
    a.fill(19, 35, 6, 3)
    a.fill(20, 11, 4, 12)
    a.poly([(14, 21), (30, 21), (22, 30)])


def k_shot(a):
    a.fill(10, 7, 11, 6)
    a.frame(3, 11, 38, 27, 3)
    a.fill(32, 16, 5, 3)
    a.disc(22, 25, 6.5, 10.5)
    a.disc(22, 25, 0, 3.2)


def zipper(a, x, y0, y1):
    for i, y in enumerate(range(y0, y1, 2)):
        a.fill(x + (0 if i % 2 == 0 else 3), y, 3, 2)


def k_pack(a):
    a.frame(7, 4, 30, 37, 3)
    zipper(a, 19, 7, 22)
    a.frame(17, 22, 10, 10, 3)


def k_packfile(a):
    a.poly([(6, 2), (26, 2), (38, 14), (38, 42), (6, 42)])
    a.poly([(9, 5), (24, 5), (35, 16), (35, 39), (9, 39)], 0)
    a.fill(24, 2, 3, 14); a.fill(24, 13, 14, 3)
    zipper(a, 15, 5, 22)
    a.frame(13, 22, 10, 9, 3)


def k_launch(a):
    a.frame(3, 5, 38, 34, 3)
    a.fill(3, 5, 38, 8)
    for x in (7, 12, 17):
        a.fill(x, 8, 3, 2, 0)
    a.poly([(15, 17), (15, 35), (31, 26)])


def k_run(a):
    a.poly([(10, 5), (10, 39), (37, 22)])


def k_disk(a):
    a.disc(22, 22, 17, 20.5)
    a.disc(22, 22, 0, 14, 1, 270, 360)
    a.disc(22, 22, 0, 14, 1, 0, 100)


KINDS = {'send': k_send, 'drop': k_drop, 'shot': k_shot, 'pack': k_pack, 'packfile': k_packfile,
         'launch': k_launch, 'run': k_run, 'disk': k_disk}


def master(kind):
    a = Art(); KINDS[kind](a)
    im = Image.new('RGBA', (256, 256), BG)
    px = im.load()
    for y in range(256):
        for x in range(256):
            if x % 16 in (0, 15) or y % 16 in (0, 15):
                px[x, y] = LN
    for y in range(28, 228):
        for x in range(28, 228):
            px[x, y] = OR
    for y in range(36, 220):
        for x in range(36, 220):
            if not (40 <= x < 216 and 40 <= y < 216):
                px[x, y] = BK
    for gy in range(N):
        for gx in range(N):
            if a.g[gy][gx]:
                for y in range(40 + gy * 4, 44 + gy * 4):
                    for x in range(40 + gx * 4, 44 + gx * 4):
                        px[x, y] = BK
    return im


def sizes(kind):
    m = master(kind)
    return {s: (m if s == 256 else m.resize((s, s), Image.LANCZOS if s < 48 else Image.BOX)) for s in (16, 24, 32, 48, 64, 128, 256)}


def write_ico(kind, out):
    imgs = sizes(kind)
    blobs = []
    for s, im in imgs.items():
        b = io.BytesIO(); im.save(b, 'PNG'); blobs.append((s, b.getvalue()))
    hdr = struct.pack('<HHH', 0, 1, len(blobs))
    off = 6 + 16 * len(blobs)
    ents, data = b'', b''
    for s, d in blobs:
        ents += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), off + len(data))
        data += d
    open(out, 'wb').write(hdr + ents + data)


if __name__ == '__main__':
    kind, out = sys.argv[1], sys.argv[2]
    if out.endswith('.png'):
        size = int(sys.argv[3]) if len(sys.argv) > 3 else 256
        sizes(kind)[size].save(out) if size in (16, 24, 32, 48, 64, 128, 256) else master(kind).resize((size, size), Image.LANCZOS).save(out)
    else:
        write_ico(kind, out)
