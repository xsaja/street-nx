"""The Switch button glyphs of switch/textures/, from Kenney's Input Prompts (CC0, www.kenney.nl).

The controller is read by position in a match, so the glyphs about playing (PLAY) become the Switch button that lies where
the Xbox one did: A becomes B, B A, X Y and Y X. Those of the menus become the button of their letter, and a second one,
<hash>.swap.png, takes its place when the settings map the menus by position too. The square glyphs of the triggers carry the
first letter of left or right in each of the game's languages; they become L and R, and the arrows of START and BACK + and -. Each one is drawn at the place and
size of the game's own, measured in the game's files, at twice its resolution: the output is this script's own drawing
of Kenney's letters and holds no game art. The file's name is the hash the port knows the game's texture by. The match's
HUD has its own in one picture of 512x512: there <hash>.over.png, transparent but for the glyphs, is drawn over it. Standard
library only; after the one of mvp-nx.

python -I tools/make_glyphs.py <kenney nintendo-switch/Double folder> <game's data folder> <out folder>
"""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pngio  # noqa: E402

FACE = {'A': 'b', 'B': 'a', 'X': 'y', 'Y': 'x'}
OTHER = {'L': 'l', 'R': 'r', 'START': 'plus', 'BACK': 'minus'}
# movie, then the picture's number in it -> the Xbox button it shows
PICTURES = {
    'xbox_A': {'1': 'A'}, 'xbox_B': {'1': 'B'}, 'xbox_X': {'1': 'X'}, 'xbox_Y': {'1': 'Y'},
    'xbox_L1': dict.fromkeys(('1', '4', '6', '8', '10'), 'L'), 'xbox_R1': dict.fromkeys(('1', '4', '6'), 'R'),
    'CommonComponents': {'13': 'A'}, 'f_ST_i_0300': {'51': 'A'},
    'f_OPTIONS_i_0500': {'43': 'BACK', '44': 'START', '8': 'A', '45': 'X', '46': 'Y', '47': 'B', '48': 'A', '50': 'L', '52': 'L', '54': 'L',
                         '56': 'L', '58': 'L', '61': 'R', '63': 'R', '65': 'R'},
    'f_INGAME_i_1500': {'45': 'BACK', '46': 'START', '6': 'A', '47': 'X', '48': 'Y', '49': 'B', '50': 'A', '59': 'L', '61': 'L', '63': 'L',
                        '65': 'L', '67': 'L', '52': 'R', '54': 'R', '56': 'R'},
    'f_LOADING_i_0001': {'9': 'X'}, 'f_LOADING_i_0002': {'9': 'BACK'}, 'f_LOADING_i_0004': {'9': 'B'},
    'f_LOADING_i_0009': {'9': 'Y'},
    'f_LOADING_i_0003': dict.fromkeys(('9', '11', '13', '15', '17'), 'L'),
}
# of those, the ones that name what a button does in a match
PLAY = {'f_OPTIONS_i_0500': ('45', '46', '47', '48'), 'f_INGAME_i_1500': ('47', '48', '49', '50'), 'f_LOADING_i_0001': ('9',),
        'f_LOADING_i_0004': ('9',), 'f_LOADING_i_0009': ('9',)}
# in the HUD's picture: the button and its box. The squares are the left trigger in each language (L, I, G, S, V)
HUD = (('X', (428.8, 147.8, 445.2, 163.2)), ('B', (452.6, 124, 471, 142.6)), ('L', (469, 171, 485, 186)), ('L', (469, 150, 485, 165)),
       ('L', (423, 170, 439, 185)), ('L', (477, 82, 493, 97)), ('L', (477, 103, 493, 118)))
ZOOM = 2     # output pixels per texel
SS = 4       # supersampling
LETTER = 1.4  # Kenney's letters are small inside their button: drawn this much larger, like the game's
MASK = (1 << 64) - 1


# ---- the game's files: BIG archives (RefPack inside) of APT movies, their pictures in SHPX containers

def refpack(s):
    if len(s) < 6 or s[1] != 0xFB:
        return s
    i, out = 5, bytearray()
    while True:
        c = s[i]
        if c < 0x80:
            n, copy, back = c & 3, ((c & 0x1C) >> 2) + 3, ((c & 0x60) << 3) + s[i + 1] + 1
            i += 2
        elif c < 0xC0:
            n, copy, back = s[i + 1] >> 6, (c & 0x3F) + 4, ((s[i + 1] & 0x3F) << 8) + s[i + 2] + 1
            i += 3
        elif c < 0xE0:
            n, copy, back = c & 3, ((c & 0x0C) << 6) + s[i + 3] + 5, ((c & 0x10) << 12) + (s[i + 1] << 8) + s[i + 2] + 1
            i += 4
        else:
            n, copy, back = ((c & 0x1F) + 1) * 4 if c < 0xFC else c & 3, 0, 0
            i += 1
        out += s[i:i + n]
        i += n
        for _ in range(copy):
            out.append(out[-back])
        if c >= 0xFC:
            return bytes(out)


def big(d):
    o = 16
    for _ in range(struct.unpack('>I', d[8:12])[0]):
        at, size = struct.unpack('>II', d[o:o + 8])
        end = d.index(b'\0', o + 8)
        yield d[o + 8:end].decode('latin1'), d[at:at + size]
        o = end + 1


def c0fb(d):
    """the other kind of archive: 3 byte offsets and sizes"""
    o = 6
    for _ in range(int.from_bytes(d[4:6], 'big')):
        at, size = int.from_bytes(d[o:o + 3], 'big'), int.from_bytes(d[o + 3:o + 6], 'big')
        end = d.index(b'\0', o + 6)
        yield d[o + 6:end].decode('latin1'), d[at:at + size]
        o = end + 1


def pictures(b):
    """number, width, height, swizzled P8 pixels, BGRA palette"""
    for i in range(struct.unpack('<I', b[8:12])[0]):
        o = struct.unpack('<I', b[20 + i * 8:24 + i * 8])[0]
        w, h = struct.unpack('<HH', b[o + 4:o + 8])
        pal = o + int.from_bytes(b[o + 1:o + 4], 'little') + 16
        if b[o] == 123:
            yield b[16 + i * 8:20 + i * 8].decode('latin1').strip(), w, h, b[o + 16:o + 16 + w * h], b[pal:pal + 1024]


def swizzle(x, y, w, h):
    r, at, bit = 0, 0, 1
    while bit < max(w, h):
        for v, size in ((x, w), (y, h)):
            if bit < size:
                r |= bool(v & bit) << at
                at += 1
        bit <<= 1
    return r


def alpha(w, h, px, pal):
    return [pal[px[swizzle(x, y, w, h)] * 4 + 3] for y in range(h) for x in range(w)]


def mix(a, b):
    r = a * b
    return (r ^ (r >> 64)) & MASK


def texture_hash(px, pal, w, h, fmt=0x0B):
    """what the port names the texture by: PackHash in switch/gfx_common.h (of one level; P8 unless told otherwise)"""
    v = (fmt << 48) ^ (w << 24) ^ h ^ 0x9E3779B97F4A7C15 ^ len(px)
    for (q,) in struct.iter_unpack('<Q', px):
        v = ((v ^ q) * 0xFF51AFD7ED558CCD) & MASK
        v ^= v >> 32
    v ^= v >> 29
    v = (v * 0xC4CEB9FE1A85EC53) & MASK
    v ^= v >> 32
    if not pal:
        return v
    p = 1469598103934665603 ^ 0x9E3779B97F4A7C15
    for x, y in struct.iter_unpack('<QQ', pal):
        p = mix(x ^ 0xE7037ED1A0B428DB, y ^ p)
    return v ^ mix(p ^ 0x9E3779B97F4A7C15, len(pal) ^ 0xE7037ED1A0B428DB)


# ---- drawing

def box_of(w, h, a, floor):
    xs = [i % w for i in range(w * h) if a[i] >= floor]
    ys = [i // w for i in range(w * h) if a[i] >= floor]
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1


class Letter:
    """a Kenney button: its letter is the hole in the filled shape"""
    def __init__(self, folder, name):
        self.w, self.h, px = pngio.read(os.path.join(folder, f'switch_button_{name}.png'))
        self.a = [px[i * 4 + 3] for i in range(self.w * self.h)]
        self.box = box_of(self.w, self.h, self.a, 16)
        outside = bytearray(self.w * self.h)
        stack = [i for i in range(self.w * self.h) if i % self.w in (0, self.w - 1) or i // self.w in (0, self.h - 1)]
        while stack:
            i = stack.pop()
            if outside[i] or self.a[i] >= 128:
                continue
            outside[i] = 1
            x, y = i % self.w, i // self.w
            stack += [j for j, ok in ((i - 1, x), (i + 1, x + 1 < self.w), (i - self.w, y), (i + self.w, y + 1 < self.h)) if ok]
        self.hole = [not outside[i] and self.a[i] < 128 for i in range(self.w * self.h)]
        hx = [i % self.w for i in range(self.w * self.h) if self.hole[i]]
        hy = [i // self.w for i in range(self.w * self.h) if self.hole[i]]
        self.centre = (min(hx) + max(hx) + 1) / 2, (min(hy) + max(hy) + 1) / 2

    def at(self, dx, dy):
        """is the letter there: dx, dy from the middle, the button being 1 wide"""
        size = (self.box[2] - self.box[0]) / LETTER
        x, y = int(self.centre[0] + dx * size), int(self.centre[1] + dy * size)
        return 0 <= x < self.w and 0 <= y < self.h and self.hole[y * self.w + x]


def draw(w, h, paint, zoom=ZOOM, out=None, box=None):
    """a new picture, or only box of the one given"""
    out = bytearray(w * zoom * h * zoom * 4) if out is None else out
    x0, y0, x1, y1 = [int(v * zoom) for v in box] if box else (0, 0, 0, 0)
    for y in range(y0, y1 + 1 if box else h * zoom):
        for x in range(x0, x1 + 1 if box else w * zoom):
            acc = [0, 0, 0]
            n = 0
            for j in range(SS):
                for i in range(SS):
                    c = paint((x + (i + .5) / SS) / zoom, (y + (j + .5) / SS) / zoom)
                    if c:
                        acc = [p + q for p, q in zip(acc, c)]
                        n += 1
            if n:
                o = (y * w * zoom + x) * 4
                out[o:o + 4] = bytes([*(int(c / n) for c in acc), 255 * n // (SS * SS)])
    return out


def shade(t):
    g = int(78 - 40 * t)  # lighter at the top
    return g, g, g + 4


def orange(t):
    return int(250 - 25 * t), int(185 - 45 * t), int(85 - 40 * t)


def disc(letter, box, gold):
    cx, cy = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
    r = min(box[2] - box[0], box[3] - box[1]) / 2

    def paint(x, y):
        d = math.hypot(x - cx, y - cy)
        if d > r:
            return None
        if gold and r - d < r * 0.16:
            return orange((y - cy + r) / (2 * r))
        if r - d < (r * 0.24 if gold else 0.8):
            return 18, 18, 18
        return (245, 245, 245) if letter.at((x - cx) / (2 * r) * (1.2 if gold else 1), (y - cy) / (2 * r) * (1.2 if gold else 1)) else shade((y - cy + r) / (2 * r))
    return paint


def square(letter, box, gold):
    x0, y0, x1, y1 = box
    side = min(x1 - x0, y1 - y0)
    frame = side * 0.09 if gold else 0.8

    def paint(x, y):
        edge = min(x - x0, x1 - x, y - y0, y1 - y)
        if edge < 0:
            return None
        if edge < frame:
            t = (y - y0) / (y1 - y0)
            return orange(t) if gold else (14, 14, 14)
        dx, dy = (x - (x0 + x1) / 2) / side, (y - (y0 + y1) / 2) / side
        if gold:
            dx, dy = dx * 1.1, dy * 1.1
        return (245, 245, 245) if letter.at(dx, dy) else (16, 16, 18) if gold else shade((y - y0) / (y1 - y0))
    return paint


def main():
    kenney, game, out = sys.argv[1:4]
    os.makedirs(out, exist_ok=True)
    letters = {k: Letter(kenney, v) for k, v in {**{k: k.lower() for k in FACE}, **OTHER}.items()}
    done = {}
    with open(os.path.join(game, 'frontend', 'ingame.big'), 'rb') as f:
        w, h, px, pal = next(pictures(refpack(dict(c0fb(f.read()))['hudart.xsh'])))[1:]
    column, row = [swizzle(x, 0, w, h) for x in range(w)], [swizzle(0, y, w, h) for y in range(h)]
    memory = bytearray(w * h * 4)  # the file has it in rows with a palette, the game makes it swizzled A8R8G8B8
    for i, v in enumerate(px[:w * h]):
        o = (column[i % w] | row[i // w]) * 4
        memory[o:o + 4] = pal[v * 4:v * 4 + 4]
    # known by its upper half, the first of its memory: the game puts the teams' flags in the lower one
    key = texture_hash(bytes(memory[:w * h * 2]), b'', w, h // 2, 0x06)
    for kind in ('', '.swap'):
        out_px = bytearray(w * h * 4)
        for button, box in HUD:
            letter = letters[FACE[button].upper()] if kind and button in FACE else letters[button]
            draw(w, h, (disc if button in FACE else square)(letter, box, False), 1, out_px, box)
        pngio.write(os.path.join(out, f'{key:016x}{kind}.over.png'), w, h, out_px)
    print(f'{key:016x}.over.png', 'ingame.big hudart', f'{w}x{h}')
    for archive in ('fe.viv', 'ig.viv'):
        with open(os.path.join(game, 'aptanims', archive), 'rb') as f:
            movies = dict(big(f.read()))
        for movie, wanted in PICTURES.items():
            if movie + '.big' not in movies:
                continue
            for name, d in big(refpack(movies[movie + '.big'])):
                if not name.endswith('.xsh'):
                    continue
                for number, w, h, px, pal in pictures(refpack(d)):
                    button = wanted.get(number)
                    if not button:
                        continue
                    key = texture_hash(px, pal, w, h)
                    if key in done:
                        continue
                    box = box_of(w, h, alpha(w, h, px, pal), 200)
                    gold = h == 64  # the loading screens' large ones
                    kind = square if button in ('L', 'R') else disc
                    file = f'{key:016x}.png'
                    play = number in PLAY.get(movie, ())
                    shown = letters[FACE[button].upper() if play else button]
                    pngio.write(os.path.join(out, file), w * ZOOM, h * ZOOM, draw(w, h, kind(shown, box, gold)))
                    if button in FACE and not play:
                        pngio.write(os.path.join(out, f'{key:016x}.swap.png'), w * ZOOM, h * ZOOM,
                                    draw(w, h, kind(letters[FACE[button].upper()], box, gold)))
                    done[key] = file
                    print(file, archive, movie, number, button, f'{w}x{h}', box)


if __name__ == '__main__':
    main()
