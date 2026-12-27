"""PNG read/write for the texture-pack tools, standard library only. read() returns (w, h, RGBA bytearray) for 8 bit
greyscale, RGB, palette (with tRNS) and their alpha forms, not interlaced; write() writes 8 bit RGBA."""
import struct
import zlib


def read(path):
    d = open(path, 'rb').read()
    pos, idat, pal, trns = 8, b'', None, None
    while pos < len(d):
        n, kind = struct.unpack('>I4s', d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, color, _, _, lace = struct.unpack('>IIBBBBB', body)
            if depth != 8 or lace:
                raise SystemExit(f'{path}: only 8 bit, not interlaced')
        elif kind == b'PLTE':
            pal = body
        elif kind == b'tRNS':
            trns = body
        elif kind == b'IDAT':
            idat += body
        pos += 12 + n
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        for x in range(w):
            s, o = x * bpp, (y * w + x) * 4
            if color == 6: out[o:o + 4] = line[s:s + 4]
            elif color == 2: out[o:o + 4] = bytes(line[s:s + 3]) + b'\xff'
            elif color == 0: out[o:o + 4] = bytes([line[s]] * 3) + b'\xff'
            elif color == 4: out[o:o + 4] = bytes([line[s]] * 3 + [line[s + 1]])
            else:
                k = line[s]
                out[o:o + 3] = pal[k * 3:k * 3 + 3]
                out[o + 3] = trns[k] if trns and k < len(trns) else 255
    return w, h, out


def write(path, w, h, px):
    rows = b''.join(b'\0' + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))
