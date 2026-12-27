"""The Switch controller of switch/textures/, in place of the Xbox one the game shows.

The controls menus have it as a picture of its own, replaced whole (<hash>.png). The loading screens have it painted in
their background: there a <hash>.over.png is drawn over it, transparent but for the controller, its light halo (which
covers what is left of the old one) and the orange marks of the button each screen is about. A <hash>.swap.over.png
takes its place when the settings map the buttons by position. No game art goes in.
The controller is a picture without logos that xsaja generated with Google Flow, its white background removed, 512 wide.

python -I tools/make_pads.py <controller picture> <game's aptanims folder> <out folder>
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pngio  # noqa: E402
from make_glyphs import alpha, big, box_of, pictures, refpack, texture_hash  # noqa: E402

# where things are in the controller picture
SPOTS = {'y': (335, 238), 'x': (370, 209), 'a': (404, 238), 'b': (370, 268), 'minus': (201, 205),
         'left stick': (134, 238), 'right stick': (311, 298)}
PAD = (100, 94, 298, 246)  # the Xbox controller's box in the loading screens
# movie -> the box, its turn in degrees, and what is marked
LOADING = {
    'f_LOADING_i_0001': (PAD, 0, 'x'), 'f_LOADING_i_0002': (PAD, 0, 'minus'), 'f_LOADING_i_0003': (PAD, 0, None),
    'f_LOADING_i_0004': (PAD, 0, 'b'), 'f_LOADING_i_0005': (PAD, 0, 'right stick'),
    'f_LOADING_i_0006': ((197, 134, 440, 330), 2, None), 'f_LOADING_i_0008': (PAD, 0, 'left stick'),
    'f_LOADING_i_0009': (PAD, 0, 'y'),
}
MENUS = {'f_OPTIONS_i_0500': ('20', '23'), 'f_INGAME_i_1500': ('19',), 'f_GAME_i_0100': ('19', '22', '25')}
ORANGE = (255, 178, 84)
SS = 3


class Pad:
    def __init__(self, path):
        self.w, self.h, self.px = pngio.read(path)
        self.box = box_of(self.w, self.h, [self.px[i * 4 + 3] for i in range(self.w * self.h)], 128)

    def draw(self, w, h, box, turn=0, mark=None, zoom=1, halo=(2, 12)):
        """a w x h picture with the controller over box, a halo solid to halo[0] pixels and gone at halo[1]"""
        x0, y0, x1, y1 = box
        kx, ky = (self.box[2] - self.box[0]) / (x1 - x0), (self.box[3] - self.box[1]) / (y1 - y0)
        cx, cy, sx, sy = (x0 + x1) / 2, (y0 + y1) / 2, (self.box[0] + self.box[2]) / 2, (self.box[1] + self.box[3]) / 2
        cos, sin = math.cos(math.radians(turn)), math.sin(math.radians(turn))
        W, H = w * zoom, h * zoom
        cover, colour = [0.0] * (W * H), [None] * (W * H)
        reach = 30 if turn else 2
        for y in range(max(0, int((y0 - reach) * zoom)), min(H, int((y1 + reach) * zoom))):
            for x in range(max(0, int((x0 - reach) * zoom)), min(W, int((x1 + reach) * zoom))):
                acc, n = [0.0] * 3, 0.0
                for j in range(SS):
                    for i in range(SS):
                        dx, dy = (x + (i + .5) / SS) / zoom - cx, (y + (j + .5) / SS) / zoom - cy
                        u, v = int(sx + (dx * cos + dy * sin) * kx), int(sy + (dy * cos - dx * sin) * ky)
                        if 0 <= u < self.w and 0 <= v < self.h:
                            o = (v * self.w + u) * 4
                            a = self.px[o + 3] / 255
                            n += a
                            for c in range(3):
                                acc[c] += self.px[o + c] * a
                if n:
                    cover[y * W + x] = n / (SS * SS)
                    colour[y * W + x] = [c / n for c in acc]
        # how far each pixel is from the controller, in two passes
        far = [0.0 if c > 0.5 else 1e9 for c in cover]
        near = reach + halo[1] + 2
        rows = range(max(0, int((y0 - near) * zoom)), min(H, int((y1 + near) * zoom)))
        cols = range(max(0, int((x0 - near) * zoom)), min(W, int((x1 + near) * zoom)))
        for order in (1, -1):
            for y in rows[::order]:
                for x in cols[::order]:
                    i = y * W + x
                    for ox, oy, d in ((-1, 0, 1), (0, -1, 1), (-1, -1, 1.414), (1, -1, 1.414)):
                        X, Y = x + ox * order, y + oy * order
                        if 0 <= X < W and 0 <= Y < H:
                            far[i] = min(far[i], far[Y * W + X] + d)
        out = bytearray(W * H * 4)
        for i in range(W * H):
            d = far[i] / zoom
            t = min(1, max(0, (halo[1] - d) / (halo[1] - halo[0])))
            glow = t * t * (3 - 2 * t)
            a = cover[i] + glow * (1 - cover[i])
            if a > 0.004:
                body = colour[i] or (0, 0, 0)
                rgb = [(body[c] * cover[i] + (238, 238, 232)[c] * glow * (1 - cover[i])) / a for c in range(3)]
                out[i * 4:i * 4 + 4] = bytes([*(int(c) for c in rgb), int(a * 255)])
        if mark:
            dx, dy = (SPOTS[mark][0] - sx) / kx, (SPOTS[mark][1] - sy) / ky
            self.mark(out, W, H, zoom, cx + dx * cos - dy * sin, cy + dy * cos + dx * sin, 'stick' in mark,
                      30 / kx if 'stick' in mark else 12 / kx if mark == 'minus' else 18 / kx)
        return out

    def shape(self, w, h, a, zoom, glow):
        """the controller's outline in the place of the game's: white with a halo, or black with a soft edge"""
        x0, y0, x1, y1 = box_of(w, h, a, 60)
        inset = 3 if glow else 2
        px = self.draw(w, h, (x0 + inset, y0 + inset, x1 - inset, y1 - inset), zoom=zoom, halo=(1, 5) if glow else (0, 5))
        most = max(a)
        for i in range(0, len(px), 4):
            px[i:i + 4] = bytes([255 if glow else 0] * 3 + [px[i + 3] * most // 255])
        return px

    @staticmethod
    def mark(out, W, H, zoom, mx, my, stick, r):
        """the game's mark: an orange ring, for a stick with eight arrow heads around it"""
        def inside(x, y):
            """2 in the orange, 1 in its dark outline"""
            d = math.hypot(x - mx, y - my)
            best = 2 if r <= d <= r + 2.6 else 1 if r - .9 <= d <= r + 3.5 else 0
            if stick and d > r + 3:
                a = round(math.atan2(y - my, x - mx) / (math.pi / 4)) * math.pi / 4
                along, across = (x - mx) * math.cos(a) + (y - my) * math.sin(a), abs((y - my) * math.cos(a) - (x - mx) * math.sin(a))
                t = along - (r + 6)
                if 0 <= t <= 6 and across <= (6 - t) * .75:
                    return 2
                if -1 <= t <= 7.4 and across <= (6 - t) * .75 + 1.4:
                    best = max(best, 1)
            return best
        reach = r + 16
        for y in range(max(0, int((my - reach) * zoom)), min(H, int((my + reach) * zoom))):
            for x in range(max(0, int((mx - reach) * zoom)), min(W, int((mx + reach) * zoom))):
                hits = [inside((x + (i + .5) / 4) / zoom, (y + (j + .5) / 4) / zoom) for j in range(4) for i in range(4)]
                n = sum(v > 0 for v in hits)
                if not n:
                    continue
                on = sum(v == 2 for v in hits)
                o, a = (y * W + x) * 4, n / 16
                for c in range(3):
                    new = (ORANGE[c] * on + (60, 34, 12)[c] * (n - on)) / n
                    out[o + c] = int(new * a + out[o + c] * (1 - a))
                out[o + 3] = max(out[o + 3], int(255 * a))


def main():
    pad, (game, out) = Pad(sys.argv[1]), sys.argv[2:4]
    done = set()
    for archive in ('fe.viv', 'ig.viv'):
        with open(os.path.join(game, archive), 'rb') as f:
            movies = dict(big(f.read()))
        for movie in (*LOADING, *MENUS):
            for name, d in big(refpack(movies[movie + '.big'])) if movie + '.big' in movies else ():
                if not name.endswith('.xsh'):
                    continue
                for number, w, h, px, pal in pictures(refpack(d)):
                    back = movie in LOADING and (w, h) == (1024, 512)
                    if not back and number not in MENUS.get(movie, ()):
                        continue
                    key = texture_hash(px, pal, w, h)
                    if key in done:
                        continue
                    done.add(key)
                    if back:
                        box, turn, mark = LOADING[movie]
                        file = f'{key:016x}.over.png'
                        halo = (8, 15) if turn else (4.5, 13)
                        pngio.write(os.path.join(out, file), w, h, pad.draw(w, h, box, turn, mark, halo=halo))
                        place = {'x': 'y', 'b': 'a', 'y': 'x'}.get(mark)
                        if place:
                            pngio.write(os.path.join(out, f'{key:016x}.swap.over.png'), w, h,
                                        pad.draw(w, h, box, turn, place, halo=halo))
                    else:
                        a = alpha(w, h, px, pal)  # what is right of the controller is a rest of its shadow
                        if movie == 'f_GAME_i_0100' and number != '19':
                            file = f'{key:016x}.png'
                            zoom = 2 if w == 128 else 1
                            pngio.write(os.path.join(out, file), w * zoom, h * zoom, pad.shape(w, h, a, zoom, number == '22'))
                            print(file, archive, movie, number, flush=True)
                            continue
                        if number == '19' and movie == 'f_GAME_i_0100':  # its glow is another picture; the rest, a mirror
                            file = f'{key:016x}.png'
                            pngio.write(os.path.join(out, file), w * 2, h * 2,
                                        pad.draw(w, h, (2, 1, 73, 55), zoom=2, halo=(0, 1)))
                            print(file, archive, movie, number, flush=True)
                            continue
                        x0, y0, x1, y1 = box_of(w, h, [v if i % w < 134 else 0 for i, v in enumerate(a)], 230)
                        file = f'{key:016x}.png'
                        pngio.write(os.path.join(out, file), w * 2, h * 2,
                                    pad.draw(w, h, (x0 + 3, y0 + 4, x1 - 3, y1 - 3), zoom=2, halo=(1, 6)))
                    print(file, archive, movie, number, flush=True)


if __name__ == '__main__':
    main()
