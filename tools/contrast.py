#!/usr/bin/env python3
"""Measure the contrast the rendered application actually has.

A theme is numbers in libs/engine/ng_config.h; what the user sees is adjacent
surfaces. Reads a screenshot, takes the most common colour in each named
rectangle (so text and rules do not contaminate the reading), and reports the
WCAG ratio of every pair that shares an edge.

  python3 tools/contrast.py build/linux-x64/shots/03-results.png [regions.json]

The rectangles come from tools/regions.py, which derives them from the geometry
the app reported for that very shot; a hand-written rectangle is a claim about
where a surface is, a derived one a measurement. If the JSON is missing:

  python3 tools/regions.py build/linux-x64/shots/03-results.png build/linux-x64/regions.json

A boundary is drawn one of two ways - surfaces differ in colour, or a rule of a
third colour sits between them - and both are measured, because this theme spends
most of its edges on the second kind. A 1.00 ratio with no rule in the gap is two
identical surfaces: the eye is left to infer structure that is not there.
Colour steps below ~1.15 are invisible; hairlines below ~1.5 are soft; text wants
4.5.

What it cannot tell you, stated rather than papered over:

* Text contrast is read from rendered pixels, so the ink is a stroke core. Sub-pixel
  (RGB ordered) antialiasing at 11-13 px often leaves no neutral core at all; those
  regions report that the pixels do not contain the text colour. For a small-glyph
  number you can trust, take the pair from libs/engine/ng_config.h, or read a
  region whose text is large.
* A popup drawn over a region is read as a second surface inside that box: the
  boxes come from the layout, not the z-order. Regions are graded on the shot
  they were derived from; pick a shot without a popup over the pane you care about.
* Alternating grid rows and a gradient header band are not one surface, so
  `res-row-a`/`res-row-b` and `res-head-top`/`res-head-bot` name the halves of
  those bands rather than grading between them.
* A region derived from geometry that is present but empty reads as one flat
  colour: on a shot with no result rows, `res-row-a` and `res-gutter` both show
  the pane background and the table reports 1.00 for boundaries that have nothing
  on them. Whether anything was drawn inside a box is a separate question; the
  dominant-colour share column is where that shows.

  --rule x0,y0,x1,y1   print the colour runs along a line: what separates two
                       surfaces is often a 1px rule, not a colour step, and the
                       line is the only honest way to see it. Repeatable.
"""
import struct, sys, zlib, json, os
from collections import Counter

def load(p):
    d = open(p, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n': sys.exit('%s: not a PNG' % p)
    i, w, h, idat, bitdepth, ctype = 8, 0, 0, b'', 8, 6
    while i < len(d):
        ln = struct.unpack('>I', d[i:i+4])[0]; typ = d[i+4:i+8]; data = d[i+8:i+8+ln]
        i += 12 + ln
        if typ == b'IHDR':
            w, h, bitdepth, ctype = struct.unpack('>IIBB', data[:10])
        elif typ == b'IDAT': idat += data
        elif typ == b'IEND': break
    if bitdepth != 8 or ctype not in (2, 6): sys.exit('want 8-bit RGB/RGBA, got %d/%d' % (bitdepth, ctype))
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(idat); stride = w * bpp + 1
    rows = []; prev = bytearray(w * bpp)
    for y in range(h):
        line = bytearray(raw[y*stride+1:(y+1)*stride]); f = raw[y*stride]
        if f == 1:
            for x in range(bpp, len(line)): line[x] = (line[x] + line[x-bpp]) & 255
        elif f == 2:
            for x in range(len(line)): line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(len(line)):
                a = line[x-bpp] if x >= bpp else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(len(line)):
                a = line[x-bpp] if x >= bpp else 0; b = prev[x]; c = prev[x-bpp] if x >= bpp else 0
                p = a + b - c; pa, pb, pc = abs(p-a), abs(p-b), abs(p-c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(line); prev = line
    return w, h, rows, bpp

def lum(c):
    def f(v):
        v = v / 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = c[:3]
    return 0.2126 * f(r) + 0.7152 * f(g) + 0.0722 * f(b)

def ratio(a, b):
    la, lb = lum(a), lum(b)
    if la < lb: la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)

def hexs(c): return '#%02x%02x%02x' % c[:3]

def spread(c):
    """How far the channels are from each other. Text ink in this app is grey or
    a syntax hue; a sub-pixel antialiasing fringe is a near-neutral colour with
    10-30 points of channel spread, so spread names the difference instead of
    leaving it to luck."""
    return max(c[:3]) - min(c[:3])

def runs_h(rows, bpp, x0, y0, x1, y1):
    """Count and longest horizontal run of every colour in the box. A surface
    (or a gradient band) is drawn as a rect, so its colour runs the width of the
    box; a glyph stroke is a couple of pixels wide and never competes."""
    cnt, longest = Counter(), {}
    for y in range(y0, y1):
        r = rows[y]
        x = x0
        while x < x1:
            col = tuple(r[x*bpp:x*bpp+3]); run = 1
            while x + run < x1 and tuple(r[(x+run)*bpp:(x+run)*bpp+3]) == col: run += 1
            cnt[col] += run
            if run > longest.get(col, 0): longest[col] = run
            x += run
    return cnt, longest

def runs_v(rows, bpp, x0, y0, x1, y1):
    """The same, walking down columns: for a horizontal rule the run is vertical."""
    cnt, longest = Counter(), {}
    for x in range(x0, x1):
        y = y0
        while y < y1:
            col = tuple(rows[y][x*bpp:x*bpp+3]); run = 1
            while y + run < y1 and tuple(rows[y+run][x*bpp:x*bpp+3]) == col: run += 1
            cnt[col] += run
            if run > longest.get(col, 0): longest[col] = run
            y += run
    return cnt, longest


def modal(rows, bpp, x0, y0, x1, y1, tol=0):
    cnt, longest = runs_h(rows, bpp, x0, y0, x1, y1)
    if not cnt: sys.exit('empty rectangle')
    total = sum(cnt.values())
    # the surface is the colour with the longest unbroken stroke; count breaks a
    # tie. Text that outweighs its own background does not move the reading.
    col = max(cnt, key=lambda c: (longest[c], cnt[c]))
    n = cnt[col]
    if tol:      # a shaded surface: see the docstring
        n = sum(v for k, v in cnt.items()
                if all(abs(int(a) - int(b)) <= tol for a, b in zip(k, col)))
    return col, 100.0 * n / total, total

def line_read(rows, bpp, x0, y, x1, surf, minrun=2):
    """Read one scan line of a box whose surface colour is already known: the ink
    is the colour furthest from that surface in luminance.

    A colour only counts as ink when it survives `minrun` px. Antialiased and
    sub-pixel rendered text has no single colour: a stroke is a core plus a dozen
    neighbours, and horizontal RGB ordering adds a channel-split fringe one pixel
    wide. "Furthest in luminance" without a run floor lands on a fringe pixel and
    overstates the contrast of 11 px text.

    A line is skipped when it is not sitting on the box's surface - the longest
    stretch on it is something else, a selection fill or a gradient band. Better
    to report nothing for that line than to measure the text against a background
    it was never drawn on."""
    r = rows[y]
    longest = {}
    x = x0
    while x < x1:
        col = tuple(r[x*bpp:x*bpp+3]); run = 1
        while x + run < x1 and tuple(r[(x+run)*bpp:(x+run)*bpp+3]) == col: run += 1
        if col not in longest or run > longest[col]: longest[col] = run
        x += run
    if not longest: return None
    on = max(longest, key=lambda c: longest[c])
    if on != surf: return None       # the surface is not what this line sits on
    if longest[on] < (x1 - x0) // 2: return None
    ls = lum(surf)
    # Ink is drawn over the surface, so it is further from black than it is; a
    # fill of a widget drawn behind the region (a menu covering part of an editor)
    # is darker and is not the text. Themes invert: accept either direction, but
    # only away from the surface.
    cand = [(abs(lum(c) - ls), c, longest[c]) for c in longest
            if c != surf and (lum(c) > ls * 1.5 or lum(c) * 1.5 < ls)]
    if not cand: return None
    ok = [c for c in cand if c[2] >= minrun] or cand
    d, ink, run = max(ok)
    return ink, run, sum(1 for x in range(x0, x1) if tuple(r[x*bpp:x*bpp+3]) != surf)


def main():
    if len(sys.argv) < 2: sys.exit(__doc__)
    path = sys.argv[1]
    regions_path, rules = None, []
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        if args[i] == '--rule': rules.append(args[i+1]); i += 2
        elif regions_path is None: regions_path = args[i]; i += 1
        else: sys.exit('unexpected argument %r' % args[i])
    w, h, rows, bpp = load(path)
    print('%s  %dx%d' % (path, w, h))

    if rules:
        for spec in rules:
            x0, y0, x1, y1 = (int(v) for v in spec.split(','))
            probe(rows, bpp, x0, y0, x1, y1)
        return

    if regions_path is None:
        for cand in (os.path.join(os.path.dirname(path), 'regions.json'), 'build/regions.json'):
            if os.path.exists(cand): regions_path = cand; break
    if regions_path is None:
        sys.exit('no regions file: run tools/regions.py on this shot first\n'
                 '  python3 tools/regions.py %s build/regions.json' % path)
    doc = json.load(open(regions_path))
    win = doc.get('window')
    if win and [w, h] != win:
        sys.exit('%s is %dx%d but %s was measured at %dx%d - regenerate the regions\n'
                 '  python3 tools/regions.py %s %s'
                 % (path, w, h, regions_path, win[0], win[1], path, regions_path))
    print('regions from %s: shot %s, script %s line %d, window %dx%d'
          % (regions_path, doc.get('shot'), doc.get('script'), doc.get('script_line'),
             win[0], win[1]))

    reg, col = [], {}
    for name, info in sorted(doc['regions'].items()):
        x0, y0, x1, y1 = info['rect']
        x0, y0 = max(0, x0), max(0, y0); x1, y1 = min(w, x1), min(h, y1)
        if x1 - x0 < 1 or y1 - y0 < 1:
            print('  %-14s outside the image' % name); continue
        c, share, _px = modal(rows, bpp, x0, y0, x1, y1)
        # A panel shaded top to bottom is one surface whose rows are not one
        # colour: the gradient crosses an LSB step every few rows, and counting
        # exact bytes reports it as "two surfaces". So the surface column also
        # asks how much of the box is within 2 of the dominant colour, and calls
        # it shading when that is what closes the gap. The text gate below keeps
        # the strict count: a glyph's antialiased edge is within 2 of its
        # background too, and inflating that would turn "not measured" into a
        # ratio nobody can defend.
        _c2, shade, _px2 = modal(rows, bpp, x0, y0, x1, y1, tol=2)
        reg.append((name, [x0, y0, x1, y1], c, share, shade))   # clamped to the image
        col[name] = c
        note = ''
        if share < 90.0 and shade >= 90.0:
            note = '  <- shaded: the box steps by <=2 per channel, and every part of it is that surface'
        elif share < 90.0:
            note = '  <- only %.0f%% of the box is one colour: this box holds more than one surface' % share
        print('  %-14s %-8s L=%.4f  %-19s%s' % (name, hexs(c), lum(c),
              '(%.1f%% dominant)' % share, note))

    # Adjacency is measured from the rectangles, not asserted from a list: a
    # pair that does not touch has no boundary to grade.
    surf = {n: (r, c) for n, r, c, _, _ in reg}
    names = sorted(surf)

    def touch(a, b):
        """True when the two boxes sit next to each other: aligned along the axis
        they are stacked on (by at least half the narrower box, so a sliver
        floating in the middle of a pane is not an edge) and no more than 6px
        apart on the other axis - the gap a 1px rule and its padding can leave."""
        xov = min(a[2], b[2]) - max(a[0], b[0])
        yov = min(a[3], b[3]) - max(a[1], b[1])
        narx = min(a[2] - a[0], b[2] - b[0]); nary = min(a[3] - a[1], b[3] - b[1])
        if xov > 0 and 2 * xov >= narx:
            return -6 <= max(a[1], b[1]) - min(a[3], b[3]) <= 6
        if yov > 0 and 2 * yov >= nary:
            return -6 <= max(a[0], b[0]) - min(a[2], b[2]) <= 6
        return False

    def inside(a, b):
        """True when a is wholly within b: then the two boxes are probes of one
        surface, not two surfaces with a boundary between them, and grading
        their ratio reports 1.00 for an edge that was never meant to be drawn."""
        return (a[0] >= b[0] - 1 and a[1] >= b[1] - 1 and
                a[2] <= b[2] + 1 and a[3] <= b[3] + 1)

    pairs, subsumed = [], []
    for i in range(len(names)):
        for j in range(i + 1, len(names)):
            a, b = surf[names[i]][0], surf[names[j]][0]
            if inside(a, b) or inside(b, a):
                subsumed.append((names[i], names[j])); continue
            # If a rule has its own named box, grade the two half-boundaries it
            # creates instead of the pair that spans it - grading both would
            # report the same edge twice, once with the rule and once without.
            spanned = False
            for other in names:
                if other in (names[i], names[j]): continue
                if not (other.endswith('rule') or other.endswith('-top')
                        or other.endswith('-bot')): continue
                o = surf[other][0]
                if (touch(a, o) and touch(o, b)) or (touch(b, o) and touch(o, a)):
                    spanned = True; break
            if spanned: continue
            if touch(a, b): pairs.append((names[i], names[j]))
    if subsumed:
        print('\nprobes of one surface (a box inside another - no boundary to grade):')
        for a, b in subsumed: print('  %-14s inside %s' % (a, b))
    print('\nsurface pairs with a boundary between them (%d of %d combinations):' % (len(pairs),
          len(names) * (len(names) - 1) // 2))

    # An edge is drawn one of two ways: the two surfaces differ in colour, or a
    # rule of a third colour sits between them. Measure both, because the app
    # spends most of its boundaries on the second kind and a surface-vs-surface
    # ratio alone calls those "1.00, not drawn" when they plainly are.
    edges = []
    for a, b in pairs:
        gap = gap_colors(rows, bpp, surf[a][0], surf[b][0], col[a], col[b])
        direct = ratio(col[a], col[b])
        best, who = direct, 'colour step alone'
        for g, n in gap.items():
            r = min(ratio(g, col[a]), ratio(g, col[b]))
            if r > best: best, who = r, 'a %s rule, %d px of it' % (hexs(g), n)
        edges.append((best, direct, a, b, who, gap))
    for best, direct, a, b, who, gap in sorted(edges):
        flag = '   <- nothing drawn, and the two colours are the same' if best < 1.10 \
               else ('   <- soft' if best < 1.5 else '')
        print('  %-14s / %-14s step %5.2f  edge %5.2f  by %s%s'
              % (a, b, direct, best, who, flag))
    weakest = min(edges) if edges else None
    if weakest:
        print('\nweakest boundary: %s / %s at %.2f (%s)'
              % (weakest[2], weakest[3], weakest[0], weakest[4]))

    print('\nthe line itself, for the boundaries that are not a plain colour step:')
    for best, direct, a, b, who, gap in sorted(edges):
        if direct > 1.6 or not gap: continue
        line = between(surf[a][0], surf[b][0])
        if not line: continue
        txt = '  %-14s / %-14s ' % (a, b)
        for rc, rn in runs_along(rows, bpp, *line)[:10]: txt += '%s x%d ' % (hexs(rc), rn)
        print(txt)

    print('\ntext on its own surface (want 4.5 and above). Measured from rendered '
          'pixels,\nso the ink is a stroke core, not the theme colour the glyph was '
          'drawn with: antialiasing\nlowers the number. Regions under a popup, a '
          'selection or a gradient are reported\nas not measured rather than guessed at.')
    for name, rbox, c, share, shade in reg:
        if name.endswith('rule') or name.endswith('-top') or name.endswith('-bot') \
           or name.endswith('-strip'): continue     # a rule is not written on
        x0, y0, x1, y1 = rbox
        surf = c
        # A shaded panel passes on its shaded share: the box is one surface even
        # though its rows are not one byte. Ink attribution still works off the
        # exact colour, line by line, so this does not soften any measurement -
        # it stops the tool refusing to look at a patch that has nothing on it.
        # A box whose surface is not exposed anywhere in it is under a popup, a
        # selection or a scroll: the pixels there belong to something else.
        exposed = max(runs_h(rows, bpp, x0, y0, x1, y1)[1].get(surf, 0),
                      runs_v(rows, bpp, x0, y0, x1, y1)[1].get(surf, 0))
        if shade < 90.0 or exposed < 3 * max(1, (x1 - x0)) // 4:
            print('  %-14s not measured: only %.0f%% of the box is one colour, and the '
                  'longest unbroken stretch of it is %dpx - the box is holding more than '
                  'one surface, or something is drawn over it'
                  % (name + ' text', share, exposed))
            continue
        reads = [line_read(rows, bpp, x0, y, x1, surf) for y in range(y0, y1)]
        reads = [r for r in reads if r]
        if not reads:
            print('  %-14s nothing drawn on it' % (name + ' text'))
            continue
        if len(reads) < 5:
            print('  %-14s only %d lines carried ink that could be attributed to this '
                  'surface - too few to report' % (name + ' text', len(reads)))
            continue
        # A region holds more than one ink on purpose: a menu bar has bright
        # titles and a faint hint, a grid has values, nulls and row numbers. So
        # group the ink by luminance and report each shade that carries a real
        # share of the pixels, worst first - one number for the region would
        # grade the faintest label as if it were the body text, or hide it.
        band = Counter(); runs = {}
        for ink, run, _n in reads:
            k = tuple(v & 0xf8 for v in ink)
            band[k] += 1
            runs[k] = max(runs.get(k, 0), run)
        tot = sum(band.values())
        inks = [(ratio(c, surf), c, n, runs[c]) for c, n in band.items()
                if n >= 8 and n * 25 >= tot and spread(c) < 16]
        if not inks:
            fr = max(band, key=lambda k: band[k]) if band else (0, 0, 0)
            why = ('sub-pixel glyph rendering splits every stroke into channel-'
                   'coloured fringes (%s here), so the pixels do not contain the '
                   'colour the text was drawn in' % hexs(fr)) if band else \
                  'nothing was drawn on this surface'
            print('  %-14s not measured: %s' % (name + ' text', why))
            continue
        worst = min(inks)
        note = '   <- too faint for 11 px text' if worst[0] < 4.5 else ''
        print('  %-14s %s on %s  worst %5.2f  (%d px ink, %d lines)%s'
              % (name + ' text',
                 '  '.join('%s %5.2f' % (hexs(c), r) for r, c, n, run in inks[:3]),
                 hexs(surf), worst[0], tot, len(reads), note))

def pixels(rows, bpp, coords, vertical):
    if vertical: return [tuple(rows[y][x*bpp:x*bpp+3]) for x, y in coords]
    return [tuple(rows[y][x*bpp:x*bpp+3]) for x, y in coords]


def gap_colors(rows, bpp, a, b, ca, cb, depth=4, minrun=3):
    """The colours painted in the sliver between two boxes, sampled at three
    points along their facing edge. This is where a 1px rule lives: two boxes may
    not touch (each was inset to stay clear of the edge) while the pixels between
    them carry the line that separates the surfaces.

    A colour only counts when it runs `minrun` px along the line: a rule is drawn
    as a rect and runs the width of the pane, a text pixel happens to sit in the
    sampled band once and is not part of the boundary."""
    out = {}
    xov = min(a[2], b[2]) - max(a[0], b[0])
    yov = min(a[3], b[3]) - max(a[1], b[1])
    if xov > 0:                        # one above the other: read down a column
        top, bot = (a, b) if a[1] <= b[1] else (b, a)
        y0 = max(top[3] - depth, 0); y1 = min(bot[1] + depth, len(rows))
        for k in range(1, 4):
            x = max(a[0], b[0]) + k * xov // 4
            for c, n in runs_v(rows, bpp, x, y0, x + 1, y1)[1].items():
                if c not in (ca, cb) and n >= minrun: out[c] = out.get(c, 0) + n
    elif yov > 0:                      # side by side: read across the gap only
        left, right = (a, b) if a[0] <= b[0] else (b, a)
        x0 = max(left[2] - depth, 0); x1 = min(right[0] + depth, 1 << 30)
        if x1 - x0 < 1: return out
        for k in range(1, 4):
            y = max(a[1], b[1]) + k * yov // 4
            for c, n in runs_h(rows, bpp, x0, y, x1, y + 1)[1].items():
                if c not in (ca, cb) and n >= minrun: out[c] = out.get(c, 0) + n
    return out


def between(a, b):
    """A line that crosses from one box into the other, along the axis they are
    stacked on. Returns None when they are not stacked on that axis."""
    if max(a[1], b[1]) < min(a[3], b[3]):        # side by side: probe a row
        y = (max(a[1], b[1]) + min(a[3], b[3])) // 2
        return (min(a[0], b[0]), y, max(a[2], b[2]), y)
    if max(a[0], b[0]) < min(a[2], b[2]):        # one above the other: probe a column
        x = (max(a[0], b[0]) + min(a[2], b[2])) // 2
        return (x, min(a[1], b[1]), x, max(a[3], b[3]))
    return None

def runs_along(rows, bpp, x0, y0, x1, y1):
    out = []
    if y0 == y1:
        r = rows[y0]
        rng = [(x, tuple(r[x*bpp:x*bpp+3])) for x in range(x0, x1)]
    else:
        rng = [(y, tuple(rows[y][x0*bpp:x0*bpp+3])) for y in range(y0, y1)]
    for _, c in rng:
        if out and out[-1][0] == c: out[-1][1] += 1
        else: out.append([c, 1])
    return [tuple(x) for x in out]

def probe(rows, bpp, x0, y0, x1, y1):
    runs = runs_along(rows, bpp, x0, y0, x1, y1)
    print('\nline %d,%d -> %d,%d (%d px):' % (x0, y0, x1, y1, abs(x1 - x0) or abs(y1 - y0)))
    for c, n in runs:
        print('  %-8s x%-5d L=%.4f' % (hexs(c), n, lum(c)))
if __name__ == "__main__":
    main()
