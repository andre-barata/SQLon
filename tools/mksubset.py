#!/usr/bin/env python3
"""mksubset.py - trim an embedded face down to the glyphs the atlas bakes.

usage: python3 tools/mksubset.py OUT_DIR IN.ttf [IN.ttf ...] [(-r RANGES-SOURCE)]

The codepoint list is read out of the application (ng_ranges_common in
libs/engine/ng_text.h), so a subset can never be narrower than what is baked;
everything else in the file is bytes nobody asks for. JetBrainsMono ships 1,743
glyphs of which 360 have outlines for codepoints we bake; 274 KB -> about 43 KB.

What is deliberately kept:
  * glyf instructions and cvt /fpgm/prep (hinting = True, no cvt subsetting):
    stb_truetype runs its own TrueType hinting interpreter and the pixel output
    depends on those programs; test/test_atlas.c fails the build if they change.
  * the .notdef outline: codepoints in a bake range a face does not carry (box
    drawing in OpenSans, for instance) fall back to glyph 0, so the empty box
    keeps its outline.
  * the name records the SIL Open Font License asks for (copyright, trademark,
    designer, license text and URL); res/JetBrainsMono-OFL.txt and the third_party
    OFL notice travel with the source, and the font keeps its attribution too.
What goes: GSUB/GPOS/GDEF/kern (we place every glyph by its own advance, there
is no shaper here), post (glyph names, only read when a font has no cmap),
VDMX/hdmx/LTSH/PCLT/gasp/DSIG (scaler hints for GDI, not for stb), and the
original cmap, which is rebuilt around the surviving codepoints.

Two things about the bytes rather than the glyphs. head.modified is not
restamped (recalcTimestamp=False): a subset generated at 14:03 and one at 14:04
from the same source must be the same file, or regenerating resources changes a
tracked source file and the binary stops being reproducible. And the output does
depend on which fontTools is installed - table order and padding move between
versions - which is why the regression guard is the rasterized glyph digest in
test/test_atlas.c and not the bytes of ng_res_data.h.
"""
import os
import re
import sys

sys.path.insert(0, '/usr/lib/python3/dist-packages')     # Debian's python3-fonttools
try:
    from fontTools import subset
    from fontTools.ttLib import TTFont
except ImportError:
    sys.exit("mksubset.py needs python3-fonttools (apt install python3-fonttools)")


def bake_codepoints(src):
    """the codepoints ng_ranges_common in libs/engine/ng_text.h bakes"""
    text = open(src, encoding='utf-8').read()
    m = re.search(r'ng_ranges_common\[\]\s*=\s*\{(.*?)\};', text, re.S)
    if not m:
        sys.exit("could not find ng_ranges_common in %s" % src)
    cps, ranges = set(), []
    for start, count in re.findall(r'\{\s*(0x[0-9a-fA-F]+|\d+)\s*,\s*(\d+)\s*\}', m.group(1)):
        start, count = int(start, 0), int(count)
        ranges.append((start, start + count - 1))
        cps.update(range(start, start + count))
    return cps, ranges


def subset_font(out, src, cps):
    opts = subset.Options()
    opts.hinting = True               # keep fpgm/prep/cvt and the glyf instructions
    opts.notdef_outline = True        # glyph 0 is what unmapped codepoints draw
    opts.layout_features = []         # no shaping: drop every feature record
    opts.layout_closure = False
    opts.canonical_order = None
    opts.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'kern', 'post', 'VDMX', 'hdmx',
                         'LTSH', 'PCLT', 'gasp', 'DSIG', 'FFTM', 'meta', 'Feat',
                         'Silf', 'Gent', 'Sill', 'Just', 'morx', 'bsln', 'lcar']
    # attribution and licence text (OFL 1.1 asks that these travel with the font)
    opts.name_IDs = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 13, 14]

    f = subset.Subsetter(options=opts)
    # recalcTimestamp=False: fontTools would stamp head.modified with the wall
    # clock, making each regeneration of the tracked ng_res_data.h a diff and each
    # build unreproducible. The face's own modification date travels instead.
    font = TTFont(src, recalcTimestamp=False)
    before = len(open(src, 'rb').read())
    have = set(c for c in font.getBestCmap() if c in cps)
    f.populate(unicodes=sorted(cps))      # ints, not strings: the CLI parses its
    f.subset(font)                        # "U+0041" patterns before calling this
    font.save(out)
    after = len(open(out, 'rb').read())
    return before, after, len(have)


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    outdir, files = argv[1], argv[2:]
    ranges_src = 'libs/engine/ng_text.h'
    if '-r' in files:
        i = files.index('-r')
        ranges_src = files[i + 1]
        files = files[:i] + files[i + 2:]
    cps, ranges = bake_codepoints(ranges_src)
    os.makedirs(outdir, exist_ok=True)
    total_before = total_after = 0
    for src in files:
        out = os.path.join(outdir, os.path.basename(src))
        before, after, covered = subset_font(out, src, cps)
        total_before, total_after = total_before + before, total_after + after
        tables = TTFont(out).reader.tables.keys()
        print("  %s -> %s: %6d -> %6d bytes (%.0f%%), %d/%d baked codepoints have "
              "outlines, tables: %s" % (src, out, before, after, 100.0 * after / before,
                                        covered, len(cps), ' '.join(sorted(tables))))
    print("  faces: %d -> %d bytes (%.0f%%)" % (total_before, total_after,
                                                100.0 * total_after / total_before))


if __name__ == '__main__':
    main(sys.argv)
