#!/usr/bin/env python3
"""Generate res/sqlon.ico - the Windows application icon.

The picture is the approved "two-tone lid" tile - the cyl_two_tone design of
the icon sheet, which tools/mkicons.py holds as parametric contours in the
tile's own 256-space (tile_shapes) - rasterized here in full colour at each
icon size and supersampled by mkicons' sampler, with the design's ink box
(not the tile's margins) mapped to the canvas: long side to n-2 px, centred
(see mkicons._tile_ink_box), so the glyph fills the icon the way a Windows
icon does at every rung of the ladder. One design, one source: every ladder
entry is that tile picture with more (or fewer) pixels, and the titlebar's
res/logo24.png / logo48.png cells are the same composite (premultiplied) at
the sizes the strip draws.

Colour: the atlas stores coverage - one channel of ink, no colour - and the
renderer tints the body with the theme's accent and the lid lighter, letting
the band arc and the prompt chevron show the backdrop through as holes. A
static resource cannot follow the theme and cannot rely on what is behind
it, so the .ico wears the picture in the tile's own full colours: accent
body, lighter lid, dark band, white chevron. That is the one deliberate
divergence: the entries match the tile's design and placement, not the
atlas cells' holes.

The composite itself lives in mkicons.py (tile_shapes / logo_composite): the
same numbers the titlebar's cells read, one source for the mark.

Entries up to 48px are written as uncompressed 32bpp BMPs (the only form every
Windows version reads); 64 and above are PNG, which every Vista+ shell reads
and which keeps the 256px entry small. No image libraries are used: the point
is that a clean checkout can rebuild its own icon with nothing installed.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkicons                     # the sprite atlas's geometry: one source

SIZES = [16, 24, 32, 48, 64, 128, 256]
BMP_MAX = 48                      # sizes at or below this get a BMP entry

# the mark's four layers, in paint order, in the colours it wears: the body in
# the app's accent blue (th_accent), the lid lighter (th_logo_lid), the band
# arc dark and the prompt chevron white - the reference tile's own palette.
# Defined once, in mkicons.py, which the titlebar's cell reads as well.
BODY = mkicons.LOGO_BODY
LID = mkicons.LOGO_LID
BAND = mkicons.LOGO_BAND
CHEV = mkicons.LOGO_CHEV

# the composite is mkicons' now - the tile's geometry, its sampler, its
# numbers - so the .ico and the titlebar cells are one picture.
composite = mkicons.logo_composite


# the PNG writer is mkicons' now - the same bytes for the same picture
png_bytes = mkicons.png_bytes


def bmp_bytes(n, rgba):
    """A 32bpp BGRA DIB with the classic doubled height and an empty AND mask."""
    hdr = struct.pack("<IiiHHIIiiII", 40, n, n * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    px = b""
    for row in reversed(rgba):                    # DIBs are bottom-up
        for (r, g, b, a) in row:
            px += struct.pack("4B", b, g, r, a)
    maskRow = (n + 31) // 32 * 4
    mask = b"\x00" * (maskRow * n)                # all transparent-or-opaque comes from alpha
    return hdr + px + mask


def main(path):
    images = []
    for n in SIZES:
        rgba = composite(n)
        images.append((n, bmp_bytes(n, rgba) if n <= BMP_MAX else png_bytes(n, rgba)))

    dirsz = 6 + 16 * len(images)
    out, off = b"", dirsz
    ent = b""
    for (n, data) in images:
        w = 0 if n >= 256 else n
        h = 0 if n >= 256 else n
        ent += struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(data), off)
        off += len(data)
    out = struct.pack("<HHH", 0, 1, len(images)) + ent + b"".join(d for (_, d) in images)
    with open(path, "wb") as f:
        f.write(out)
    print("wrote %s: %d images, %s, %d bytes"
          % (path, len(images), ", ".join(str(n) for n in SIZES), len(out)))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "res/sqlon.ico")
