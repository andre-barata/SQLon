#!/usr/bin/env python3
"""mkicons.py : generates res/icon16.png, SQLon's 16x16 sprite sheet,
and -- with --logos=DIR -- the titlebar's full-colour mark cells.

STYLE - monochrome, flat, vector. No gradients, no two-colour "3D", no baked-in
hue. Every glyph is a shape, not a picture of a shape.

The sheet is stored as *coverage*: R = G = B = A = how much ink covers the pixel.
The app draws it premultiplied with the theme colour as the vertex colour, so the
same pixels serve dark theme, light theme, hover, selection and dimmed/disabled
- no second sheet, no re-upload.

GEOMETRY - the rules that keep 60 glyphs looking like one set at 16 px:

  * 16x16 cell, 1 px margin, so the live area is 14x14 centred at (8, 8); the
    margin is what antialiasing spends, so it is not available as drawing room;
  * the live area is a budget that has to be *spent*: the long side of the ink box
    is 14 px for anything with a frame or a disc, and no glyph below 10. "About
    the middle of the cell" measures 12 px (75%) and reads as 60 small pictures
    in a big box - which is what this set did until every ink box was measured
    (`--report`); a half-pixel margin (15 px, 93.75%) is not on offer: it puts
    every axis-aligned stroke on a half-pixel edge, soft at any scale;
  * strokes are 1 px wide with both edges on whole pixels - a hairline at x+0.5
    comes out half-lit and the set reads as blurry, so edges are integers;
  * corners are square except on discs (error / warning / info / radio), which
    are circles, and the two folder glyphs, whose tab is a 45-degree cut;
  * maximum three elements per glyph; a fourth means the wrong glyph (a table is
    a grid, not a grid with a caption and a key);
  * a "badge" (plus, x, play triangle) sits at bottom-right and may break the
    margin by 1 px, because one drawn inside the margin shrinks to nothing;
  * marks that mean *direction* (the tree's collapse triangles) are solid
    triangles, not hairline chevrons: a 2 px V is almost all antialiased edge,
    and the two triangles are exact rotations about (8, 8) so a node cannot
    appear to shift when it opens.

Rasterising: every shape is a *compound* polygon - one or more closed contours -
and each output pixel is sampled 8x8, the hit count becoming its coverage. A
sample is inside when a ray to its right crosses an odd number of edges over all
contours of the shape together, which is what makes the second contour of
`frame(...)` a hole. Contours are closed separately, never concatenated: joined
into one point list the join invents an edge from the last vertex of one contour
to the first of the other, flipping parity across a swath of the shape. Integer-
edge rectangles then land at exactly 0 or 255 - crisp - while diagonals (the
magnifier handle, the scissors) and curves get 1/8-step AA from the same code.

Cell order (row-major) is mirrored by the sprite enum in libs/engine/ng_res.h -
kept in sync by hand, which is what this list is for:

    row 0: execute, newquery, connect, disconnect, save, results, messages, refresh
    row 1: database, table, view, column, key, index, procedure, function
    row 2: chevron-right, chevron-down, folder, folder-open, filter, close-x, check, sort-asc
    row 3: sort-desc, error, warning, info, stop, script, timeline, capture
    row 4: win-minimize, win-maximize, win-restore, win-close, checkbox, radio, drag-handle, logo
    row 5: logo-lid, logo-console, logo-prompt, find, comment, undo, redo, cut
    row 6: copy, paste, selectall, help, open, box, viewdata, win-minimize-h
    row 7: win-maximize-h, win-restore-h, win-close-h, options

viewdata is the eye on a table row's right edge - the button that writes the
table's SELECT into a tab. It is the set's third mark for looking: view is a
framed window, find is a magnifier, and the eye is the one that says *the rows*,
which is what the button asks for. After it come the four window-button hover
variants (win-minimize-h ... win-close-h): the same glyphs at 1.8x stroke -
1 px resting against 1.5 px hover on the 16 px grid, which draws 1:1 at
NG_ICON_SIZE so the cell stroke is the logical stroke - which the titlebar's
window buttons draw while the pointer is on them - their hover answer is a
heavier stroke, not a background fill.

The logo family is four cells. The product mark (the two-tone lid cylinder,
user-approved) draws as THREE layers: SPR_LOGO_LID - the lid alone, the top
ellipse plus its skirt down to the seam - under SPR_LOGO, the cylinder below the
seam with only the band arc cut out as a hole, under SPR_LOGO_PROMPT, the prompt
chevron as solid white ink, so the in-app mark and the .ico carry the same white
chevron instead of a dark backdrop showing through a hole. SPR_LOGO_CONSOLE is
the old mark (the console+prompt glyph from before the cylinder): the explorer
tree's connection roots and the drag chip draw that one, the cylinder stays the
shell/titlebar mark. These cells keep the sheet's own 16-grid geometry.

The full-colour picture - the .ico's ladder and the titlebar's cell - wears a
second geometry, and it is the approved design: the "two-tone lid" tile of the
icon sheet, ported as parametric contours in the tile's own 256-space (see
"the sheet-3 tile mark" below) and rasterised directly at every size the ladder
asks for. What maps to the output canvas is
the design's INK BOX, not the tile's margins: the tile carries its own empty
border, and scaling the whole 256 cell left the mark a ~12x14 px picture
inside a 24 px slot - the "16x16 inside a 24" complaint. The ink box's long
side fills n-2 px, centred, aspect preserved (see _tile_ink_box). The sheet's
cells and the tile picture are one design read two ways; the tile's geometry
is the source of the picture, and logo_composite is the one source both
consumers read.

The titlebar draws the mark at 24 logical units, not 16 - and the sheet's
cells are coverage, uniform in size, and sampled NEAREST, so neither a 16 px
cell stretched to 24 nor a 32 px cell minified to 24 is crisp: the titlebar
cell is instead the mark composited in FULL COLOUR at its drawn size
(--logos=res writes res/logo24.png and res/logo48.png, the .ico's own picture
- this module's logo_composite is the .ico's - premultiplied for the render
path's PREMUL blend, 48 px for a 1.5x+ display the way the sheet keeps a 2x
raster). The sheet keeps the three coverage cells for the tree and the dialog;
only the titlebar and the .ico wear the tile's full-colour picture.
"""
import zlib, struct, sys

W = H = 16
COLS = ROWS = 8
SHEET_W, SHEET_H = W * COLS, H * ROWS
SS = 8                                   # 8x8 samples per pixel

# ---------------------------------------------------------------- rasterizer --
class Shape:
    """A compound polygon in cell coordinates: one or more closed contours.

    A hole has to be a contour of its own. Concatenating two contours into one point
    list invents an edge from the last vertex of one to the first of the other, and
    that stray edge flips parity over a whole swath of pixels - which is how every
    keyline in this set came out with a soft ramp running down one side of a straight
    line, at 16 px indistinguishable from a gradient. Each contour is closed
    separately and the even-odd rule is evaluated across all of them together."""
    def __init__(self, contours):
        self.contours = [[(float(x), float(y)) for x, y in c] for c in contours]

def rect(x, y, w, h):
    return Shape([[(x, y), (x + w, y), (x + w, y + h), (x, y + h)]])

def frame(x, y, w, h, t=1.0):
    """A rectangular outline. t px thick, both edges on the coordinates given."""
    return Shape([[(x, y), (x + w, y), (x + w, y + h), (x, y + h)],
                  [(x + t, y + t), (x + t, y + h - t), (x + w - t, y + h - t),
                   (x + w - t, y + t)]])

def poly(pts):
    return Shape([pts])

def disc(cx, cy, r, seg=40, ro=None):
    """Filled circle, or a ring when ro (outer radius) is given."""
    import math
    inner = []
    if ro is not None:
        inner = [(cx + ro * math.cos(-a), cy + ro * math.sin(-a)) for a in
                 [2 * math.pi * i / seg for i in range(seg)]]
    outer = [(cx + r * math.cos(a), cy + r * math.sin(a)) for a in
             [2 * math.pi * i / seg for i in range(seg)]]
    return Shape([outer] + ([inner[::-1]] if ro is not None else []))

def rrect_pts(x, y, w, h, r):
    import math
    pts = []
    for cx, cy, a0, a1 in ((x + w - r, y + r, -90, 0), (x + w - r, y + h - r, 0, 90),
                           (x + r, y + h - r, 90, 180), (x + r, y + r, 180, 270)):
        for i in range(7):
            a = math.radians(a0 + (a1 - a0) * i / 6)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def roundrect(x, y, w, h, r):
    return [Shape([rrect_pts(x, y, w, h, r)])]


def halfring(cx, cy, r, t=1.2, lower=True, seg=24):
    """Half an annulus, ends squared off. A cylinder's bottom is a half ellipse; a full
    ring there puts a line across the middle of the body and the glyph stops reading
    as a database and starts reading as a spool."""
    import math
    a0, a1 = (0, 180) if lower else (180, 360)
    ri = r - t
    outer = [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / seg)),
              cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / seg))) for i in range(seg + 1)]
    inner = [(cx + ri * math.cos(math.radians(a1 - (a1 - a0) * i / seg)),
              cy + ri * math.sin(math.radians(a1 - (a1 - a0) * i / seg))) for i in range(seg + 1)]
    return [Shape([outer + inner])]   # one band: the two radial ends are real edges


def outline(*contours):
    """Several contours in ONE polygon. Even-odd then treats the later ones as holes.

    This matters: coverage() unions *separate* polygons (so overlapping bars make a
    solid cross), which means an inner contour passed as its own polygon adds ink
    instead of cutting it out. Every glyph that needs a hole - a keyline, a warning
    triangle, the console bezel - has to carry the hole inside the same polygon."""
    return [Shape([list(c) for c in contours])]

def scaled(shapes, k):
    """Re-express geometry designed on the 16 grid for a cell of 16*k px.

    Stroke widths go through max(1, round(t*k)) rather than scaling exactly: a 1.5 px
    edge on a whole-pixel grid is half-lit, and a hairline that is half-lit reads as
    blurry, which is the one failure a bigger grid is supposed to fix."""
    return [Shape([[(x * k, y * k) for (x, y) in c] for c in sh.contours]) for sh in shapes]


def coverage(shapes):
    """Coverage buffer for one cell.

    Even-odd *within* a polygon (that is how a ring is a ring: the inner contour is
    wound inside the outer one), but a union *across* polygons. Filling the whole
    list with one even-odd rule makes a cross out of two overlapping bars come out
    with a hole where they meet, and an x drawn inside a ring disappears. """
    grid = [[0.0] * W for _ in range(H)]
    for sh in shapes:
        assert hasattr(sh, 'contours'), 'motif helper returned a list, not a Shape'
        acc = one(sh.contours)
        for y in range(H):
            for x in range(W):
                if acc[y][x] > grid[y][x]:
                    grid[y][x] = acc[y][x]
    return grid


def one(contours):
    """Coverage of a compound polygon.

    A sample is inside when the ray to its right crosses an odd number of edges over
    *all* the contours together: that is what makes the second contour a hole instead
    of a second shape. It only works because each contour is closed on its own -
    concatenated contours invent an edge between them, and that edge put a soft ramp
    down one side of every keyline in this set."""
    grid = [[0.0] * W for _ in range(H)]
    for py in range(H):
        for px in range(W):
            hit = 0
            for sy in range(SS):
                y = py + (sy + 0.5) / SS
                for sx in range(SS):
                    x = px + (sx + 0.5) / SS
                    n = 0                      # crossings over every contour at once
                    for c in contours:
                        for i in range(len(c)):
                            ax, ay = c[i]
                            bx, by = c[(i + 1) % len(c)]
                            if (ay > y) != (by > y):
                                t = (y - ay) / (by - ay)
                                if ax + t * (bx - ax) > x:
                                    n += 1
                    if n & 1:
                        hit += 1
            grid[py][px] = hit / float(SS * SS)
    return grid

# ------------------------------------------------------------------- motifs --
# Each motif is written on the 16 grid with whole-pixel edges wherever the stroke is
# axis-aligned. Half-pixel edges are only ever deliberate, on diagonals and circles.

def doc():
    """A page, drawn as an *outline*. Filled first, then a plus or a play mark inside
    it, and the mark is the same colour as the page: it disappears. The mark has to
    sit on the dark interior, so the page is a 1 px keyline with a cut corner."""
    return [frame(2, 1, 12, 14, 1), poly([(11.4, 1), (14, 3.6), (14, 4.4), (11.4, 4.4)])]

def doc_lines():
    return doc() + [rect(4, 5, 8, 1), rect(4, 8, 8, 1), rect(4, 11, 5, 1)]

def grid():
    """A table: a frame with one divider each way."""
    return [frame(1, 2, 14, 12, 1), rect(1, 7, 14, 1), rect(5, 2, 1, 12)]

def ring(cx, cy, r, t=1.4, seg=40):
    return [disc(cx, cy, r + t / 2.0, seg=seg, ro=r - t / 2.0)]

def plus(cx, cy, a=2.5, t=1):
    return [rect(cx - a, cy, 2 * a + 1, t), rect(cx, cy - a, t, 2 * a + 1)]

def cross(cx, cy, a=4.4, t=1.6):
    """Two bars at 45 and 135 degrees. The offset must be perpendicular to the bar -
    parallel to it and the bar has zero area, which is how three glyphs managed to
    render as nothing at all."""
    import math
    out = []
    for ang in (45, 135):
        r = math.radians(ang)
        dx, dy = a * math.cos(r), a * math.sin(r)
        px, py = -(t / 2.0) * math.sin(r), (t / 2.0) * math.cos(r)
        out.append(poly([(cx - dx + px, cy - dy + py), (cx + dx + px, cy + dy + py),
                         (cx + dx - px, cy + dy - py), (cx - dx - px, cy - dy - py)]))
    return out

def chevron(cx, cy, right=True, size=3.6, t=2.0):
    """A V of two segments, thickness t, drawn as one polygon so the corner is solid."""
    d = 1 if right else -1
    x0 = cx - d * size
    return [poly([(x0, cy - size), (cx, cy), (x0, cy + size),
                  (x0 + d * t * 0.71, cy + size + t * 0.71),
                  (cx + d * t * 0.71, cy + t * 0.71),
                  (x0 + d * t * 0.71, cy - size + t * 0.71)])]

def arc(cx, cy, r, t, a0, a1, seg=32):
    """A band of an annulus between two angles, degrees, swept in increasing order.

    Screen y grows down, so increasing angle runs clockwise on screen. The ends are
    radial cuts, which is what lets a rotation glyph leave a gap in front of its head:
    a closed circle with a triangle parked on it reads as a target rather than as a
    turn, and says nothing about direction."""
    import math
    ri = r - t / 2.0
    ro = r + t / 2.0
    n = max(2, int(seg * abs(a1 - a0) / 360.0))
    outer = [(cx + ro * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
              cy + ro * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
    inner = [(cx + ri * math.cos(math.radians(a1 - (a1 - a0) * i / n)),
              cy + ri * math.sin(math.radians(a1 - (a1 - a0) * i / n))) for i in range(n + 1)]
    return [Shape([outer + inner])]

def elring(cx, cy, rx, ry, t=1.4, seg=36):
    """An elliptical keyline: the rim of a cylinder. rx and ry are to the *centre* of
    the stroke, so the widest ink spans cx-rx-t/2 .. cx+rx+t/2 and the body's sides
    have to be drawn on those columns - a rim wider than the body reads as a hat."""
    import math
    a = [(cx + (rx + t / 2.0) * math.cos(2 * math.pi * i / seg),
          cy + (ry + t / 2.0) * math.sin(2 * math.pi * i / seg)) for i in range(seg)]
    b = [(cx + (rx - t / 2.0) * math.cos(2 * math.pi * i / seg),
          cy + (ry - t / 2.0) * math.sin(2 * math.pi * i / seg)) for i in range(seg)]
    return [Shape([a, b[::-1]])]

def halfel(cx, cy, rx, ry, t=1.4, seg=20):
    """The lower half of an elliptical keyline, ends cut radially: the bottom of a
    cylinder curving away behind the sides."""
    import math
    outer = [(cx + (rx + t / 2.0) * math.cos(math.radians(180.0 * i / seg)),
              cy + (ry + t / 2.0) * math.sin(math.radians(180.0 * i / seg))) for i in range(seg + 1)]
    inner = [(cx + (rx - t / 2.0) * math.cos(math.radians(180.0 - 180.0 * i / seg)),
              cy + (ry - t / 2.0) * math.sin(math.radians(180.0 - 180.0 * i / seg))) for i in range(seg + 1)]
    return [Shape([outer + inner])]

def arrowhead(cx, cy, dx, dy, size=3.0):
    """A solid triangle pointing along (dx, dy)."""
    import math
    n = math.hypot(dx, dy)
    ux, uy = dx / n, dy / n
    px, py = -uy, ux
    return [poly([(cx + ux * size, cy + uy * size),
                  (cx - ux * size + px * size, cy - uy * size + py * size),
                  (cx - ux * size - px * size, cy - uy * size - py * size)])]

# -------------------------------------------------------------------- icons --
def icon_execute():
    return [poly([(3, 2), (14, 8), (3, 14)])]

def icon_newquery():
    return doc() + [rect(4, 4, 8, 1), rect(4, 6, 6, 1)] + plus(11, 11, 3, 1.2)

def plug(x0, y0):
    """A plug with a *solid* body. A 1 px keyline body next to two 1 px prongs is five
    vertical lines in eight pixels, which is not a plug at 16 px; 2 px prongs, a 2 px
    gap between them and a filled body is. Ten wide, fourteen tall: it has to read as
    the same object as the version wearing a badge."""
    return [rect(x0 + 1, y0, 2, 4), rect(x0 + 7, y0, 2, 4),    # prongs
            rect(x0, y0 + 4, 10, 5),                           # body
            rect(x0 + 4, y0 + 9, 2, 5)]                        # cable


def icon_connect():
    return plug(3, 1)


def icon_disconnect():
    # the same plug, one px left, with an x across the cable. The badge takes a pixel
    # of the margin, which is exactly what makes the x readable.
    return plug(2, 1) + cross(12, 12, 3.2, 1.8)

def icon_save():
    """A floppy, which is what everyone still reaches for: a square, a shutter and a
    label. Drawn with whole-pixel edges so it does not turn to mush."""
    return [frame(1, 1, 14, 14, 1), rect(4, 1, 5, 5), frame(4, 9, 8, 6, 1)]

def icon_results():
    return [frame(1, 2, 14, 12, 1), rect(1, 6, 14, 1), rect(1, 10, 14, 1), rect(5, 2, 1, 12)]

def icon_messages():
    return [poly([(1, 2), (15, 2), (15, 11), (8, 11), (5, 15), (5, 11), (1, 11)])]

def icon_refresh():
    """Three quarters of a ring, and a gap in front of the head. A closed circle with
    a triangle sitting on it reads as a target, not as a turn - and with no gap there
    is no way to see which way it goes, or that the head is a head."""
    import math
    a0, a1, r = 328.0, 600.0, 6.0
    th = math.radians(a1)
    tx, ty = -math.sin(th), math.cos(th)           # direction of travel at the end
    ex, ey = 8 + r * math.cos(th) + 0.8 * tx, 8 + r * math.sin(th) + 0.8 * ty
    return arc(8, 8, r, 2.0, a0, a1, 52) + arrowhead(ex, ey, tx, ty, 2.7)

def icon_database():
    """A cylinder: a narrow rim ellipse, two sides, and the bottom curving away behind
    them. The rim's widest ink lands on x=3 and x=13, so the sides are drawn on those
    same columns - the previous version had a circular top 1 px wider than the body,
    which reads as a hat sitting on a narrower glass. A circular top also reads as a
    spool: the rim has to be squashed."""
    return elring(8, 4.5, 6.0, 2.3, 1.4) + halfel(8, 11.5, 6.0, 2.3, 1.4) + \
        [rect(2, 4.5, 1, 7), rect(13, 4.5, 1, 7)]

def icon_table():
    return grid()

def icon_view():
    return [frame(1, 3, 14, 10, 1), rect(2, 6, 12, 1), rect(2, 9, 12, 1)]

def icon_column():
    """A result set with one column picked out. The band runs edge to edge, so the
    clear gaps either side of it are 2 px and 5 px instead of four 1 px slits."""
    return [frame(1, 2, 14, 12, 1), rect(4, 2, 4, 12)]

def icon_key():
    """Bow, shaft, one tooth. A diagonal shaft with 1 px teeth dissolves at 16 px; a
    2 px shaft, a 2 px tooth and a bow with a 2.8 px hole survive."""
    return ring(5.2, 9.5, 3.1, 2.2, 36) + [rect(8, 8.5, 6, 2), rect(12, 10.5, 2, 3)]

def icon_index():
    return [rect(1, 2, 1, 1), rect(3, 2, 12, 1), rect(1, 6, 1, 1), rect(3, 6, 8, 1),
            rect(1, 10, 1, 1), rect(3, 10, 12, 1), rect(1, 13, 1, 1), rect(3, 13, 8, 1)]

def icon_procedure():
    """A routine you can run: a solid tablet with the play triangle knocked out of
    it. Two contours in one polygon cut a hole; two polygons union, which would bury
    the mark and leave a brick."""
    return outline(rrect_pts(1, 2, 14, 12, 2.0), [(10, 8), (5, 4.5), (5, 11.5)])

def icon_function():
    """A routine that hands back a value: the same tablet with an arrow knocked out."""
    return outline(rrect_pts(1, 2, 14, 12, 2.0),
                   [(3.2, 7), (8, 7), (8, 5), (12.6, 8), (8, 11), (8, 9), (3.2, 9)])

def icon_chevron_right():
    """Solid triangles, not hairline chevrons. The V was 13 px of ink of which 11 were
    partly lit - at 16 px a 2 px V is nothing but antialiased edge, and it reads as a
    smudge rather than as "click me". A triangle has one whole-pixel edge and an apex
    on a whole pixel: it says open or closed from across the room, which is all a
    collapse marker is for."""
    return [poly([(5, 3), (12, 8), (5, 13)])]

def icon_chevron_down():
    return [poly([(3, 5), (13, 5), (8, 12)])]

def icon_folder(open_=True):
    if not open_:
        return [poly([(1, 2), (6, 2), (7.5, 4), (15, 4), (15, 14), (1, 14)])]
    return [poly([(1, 2), (6, 2), (7.5, 4), (15, 4), (15, 5), (1, 5)]),
            poly([(1, 5), (14, 5), (12, 14), (1, 14)]), rect(3, 5, 9, 1)]

def icon_filter():
    return [poly([(1, 2), (15, 2), (9, 8), (9, 14), (7, 12), (7, 8)])]

def icon_close():
    return cross(8, 8, 6.2, 2.0)

def icon_check():
    return [poly([(1, 8), (6, 13), (15, 3), (13.4, 1.6), (6, 10.8), (2.6, 6.6)])]

def icon_sort(asc=True):
    st = [rect(1, 3, 8, 1), rect(1, 7, 6, 1), rect(1, 11, 4, 1)]
    return st + arrowhead(11.5, 8, 0, -1 if asc else 1, 3.0)

def icon_error():
    return ring(8, 8, 6.0, 1.4, 44) + cross(8, 8, 2.8, 1.5)

def icon_warning():
    # one polygon: outer triangle, inner triangle -> the frame; the ! then lands on
    # the empty interior. Two polygons here would union and bury the !.
    return outline([(8, 1.4), (14.8, 14.2), (1.2, 14.2)],
                   [(8, 5.2), (12.6, 12.8), (3.4, 12.8)]) + \
        [rect(7, 6.8, 2, 3.8), rect(7, 11.4, 2, 1.6)]

def icon_info():
    return ring(8, 8, 6.0, 1.4, 44) + [rect(7.3, 6.4, 1.4, 5.2), rect(7.3, 3.6, 1.4, 1.6)]

def icon_help():
    """A question mark, drawn blocky: a bar, a drop, a stem, a dot. A curved ? at
    16 px is a smudge, and a smudge next to info is a coin flip."""
    return ring(8, 8, 6.0, 1.4, 44) + \
        [rect(6, 5.2, 4, 1.4), rect(8.6, 5.2, 1.4, 2.6), rect(7.3, 7.8, 1.4, 2.4),
         rect(7.3, 10.8, 1.4, 1.4)]

def icon_stop():
    return [rect(2, 2, 12, 12)]

def icon_script():
    return doc_lines()

def icon_timeline():
    return [rect(1, 7, 14, 2)] + [disc(4, 8, 2.6, seg=28), disc(12, 8, 2.6, seg=28)]

def icon_capture():
    return ([poly([(1, 5), (4, 5), (5, 3), (11, 3), (12, 5), (15, 5), (15, 14), (1, 14)])] +
            ring(8, 8.5, 3.2, 1.4, 28))

# The four window glyphs take their stroke as a parameter: t is the resting
# weight in CELL px, and the hover variants below draw the same geometry at
# 1.8x - the ratio held exactly. The buttons are toolbuttons whose sprite is
# drawn at NG_ICON_SIZE (16 logical px) and the 1x sheet's cell is 16 texels,
# so the cell draws 1:1 and a cell stroke IS the logical stroke at scale 1.0:
# the user's ask is a 1 px resting stroke (EM-equivalent) and a 1.8 px hover
# stroke, i.e. t=1 resting and t=1.8 hover here; the 2x sheet scales both by 2.
# On the 16 px grid the resting stroke keeps whole-pixel edges; the hover's
# 1.8 px is fractional on both grids - AA is the hover's cost and the coverage
# integral still measures 1.8 - and the hover contour grows off the anchored
# edge, never centres on the resting one.
def icon_minimize(t=1.0):
    return [rect(2, 12, 12, t)]

def icon_maximize(t=1.0):
    return [frame(2, 2, 12, 12, t)]

def icon_restore(t=1.0):
    return [frame(1, 4, 10, 10, t), poly([(4, 2), (14, 2), (14, 12), (14 - t, 12),
                                          (14 - t, 2 + t), (4, 2 + t)])]

def icon_win_close(t=1.0):
    return cross(8, 8, 6.2, t)

def icon_minimize_h():
    """The hover variants: the same glyph at 1.8x stroke (1 px -> 1.8 px here).
    The titlebar's window buttons answer the pointer with these and no
    background fill at all - the stroke weight IS the hover state."""
    return icon_minimize(1.8)

def icon_maximize_h():
    return icon_maximize(1.8)

def icon_restore_h():
    return icon_restore(1.8)

def icon_win_close_h():
    return icon_win_close(1.8)

def icon_box():
    """A square with nothing in it - a box that is not ticked. This is the other half
    of icon_checkbox, and the pair is why neither is drawn at runtime: the frame is the
    same frame, so the tick is the only thing that moves."""
    return [frame(1, 1, 14, 14, 1)]

def icon_checkbox():
    return [frame(1, 1, 14, 14, 1),
            poly([(3, 8), (6.6, 11.4), (12.6, 3.6), (11, 2.2), (6.6, 8.6), (4.6, 6.4)])]

def icon_radio():
    return ring(8, 8, 6.0, 1.4, 44) + [disc(8, 8, 3.0, seg=28)]

def icon_drag_handle():
    return [rect(2, 2, 2, 2), rect(12, 2, 2, 2), rect(2, 7, 2, 2),
            rect(12, 7, 2, 2), rect(2, 12, 2, 2), rect(12, 12, 2, 2)]

# ------------------------------------------------- the product mark (logo) --
# The two-tone lid cylinder, user-approved: database cylinder, accent-blue body,
# lighter lid on top, a dark negative-space band arc across the body and a white
# prompt chevron. One object, so the three-element rule is about the parts, not
# the count: the atlas stores it as two cells (body + lid) so the renderer can
# tint the lid lighter; the band arc is a HOLE in the body cell - negative space
# the renderer's backdrop shows through - while the full-colour picture fills it
# (dark band, white chevron). logo_band / logo_chev / logo_lid each return one
# Shape; icon_logo / icon_logo_lid / icon_logo_prompt are what the sheet draws.
# The full-colour picture's geometry is the tile's (below), not these cells'.

_LOGO_ELL_CY, _LOGO_ELL_RX, _LOGO_ELL_RY = 4.6, 5.0, 2.4   # top ellipse
_LOGO_SEAM = 5.0          # lid/body split: a straight line just under the ellipse
_LOGO_BOT_CY, _LOGO_BOT_RY = 11.5, 2.3   # bottom half-ellipse

def _logo_arc_top(seg=28):
    """The top ellipse's upper half, left extreme to right extreme."""
    import math
    return [(8 + _LOGO_ELL_RX * math.cos(math.radians(180.0 - 180.0 * i / seg)),
             _LOGO_ELL_CY - _LOGO_ELL_RY * math.sin(math.radians(180.0 * i / seg)))
            for i in range(seg + 1)]

def _logo_arc_bot(rx, yc, ry, seg=28):
    """An ellipse's lower half, left extreme to right extreme (dips at the centre)."""
    import math
    return [(8 + rx * math.cos(math.radians(180.0 * i / seg)),
             yc + ry * math.sin(math.radians(180.0 * i / seg)))
            for i in range(seg + 1)]

def logo_lid():
    """The lid cell: the top ellipse plus its skirt down to the seam line."""
    return [poly([(2, _LOGO_SEAM)] + _logo_arc_top() + [(14, _LOGO_SEAM)])]

def logo_band():
    """The negative-space band arc: one shallow dip across the body, cut edge to
    edge. Both boundaries are the same arc 1 px apart, and the ends run past the
    silhouette's sides so the hole reaches the edge without touching it - a hole
    whose contour ended ON the side would put even-odd samples in doubt."""
    import math
    def arc(yc, ry):
        return [(8 + 6.0 * math.cos(math.radians(180.0 * i / 24)),
                 yc + ry * math.sin(math.radians(180.0 * i / 24)))
                for i in range(25)]
    top = arc(6.7, 1.95)           # dips 7.75 at the sides, 8.65 at the centre
    bot = arc(7.6, 1.95)           # the same arc 0.9 px lower
    return [poly(top + bot[::-1])]

def logo_chev():
    """The prompt chevron, a hole in the body cell: the set's V-band remapped onto
    the reference tile's measured box (x 4.7..10.9, y 5.5..10.2) - wide and shallow,
    where the stock helper's 1:1 arms would be a narrow spike at this size."""
    sh = chevron(0, 0, True, 2.0, 1.6)[0]
    pts = sh.contours[0]
    xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    return [Shape([[(4.7 + (x - x0) / (x1 - x0) * 6.2,
                     5.5 + (y - y0) / (y1 - y0) * 4.7) for (x, y) in pts]])]

def icon_logo():
    """The body cell: the cylinder below the seam with only the band arc cut out
    as a hole (one polygon, one inner contour). The chevron is NOT a hole any
    more: the white prompt layer (SPR_LOGO_PROMPT) is drawn over this cell, so
    the in-app mark carries white chevron ink exactly like the .ico; the band
    gap stays a hole."""
    sil = [(2, _LOGO_SEAM), (14, _LOGO_SEAM)] + \
          _logo_arc_bot(_LOGO_ELL_RX, _LOGO_BOT_CY, _LOGO_BOT_RY)[::-1]
    return outline(sil, logo_band()[0].contours[0])

def icon_logo_lid():
    """The lid cell: the top ellipse plus its skirt, on its own so the renderer
    can tint it lighter than the body."""
    return logo_lid()

def icon_logo_console():
    """The old product mark, pre-cylinder, kept as its own cell: a console with
    a prompt in it. The bezel is one polygon with an inner contour, so the
    screen is a hole rather than a second filled block. The explorer tree's
    connection roots and the drag chip draw this one."""
    return outline(rrect_pts(1, 2, 14, 12, 2.0), rrect_pts(2.6, 3.6, 10.8, 8.8, 1.0)) + \
        chevron(7.0, 8, True, 3.0, 2.1) + [rect(10.0, 6.4, 1.8, 3.4)]

def icon_logo_prompt():
    """The prompt chevron as solid ink - the mark's third layer, drawn white
    over the body cell so the chevron reads as ink in-app the same way it does
    in the .ico, instead of as a hole the backdrop shows through."""
    return logo_chev()

# ------------------------------------------------- the full-colour mark ----
# The .ico and the titlebar cell wear the mark in full colour: the atlas
# stores coverage and the renderer tints it, but a static resource and the
# titlebar's fixed hues cannot, so the picture is composited here once and
# both consumers read these numbers. The palette is the reference tile's own
# (and the theme's: LOGO_BODY is th_accent, LOGO_LID is th_logo_lid); the
# geometry is the tile's too - see below.

LOGO_BODY = (0, 122, 204)
LOGO_LID  = (64, 164, 224)
LOGO_BAND = (30, 30, 30)
LOGO_CHEV = (240, 240, 240)

# ------------------------------------------------- the sheet-3 tile mark ----
# The approved design: the "two-tone lid" tile of the icon sheet, ported as
# parametric contours in the tile's own 256-space and rasterised directly at
# whatever size the ladder asks for. The sheet's 16-grid logo cells above keep
# their own geometry (the dialog and tree's sprite stack reads those); this is
# the full-colour picture's source - one design, mkico.py's ladder and
# write_logos' rasters both read it.
#
# INK-FILL MAPPING: the tile's margins are not the design. The four layers'
# ink spans [64, 52, 192, 200] of the 256 cell - 128 wide, 148 tall - so
# scaling the whole cell put a ~12x14 px mark inside a 24 px canvas: the user
# saw a small 16-ish icon in the titlebar slot. Windows/icon convention is
# that the glyph FILLS the canvas, so what scales to the output is the ink
# box: its long side to n-2 px (a 1 px margin each side is what
# antialiasing spends), centred on both axes, the tile's own proportions
# kept (128x148 -> ~19x22 at 24). Measured from the contours, not hardcoded.
#
# cyl_two_tone, in the tile's paint order (256-space):
#   lid:     ellipse [64, 52, 192, 108] - centre (128, 80), rx 64, ry 28.
#            The body rectangle starts at the ellipse's centre line, so the
#            visible lid is its upper half and the seam that chord.
#   body:    rectangle [64, 80, 192, 172] plus ellipse [64, 144, 192, 200]
#            - centre (128, 172), rx 64, ry 28. The rectangle's top edge is
#            the lid's chord and its bottom edge the bottom ellipse's
#            diameter, so the silhouette is one contour: seam chord, sides,
#            bottom arc.
#   band:    arc [64, 100, 192, 148], angles 0..180, width 10 - the lower
#            half of the annulus between centre (128, 124) rx 64 ry 24 and
#            rx 54 ry 14 (the tile draws the stroke inward from the bounding
#            ellipse), ends cut radially at y = 124, edge to edge of the
#            silhouette.
#   chevron: the tile's chevron(128, 126, s=24, w=14): the polyline
#            (116,102)-(140,126)-(116,150) stroked 14 with a round joint,
#            plus a radius-7 dot on every vertex - the Minkowski sum of the
#            polyline with a radius-7 disc, one contour: an offset line each
#            side of both arms, the cap and joint arcs, and one reflex inner
#            corner at (130.1, 126) where the arms' inner offsets meet.
def _tellipse(cx, cy, rx, ry, a0, a1, seg):
    """Points along an ellipse between two angles, degrees. y grows down, so
    increasing angle runs clockwise on screen: 0..180 is the lower half."""
    import math
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / seg)),
             cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / seg)))
            for i in range(seg + 1)]

def tile_shapes():
    """The mark's four layers as contours in 256-space, in the tile's paint
    order: body silhouette, lid, band, chevron. Each is one simple closed
    contour, which is what the even-odd sampler fills as drawn."""
    import math
    E = 96                        # segments per half turn on the big ellipses
    s = 0.7071067811865475        # the chevron's arms run at 45 degrees
    r = 7.0                       # its stroke is 14 wide: half of it is r
    ax, ay = 116.0, 102.0         # the tile's chevron vertices ...
    bx, by = 140.0, 126.0
    cx, cy = 116.0, 150.0
    CAP, JOINT = 32, 16           # arc sampling on the chevron's caps/joint

    # body: seam chord (64,80)-(192,80), right side down to (192,172), the
    # bottom half-ellipse; the closing edge is the left side back up.
    sil = [(64.0, 80.0), (192.0, 80.0), (192.0, 172.0)] + \
          _tellipse(128, 172, 64, 28, 0, 180, E)[1:]
    # lid: the top ellipse's upper half; the closing edge is the seam chord.
    lid = _tellipse(128, 80, 64, 28, 180, 360, E)
    # band: outer lower arc (192,124)->(64,124), radial cut to the inner
    # ellipse, inner lower arc back; the closing edge is the far radial cut.
    band = _tellipse(128, 124, 64, 24, 0, 180, E) + \
           _tellipse(128, 124, 54, 14, 180, 0, E)
    # chevron: cap at A (135..315 through the far tip), the upper arm's
    # outer offset, the joint arc at B (315..405 through the right), the
    # lower arm's outer offset, the cap at C (45..225 through its tip), the
    # inner offset back to the reflex corner, which closes to the cap at A.
    def arc(pxp, pyp, a0, a1, seg):
        return [(pxp + r * math.cos(math.radians(a0 + (a1 - a0) * i / seg)),
                 pyp + r * math.sin(math.radians(a0 + (a1 - a0) * i / seg)))
                for i in range(seg + 1)]
    # the inner corner: the upper arm's inner offset (through A + r*n_inner,
    # direction (s,s)) meets the lower arm's inner offset on the y = 126 axis
    ix = (ax - r * s) + (by - (ay + r * s))
    chev = arc(ax, ay, 135, 315, CAP) + \
           [(bx + r * s, by - r * s)] + \
           arc(bx, by, 315, 405, JOINT)[1:] + \
           [(cx + r * s, cy + r * s)] + \
           arc(cx, cy, 45, 225, CAP)[1:] + \
           [(ix, by)]
    return [poly(sil), poly(lid), poly(band), poly(chev)]

def _tile_ink_box():
    """The design's ink bounding box in the tile's own 256-space, measured
    from the contours: [64, 52, 192, 200] - 128 wide, 148 tall.

    The tile's margins are NOT the design: they are the reference sheet's
    padding around the picture. Scaling the whole 256 cell onto the canvas
    paid them twice - the ink filled barely half the cell's width and just
    over half its height, so at 24 px the mark was a ~12x14 px picture in a
    24 px slot, the "16x16 inside a 24" complaint. The ink box is what maps
    to the output instead: long side to n-2, centred, aspect preserved.
    Measured from the contours so a design change re-fits itself."""
    xs, ys = [], []
    for sh in tile_shapes():
        for c in sh.contours:
            for (x, y) in c:
                xs.append(x)
                ys.append(y)
    return min(xs), min(ys), max(xs), max(ys)

def _tile_coverage(n):
    """Coverage of the four tile layers at n x n: the tile's picture, ink box
    mapped to the canvas (see _tile_ink_box), SS x SS samples per pixel - the
    sheet's own density, so every size of the ladder is the same picture
    with more pixels, rasterised directly from the 256-space contours at its
    own size (no resampling between sizes).

    The sheet's sampler casts a ray per sample; at tile sizes that is millions
    of ray tests for one picture. Same rule, shared work: each sample row's
    crossings with a contour are sorted once and the even-odd spans filled
    between them - a sample is inside when a ray to its right crosses an odd
    number of edges, exactly coverage.one()'s rule, at the same sample
    positions."""
    import math
    ss = SS
    x0, y0, x1, y1 = _tile_ink_box()
    iw, ih = x1 - x0, y1 - y0
    k = (n - 2) / max(iw, ih)           # the ink's long side fills n-2 px
    ox = (n - iw * k) / 2.0 - x0 * k    # centred on both axes, aspect kept
    oy = (n - ih * k) / 2.0 - y0 * k
    grids = []
    for sh in tile_shapes():
        cs = [[(x * k + ox, y * k + oy) for (x, y) in c] for c in sh.contours]
        acc = [[0] * (n * ss) for _ in range(n * ss)]
        ns = n * ss
        for sy in range(ns):
            y = (sy + 0.5) / ss
            xs = []
            for c in cs:
                m = len(c)
                for i in range(m):
                    axx, ayy = c[i]
                    bxx, byy = c[(i + 1) % m]
                    if (ayy > y) != (byy > y):
                        xs.append(axx + (y - ayy) / (byy - ayy) * (bxx - axx))
            xs.sort()
            row = acc[sy]
            for j in range(0, len(xs) - 1, 2):
                i0 = int(math.ceil(xs[j] * ss - 0.5))
                i1 = int(math.ceil(xs[j + 1] * ss - 0.5))
                if i0 < 0: i0 = 0
                if i1 > ns: i1 = ns
                for sx in range(i0, i1):
                    row[sx] += 1
        grid = [[0.0] * n for _ in range(n)]
        inv = 1.0 / (ss * ss)
        for py in range(n):
            rows = acc[py * ss:py * ss + ss]
            grow = grid[py]
            for px in range(n):
                b0 = px * ss
                tot = 0
                for arow in rows:
                    tot += sum(arow[b0:b0 + ss])
                grow[px] = tot * inv
        grids.append(grid)
    return grids

def logo_composite(n):
    """RGBA rows: the tile's four layers source-overed onto transparency, in
    the tile's paint order and its own colours.

    Straight alpha, the form the .ico writes. The titlebar's cell is the same
    picture premultiplied (logo_premul) for the renderer's PREMUL blend."""
    sil, lid, band, chev = _tile_coverage(n)
    rows = []
    for y in range(n):
        row = []
        for x in range(n):
            r = g = b = 0.0
            a = 0.0
            for col, cov in ((LOGO_BODY, sil), (LOGO_LID, lid),
                             (LOGO_BAND, band), (LOGO_CHEV, chev)):
                ca = cov[y][x]
                if ca:
                    r = col[0] * ca + r * (1 - ca)
                    g = col[1] * ca + g * (1 - ca)
                    b = col[2] * ca + b * (1 - ca)
                    a = ca + a * (1 - ca)
            ai = int(round(a * 255))
            row.append((int(round(r)), int(round(g)), int(round(b)), ai)
                       if ai else (0, 0, 0, 0))
        rows.append(row)
    return rows

def logo_premul(rows):
    """The same picture premultiplied (rgb * a), for a texel the shader
    multiplies by a white vertex colour and composites with (ONE, 1-SRC_ALPHA):
    premultiplied is the form that composites exactly."""
    out = []
    for row in rows:
        orow = []
        for (r, g, b, a) in row:
            if not a:
                orow.append((0, 0, 0, 0))
            else:
                orow.append((int(round(r * a / 255.0)),
                             int(round(g * a / 255.0)),
                             int(round(b * a / 255.0)), a))
        out.append(orow)
    return out

def png_bytes(n, rgba):
    """A minimal 8bpp RGBA PNG (no filtering)."""
    raw = b""
    for row in rgba:
        raw += b"\x00" + b"".join(struct.pack("4B", *px) for px in row)
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9))
            + chunk(b"IEND", b""))

def write_logos(dirpath):
    """The titlebar's two cells: the mark composited at 24 px - the size the
    titlebar draws it in logical units, 1:1 on a 1x display - and at 48 px for
    the 1.5x+ displays that minify it back down, the same bargain the sheet
    makes with its 2x raster. Premultiplied, one cell each, its own texture:
    the sheet's cells are coverage and uniform in size, and this mark is
    neither."""
    import os
    for sz in (24, 48):
        path = os.path.join(dirpath, "logo%d.png" % sz)
        open(path, "wb").write(png_bytes(sz, logo_premul(logo_composite(sz))))
        print("wrote %s (%dx%d premultiplied RGBA)" % (path, sz, sz))

def icon_open():
    """A page with lines on it and an arrow pointing into it: "read this file".
    The page is the same keyline as newquery's so the two read as the same class
    of object, and the arrow is solid because a 1 px keyline arrow at 16 px is
    four lines of ink in eight pixels."""
    return doc() + [rect(4, 5, 6, 1), rect(4, 7, 6, 1),
                    rect(7, 10, 6, 2),
                    poly([(7, 8), (7, 14), (4, 11)])]

def icon_find():
    return ring(7, 7, 5.2, 1.5, 36) + [poly([(10.4, 10.4), (13.4, 13.4),
                                             (11.9, 14.9), (8.9, 11.9)])]

def icon_comment():
    """An *outlined* bubble with two lines in it. messages is the same bubble solid;
    a solid bubble with same-colour bars laid on top is just a solid bubble, which is
    what this was - pixel-for-pixel identical to messages."""
    return outline([(1, 2), (15, 2), (15, 12), (8, 12), (5, 15), (5, 12), (1, 12)],
                   [(2.2, 3.2), (13.8, 3.2), (13.8, 10.8), (8.8, 10.8), (6.2, 12.8),
                    (6.2, 10.8), (2.2, 10.8)]) + [rect(4, 5, 8, 1), rect(4, 7.5, 5, 1)]

def icon_undo():
    """A left arrow with a foot. A circular arrow at 16 px reads as a broken circle,
    which is what refresh already is - and one glyph may not be a variant of another."""
    return [poly([(1, 8), (6.6, 3.8), (6.6, 12.2)]), rect(6, 7.3, 6, 1.4),
            rect(11, 7.3, 1.4, 5.5)]

def icon_redo():
    return [poly([(15, 8), (9.4, 3.8), (9.4, 12.2)]), rect(4, 7.3, 6, 1.4),
            rect(2.6, 7.3, 1.4, 5.5)]

def icon_cut():
    return (ring(4.5, 11.5, 2.6, 1.3, 26) + ring(11.5, 11.5, 2.6, 1.3, 26) +
            [poly([(6.2, 9.6), (12, 1.6), (13.2, 2.4), (7.4, 10.4)]),
             poly([(9.8, 9.6), (4, 2.4), (5.2, 1.6), (10.6, 10.4)])])

def icon_copy():
    return [frame(1, 4, 10, 10, 1.4), poly([(4, 1), (14, 1), (14, 13), (12.6, 13),
                                            (12.6, 2.4), (4, 2.4)])]

def icon_paste():
    return [frame(2, 3, 12, 11, 1), rect(4, 1, 8, 2.5), rect(4, 7, 8, 1),
            rect(4, 9, 8, 1), rect(4, 11, 5, 1)]

def icon_selectall():
    return [rect(1, 1, 2, 2), rect(13, 1, 2, 2), rect(1, 13, 2, 2), rect(13, 13, 2, 2),
            frame(3, 3, 10, 10, 1)]

def icon_help_unused():
    return []

def icon_viewdata():
    """An eye: the almond is one polygon with its inside cut out as a hole, and the
    pupil a disc standing in the open. The set's other marks for looking are a
    framed window (view) and a magnifier (find); the eye is the one that says
    *the rows* - what the button on a table row writes a query for. The pupil is
    a separate polygon on purpose: inside the almond's hole the union adds it,
    where a pupil painted over a filled almond would simply disappear."""
    return outline([(1.2, 8), (4.6, 4.6), (8, 3.4), (11.4, 4.6), (14.8, 8),
                    (11.4, 11.4), (8, 12.6), (4.6, 11.4)],
                   [(2.6, 8), (5.2, 5.9), (8, 5.0), (10.8, 5.9), (13.4, 8),
                    (10.8, 10.1), (8, 11.0), (5.2, 10.1)]) + \
        [disc(8, 8, 2.1, seg=28)]

def icon_options():
    """A gear: the ring and its hole read as one mark, and eight teeth stand on
    the ring at the compass points and the diagonals. The set's other marks for
    configuring are a framed window (view) and a magnifier (find); the gear is
    the one that says *the program's own settings* - what the Options dialog
    opens. The teeth are separate solids standing on the ring: inside the ring's
    hole the union would simply leave the hole open, which is what the mark
    wants anyway."""
    import math
    teeth = []
    for k in range(8):
        ang = math.pi * k / 4.0
        ca, sa = math.cos(ang), math.sin(ang)
        px, py = -sa, ca
        r0, r1, w = 4.2, 7.0, 1.1
        teeth.append(poly([(8 + ca * r0 + px * w, 8 + sa * r0 + py * w),
                           (8 + ca * r1 + px * w, 8 + sa * r1 + py * w),
                           (8 + ca * r1 - px * w, 8 + sa * r1 - py * w),
                           (8 + ca * r0 - px * w, 8 + sa * r0 - py * w)]))
    return teeth + [disc(8, 8, 2.2, seg=32, ro=4.8)]

ICONS = [
    ("execute", icon_execute), ("newquery", icon_newquery), ("connect", icon_connect),
    ("disconnect", icon_disconnect), ("save", icon_save), ("results", icon_results),
    ("messages", icon_messages), ("refresh", icon_refresh),
    ("database", icon_database), ("table", icon_table), ("view", icon_view),
    ("column", icon_column), ("key", icon_key), ("index", icon_index),
    ("procedure", icon_procedure), ("function", icon_function),
    ("chevron-right", icon_chevron_right), ("chevron-down", icon_chevron_down),
    ("folder", lambda: icon_folder(True)), ("folder-open", lambda: icon_folder(False)),
    ("filter", icon_filter), ("close-x", icon_close), ("check", icon_check),
    ("sort-asc", lambda: icon_sort(True)),
    ("sort-desc", lambda: icon_sort(False)), ("error", icon_error),
    ("warning", icon_warning), ("info", icon_info), ("stop", icon_stop),
    ("script", icon_script), ("timeline", icon_timeline), ("capture", icon_capture),
    ("win-minimize", icon_minimize), ("win-maximize", icon_maximize),
    ("win-restore", icon_restore), ("win-close", icon_win_close),
    ("checkbox", icon_checkbox), ("radio", icon_radio),
    ("drag-handle", icon_drag_handle), ("logo", icon_logo),
    ("logo-lid", icon_logo_lid),
    ("logo-console", icon_logo_console), ("logo-prompt", icon_logo_prompt),
    ("find", icon_find), ("comment", icon_comment),
    ("undo", icon_undo), ("redo", icon_redo), ("cut", icon_cut), ("copy", icon_copy),
    ("paste", icon_paste), ("selectall", icon_selectall), ("help", icon_help),
    ("open", icon_open), ("box", icon_box),
    ("viewdata", icon_viewdata),
    # the window buttons' hover variants - same glyphs at 1.5x stroke, drawn
    # while the pointer is on the button (see icon_minimize_h above)
    ("win-minimize-h", icon_minimize_h), ("win-maximize-h", icon_maximize_h),
    ("win-restore-h", icon_restore_h), ("win-close-h", icon_win_close_h),
    # the Options dialog's own button: the gear, last so the sheet's cells keep
    # the order the sprite enum declares (see ng_res.h)
    ("options", icon_options),
]


def main(out="res/icon16.png", report=False, cell=16):
    global W, H
    W = H = cell
    k = cell / 16.0
    cells = []
    for name, fn in ICONS:
        cov = coverage(fn() if k == 1.0 else scaled(fn(), k))
        cells.append((name, cov))
    # premultiplied coverage: rgb = a = coverage
    raw = bytearray()
    stats = []
    for (name, cov) in cells:
        buf = [[0] * W for _ in range(H)]
        ink = part = 0
        for y in range(H):
            for x in range(W):
                v = max(0, min(255, int(round(cov[y][x] * 255))))
                buf[y][x] = v
                if v:
                    ink += 1
                if 24 < v < 231:
                    part += 1
        xs = [x for x in range(W) for y in range(H) if buf[y][x]]
        ys = [y for y in range(H) for x in range(W) if buf[y][x]]
        bw, bh = (max(xs) - min(xs) + 1, max(ys) - min(ys) + 1) if xs else (0, 0)
        stats.append((name, ink, part, bw, bh,
                      min(min(xs), (W - 1) - max(xs)), min(min(ys), (H - 1) - max(ys))))
        for y in range(H):
            raw.append(0)
            for x in range(W):
                v = buf[y][x]
                raw += bytes((v, v, v, v))
    # rows of the sheet are the cells in order
    rows = []
    for ry in range(ROWS):
        row = bytearray()
        for y in range(H):
            row.append(0)                            # filter byte: none
            for cx in range(COLS):
                cd = cells[ry * COLS + cx][1] if ry * COLS + cx < len(cells) else None
                for x in range(W):
                    v = max(0, min(255, int(round(cd[y][x] * 255)))) if cd else 0
                    row += bytes((v, v, v, v))
        rows.append(bytes(row))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    png = b"\x89PNG\r\n\x1a\n"
    # the sheet size follows the cell size; SHEET_W/SHEET_H are the 16 px defaults
    sw, sh = COLS * cell, ROWS * cell
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", sw, sh, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
    png += chunk(b"IEND", b"")
    open(out, "wb").write(png)

    if report:
        print("%-14s %5s %6s %6s %8s %6s" %
              ("icon", "ink", "AA px", "AA %", "ink box", "pad"))
        for (name, ink, part, bw, bh, px, py) in stats:
            print("%-14s %5d %6d %5.1f%%  %2dx%-2d   %d" %
                  (name, ink, part, 100.0 * part / max(1, ink), bw, bh, min(px, py)))
        tot = sum(s[1] for s in stats), sum(s[2] for s in stats)
        print("total ink %d px, %d partially covered (%.1f%% of ink)" %
              (tot[0], tot[1], 100.0 * tot[1] / max(1, tot[0])))
        # how much of the cell the set actually uses, and whether any glyph has
        # eaten into the margin it needs for antialiasing
        long_ = sorted(max(s[3], s[4]) for s in stats)
        med = long_[len(long_) // 2]
        over = [(s[0], s[5], s[6]) for s in stats if min(s[5], s[6]) < cell // 16]
        print("median long side %d px = %.1f%% of the cell; smallest %d, largest %d"
              % (med, 100.0 * med / cell, long_[0], long_[-1]))
        if over:
            print("inside the margin: " + ", ".join(
                "%s(pad %d/%d)" % o for o in over))
    print("wrote %s %dx%d, %d icons" % (out, sw, sh, len(ICONS)))


if __name__ == "__main__":
    args = sys.argv[1:]
    logos = [a.split("=", 1)[1] for a in args if a.startswith("--logos=")]
    if logos:
        write_logos(logos[0])
    else:
        out = [a for a in args if not a.startswith("--")]
        cell = 16
        for a in args:
            if a.startswith("--cell="):
                cell = int(a.split("=")[1])
        main(out[0] if out else "res/icon16.png", report="--report" in args, cell=cell)
