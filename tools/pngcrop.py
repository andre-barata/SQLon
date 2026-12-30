#!/usr/bin/env python3
"""pngcrop.py - cut a rectangle out of a screenshot and scale it, with no image library.

The screenshot session's regression check is a hash of the whole window, which
tells you that something changed and nothing else. Answering "what" means looking
at a patch of it at a magnification where 16 px icons and 13 px text are legible.
A hash comparison points at a shot; this points at the pixels.

    python3 tools/pngcrop.py build/linux-x64/shots/60-modal-unsaved.png x0 y0 x1 y1 [scale] [out.png]

Reads the PNGs the harness writes (RGBA or RGB, 8 bit, any filter) and writes the
same kind. Nearest-neighbour scaling on purpose: interpolation would put the
blurring in the tool rather than in the thing under review.
"""
import struct
import sys
import zlib


def load(path):
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("%s: not a PNG" % path)
    i, idat, w, h, ct = 8, b"", 0, 0, 0
    while i < len(d):
        ln = struct.unpack_from(">I", d, i)[0]
        typ, dat = d[i + 4:i + 8], d[i + 8:i + 8 + ln]
        if typ == b"IHDR":
            w, h, bd, ct = struct.unpack(">IIBB", dat[:10])
            if bd != 8:
                raise SystemExit("%s: %d-bit samples unsupported" % (path, bd))
        elif typ == b"IDAT":
            idat += dat
        elif typ == b"IEND":
            break
        i += 12 + ln
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}.get(ct)
    if not bpp:
        raise SystemExit("%s: colour type %d unsupported" % (path, ct))
    raw = zlib.decompress(idat)
    rows, prev, p = [], bytearray(w * bpp), 0
    for _ in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p + w * bpp]); p += w * bpp
        for x in range(w * bpp):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, bpp, rows


def save(path, w, h, bpp, rows):
    raw = b"".join(b"\0" + r for r in rows)

    def chunk(t, dd):
        return struct.pack(">I", len(dd)) + t + dd + struct.pack(">I", zlib.crc32(t + dd) & 0xFFFFFFFF)

    ct = {1: 0, 3: 2, 4: 6}[bpp]
    out = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ct, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    open(path, "wb").write(out)


def main(argv):
    if len(argv) < 6:
        raise SystemExit(__doc__.strip().splitlines()[-2])
    src, x0, y0, x1, y1 = argv[1], int(argv[2]), int(argv[3]), int(argv[4]), int(argv[5])
    scale = int(argv[6]) if len(argv) > 6 else 1
    w, h, bpp, rows = load(src)
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:
        raise SystemExit("empty crop: image is %dx%d" % (w, h))
    out = []
    for y in range(y0, y1):
        strip = rows[y][x0 * bpp:x1 * bpp]
        if scale > 1:
            grown = bytearray()
            for x in range(0, len(strip), bpp):
                grown += strip[x:x + bpp] * scale
            strip = bytes(grown)
            for _ in range(scale):
                out.append(strip)
        else:
            out.append(strip)
    ow, oh = (x1 - x0) * scale, (y1 - y0) * scale
    dest = argv[7] if len(argv) > 7 else "crop.png"
    save(dest, ow, oh, bpp, out)
    print("%s: %dx%d from %s (%dx%d)" % (dest, ow, oh, src, w, h))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
