#!/usr/bin/env python3
"""Name the rectangles of a screenshot by asking the application where they are.

contrast.py needs to know which box belongs to which surface. Hand-written
rectangles were the tool's first lie: two of them sat in the wrong surface and
reported a ratio of 1.00 for a boundary that does not exist. This asks the app:
it replays the session script up to a named shot, then runs the same `layout`,
`dump` and `grid` commands the session uses, and derives every box from the
geometry the application actually painted.

  python3 tools/regions.py build/linux-x64/shots/03-results.png [out.json]
      [--script test/scripts/session.script] [--binary build/linux-x64/headless]
      [--shot 03-results] [--seedconn test/conn/connections.ini]

The replay always runs with SQLO_CONFIG_DIR pointing at a folder of its own, and
--seedconn puts a fixture in it: the connect dialog draws a list of saved
connections, and a run that read this machine's real ones would grade the text of
rows that are not in the recorded shot.

The output records the shot it belongs to (name, window size and script line)
next to each rectangle and the expression it came from, so a rectangle cannot
be quietly reused against a different layout: contrast.py refuses a mismatch.
"""
import json, os, re, shutil, subprocess, sys

# A box is an expression over the geometry the app reported.
#   N  node id -> (x, y, w, h)          from `layout`
#   S  scalar                            from `dump` (JSON) and `grid` (text)
#   C  a compile-time metric from libs/engine/ng_config.h, read from the source
EXPR = {
    # chrome: panels painted with one solid colour, so any interior point reads
    # the surface. Sample away from the labels, buttons and rules each one lays out.
    # Inset only far enough to miss the rules and the buttons at the ends: a box
    # clipped short of the glyph bottoms measures the tops of antialiased letters
    # and reports the label as faint. 13 px text in a 24 px bar leaves 3 px above
    # and below, so 2 px of inset on each side is the ceiling, not a preference.
    'menubar':       "inset(N['menubar'], 12, 2, -12, -2)",
    'toolbar':       "inset(N['toolbar'], 12, 2, -12, -2)",
    'statusbar':     "inset(N['statusbar'], 12, 2, -12, -2)",
    # the tab strip is not one colour: the tab bodies, the strip showing after
    # them, the 3px band above where the tabs start, and a 1px rule at its foot.
    'tab-strip':     "at(N['tabs'], 4, 2, -4, -2)",
    'tab-rule-top':  "at(N['tabs'], 4, 0, -4, 1)",
    'tab-rule':      "at(N['tabs'], 4, S['tabbarH'] - 1, -4, 1)",
    # the editor: gutter, the rule between them, and the text area. The gutter
    # width comes from the editor itself (digits x advance + padding), not a guess.
    'gutter':        "at(N['editor'], 2, 8, S['gutterW'] - 4, -8)",
    'gutter-rule':   "at(N['editor'], S['gutterW'], 8, 1, -8)",
    'editor':        "editor_text(N['editor'], S['gutterW'], S['edBar'])",
    'split-v':       "inset(N['split.v'], 0, 4, -2, -4)",
    'explorer':      "inset(N['explorer'], 12, 4, -12, -6)",
    # the grid: the header band (a gradient, so its top and bottom are named
    # apart), the rule under it, and body rows of each parity that are not
    # scrolled away. None of these reach into the row-number column.
    'res-header':    "at(N['results'], S['gutter'] + 4, 1, -4, S['gridHeadH'] - 4)",
    'res-head-top':  "at(N['results'], S['gutter'] + 4, 0, -4, 2)",
    'res-head-bot':  "at(N['results'], S['gutter'] + 4, S['gridHeadH'] - 3, -4, 2)",
    'res-rule':      "at(N['results'], S['gutter'], S['gridHeadH'] - 1, -4, 1)",
    'res-row-a':     "grid_row(N['results'], S['gridHeadH'], S['gridRowH'], S['gridScrollY'], 0, S['gutter'], -4)",
    'res-row-b':     "grid_row(N['results'], S['gridHeadH'], S['gridRowH'], S['gridScrollY'], 1, S['gutter'], -4)",
    'res-gutter':    "grid_row(N['results'], S['gridHeadH'], S['gridRowH'], S['gridScrollY'], 0, 2, S['gutter'] - 8)",
    'res-gutter-b':  "grid_row(N['results'], S['gridHeadH'], S['gridRowH'], S['gridScrollY'], 1, 2, S['gutter'] - 8)",
    # The path dialog. It is painted over the layout tree, so `layout` cannot name
    # any of it: these come from the rectangles the dialog itself reported in the
    # dump. Each sample is taken inside the fill and short of the glyphs, except
    # the ones named "- text", which are deliberately placed where the glyphs are
    # so the report can say out loud what those pixels cannot show.
    # The panel is not one flat colour: shaded top to bottom, so a patch of it is
    # named, not the whole margin, and a tall sample is not one colour - the
    # gradient crosses an LSB step every few rows and the tool rightly reports a
    # box "holding more than one surface". Both panel samples are bands, and they
    # sit in the 16 px right margin because the field and the offers reach to
    # pw-16 and would otherwise be sampled as if they were the panel. The row a
    # pointer holds open is compared with the panel at the same height, not
    # somewhere else along its gradient.
    'panel-box':       "at(S['mPanel'], S['mPanel'][2] - 13, 26, 10, 5)",
    'panel-at-row':    "at(S['mPanel'], S['mPanel'][2] - 13, S['mRows'][hot(S)][1] - S['mPanel'][1] + 4, 10, 5)",
    'path-field':      "inset(S['mField'], S['mField'][2] - 114, 4, -14, -4)",
    'path-field-text': "at(S['mField'], 6, 3, 120, S['mField'][3] - 6)",
    'path-offer':      "inset(S['mRows'][0], S['mRows'][0][2] - 114, 3, -14, -3)",
    'path-offer-hi':   "inset(S['mRows'][hot(S)], S['mRows'][hot(S)][2] - 114, 3, -14, -3)",
    'path-offer-hi-text': "at(S['mRows'][hot(S)], 6, 2, 260, S['mRows'][hot(S)][3] - 4)",
    'path-offer-text': "at(S['mRows'][0], 6, 2, 260, S['mRows'][0][3] - 4)",
    'path-reason-text':"at(S['mReason'], 0, 0, 150, S['mReason'][3])",
    # The Browse button on the file box's row: a control with a word on it, so the
    # same question as every other label - is the word legible on the surface it is
    # actually drawn on. The face is sampled at the button's right end, inside its
    # border, where no glyph reaches: that says what the control is filled with
    # against the panel it sits on. The button's own border is what makes it read as
    # a control here, so the fill is reported, not graded against a rule.
    'connect-browse':      "at(S['mBrowse'], S['mBrowse'][2] - 11, 3, 8, S['mBrowse'][3] - 6)",
    'connect-browse-text': "inset(S['mBrowse'], 6, 3, -7, -3)",
    # The row of tabs one batch's answers are switched with. The one that is drawn
    # has a fill of its own (th_tab_active); the one that is not is transparent, so
    # its surface is the panel behind it. Both are sampled short of the glyphs, and
    # the text samples sit where the label is, so the report can say what those
    # pixels do and do not show. Invisible nodes get no room in the layout, which is
    # how this row disappears from a layout that has only one answer - and why the
    # tool skips it there instead of inventing a rectangle.
    'settab-active':      "inset(N['settab.0'], 6, 3, -6, -3)",
    'settab-active-text': "at(N['settab.0'], 4, 2, 60, N['settab.0'][3] - 4)",
    'settab-idle':        "inset(N['settab.1'], 6, N['settab.1'][3] - 6, -6, -3)",
    'settab-idle-text':   "at(N['settab.1'], 4, 2, 60, N['settab.1'][3] - 4)",
    'settab-info-text':   "at(N['settab.info'], 0, 2, 200, N['settab.info'][3] - 4)",
}


def read_metrics(config_path):
    """SQLO_* layout numbers, read from the header that defines them."""
    m = {}
    for line in open(config_path):
        mt = re.match(r'\s*#define\s+(SQLO_\w+)\s+(\d+)\b', line)
        if mt: m[mt.group(1)] = int(mt.group(2))
    return m


def run_headless(binary, script_path, shot, seedconn=None, rundir=None):
    """Replay the session up to `shot`, then ask for its geometry.

    The replay runs in a folder of its own, under build/, named after the json it
    is producing. Two reasons, and both are about what the run leaves behind:

    The scripts name their scratch by relative path - conndb/, files/, args/ - so
    a replay run in the repository root writes those folders into the repository,
    and two replays running at the same time (make -j runs the three contrast
    passes concurrently) read each other's databases and each other's screenshots.
    The folder is emptied first for the same reason: a replay that found a
    database from an earlier pass is not testing the connect dialog's refusal.

    The replay also gets its own empty folder for saved connections. Without that
    the run reads whoever owns this machine's connections, and a screenshot of the
    connect dialog would show their servers - and the tool would grade the
    contrast of text that is not in the recorded shot at all."""
    lines = open(script_path).read().splitlines()
    prefix, found = [], -1
    for i, ln in enumerate(lines):
        s = ln.strip()
        if s == 'shot ' + shot:
            prefix.append(ln); found = i; break
        prefix.append(ln)
    if found < 0: sys.exit('shot "%s" is not in %s' % (shot, script_path))
    prefix += ['layout', 'dump', 'grid']
    rundir = rundir or 'build/regions-run'
    shutil.rmtree(rundir, ignore_errors=True)
    os.makedirs(rundir)
    with open(os.path.join(rundir, 'replay.script'), 'w') as f:
        f.write('\n'.join(prefix) + '\n')
    cfg = os.path.join(rundir, 'conncfg')
    os.makedirs(cfg)
    if seedconn: shutil.copy(seedconn, os.path.join(cfg, 'connections.ini'))
    env = dict(os.environ, SQLO_CONFIG_DIR='conncfg')
    # absolute because the run's working directory is the replay's own folder: a
    # relative binary would not exist from there
    out = subprocess.run(
        ['xvfb-run', '-a', '-s', '-screen 0 1280x800x24', os.path.abspath(binary),
         '--script', 'replay.script', '--out', 'shots'],
        capture_output=True, text=True, env=env, cwd=rundir)
    if out.returncode != 0:
        sys.exit('headless failed (%d):\n%s\n%s' % (out.returncode, out.stdout[-2000:], out.stderr[-2000:]))
    return out.stdout, found + 1


NODE_RE = re.compile(r'node id=(\S+) kind=\d+ \[(-?\d+),(-?\d+) (-?\d+)x(-?\d+)\]')
GRID_RE = re.compile(r'gutter (\d+)px\s+headH (\d+)px\s+rowH (\d+)px\s+'
                     r'pane \[(-?\d+),(-?\d+) (\d+)x(\d+)\] scrollX=(-?\d+) scrollY=(-?\d+)')


def parse(text):
    nodes, scalars, grid = {}, {}, None
    for ln in text.splitlines():
        for mt in NODE_RE.finditer(ln):
            nodes[mt.group(1)] = tuple(int(v) for v in mt.groups()[1:])
        s = ln.strip()
        if s.startswith('{') and '"gutterW"' in s:
            try: scalars.update(json.loads(s))
            except ValueError: pass
        mt = GRID_RE.search(ln)
        if mt:
            g, hh, rh, gx, gy, gw, gh, sx, sy = (int(v) for v in mt.groups())
            grid = dict(gutter=g, gridHeadH=hh, gridRowH=rh, gridScrollX=sx, gridScrollY=sy)
            nodes.setdefault('results', (gx, gy, gw, gh))
    if not nodes: sys.exit('the layout dump had no nodes - is the binary a headless build?')
    if grid is None: sys.exit('the grid geometry dump is missing - does this shot have a result set?')
    scalars.update(grid)
    return nodes, scalars


def inset(b, dx0, dy0, dx1, dy1):
    """The node's rectangle inset on all four sides. Negative insets are
    measured inwards from the far edge, so the sample stays inside the surface
    however the window is sized."""
    x, y, w, h = b
    return [x + dx0, y + dy0, x + w + dx1, y + h + dy1]


def at(b, dx, dy, w, h):
    """A rectangle inside the node at an offset, with a size. A size taken from
    the far edge is negative (inwards); a literal size like 1px is positive."""
    x, y, nodeW, nodeH = b
    x0, y0 = x + dx, y + dy
    x1 = x0 + nodeW + w if w < 0 else x0 + w
    y1 = y0 + nodeH + h if h < 0 else y0 + h
    return [x0, y0, x1, y1]


def editor_text(b, gw, edbar):
    """The editor's text area, up to the vertical bar's track when the bar is on
    (edBar = [on, horiz, len, t0, tl, x, y], so index 5 is the track's x)."""
    x, y, w, h = b
    right = edbar[5] if edbar[0] else x + w
    return [x + gw + 12, y + 8, right - 2, y + h - 10]


def hot(S):
    # which offer the pointer is holding open, as the application reported it
    h = S.get('mHot', -1)
    if h < 0: raise KeyError('the pointer is not over an offer in this state')
    return h


def grid_row(b, hh, rh, sy, parity, x0off, x1off):
    """A row band one pitch tall at the first visible row of that parity, from
    x0off to x1off across the pane: the data cells, or the row-number column."""
    x, y, w, h = b
    first = (sy + (rh - 1)) // rh
    if (first % 2) != parity: first += 1
    ry = y + hh + (first * rh - sy)
    if ry + rh > y + h or ry < y: return None
    return [x + x0off, ry + 3, x + w + x1off, ry + rh - 3]


def host_triple():
    """The host triple, same detection as the Makefile: the defaults below
    point at build/<os>-<arch>/ where the session battery runs."""
    import platform
    system = platform.system().lower()
    osname = {"darwin": "macos", "windows": "win"}.get(system, system)
    machine = platform.machine().lower()
    arch = {"x86_64": "x64", "amd64": "x64", "aarch64": "arm64", "arm64": "arm64"}.get(machine, machine)
    return "%s-%s" % (osname, arch)


def main():
    args = [a for a in sys.argv[1:]]
    script, binary, config, shot, out = ('test/scripts/session.script',
                                         'build/%s/headless' % host_triple(),
                                         'libs/engine/ng_config.h', None, None)
    # a saved-connections fixture for the replay, when the shot is of that list
    seedconn = None
    positional, i = [], 0
    while i < len(args):
        a = args[i]
        if a == '--script': script, i = args[i + 1], i + 2
        elif a == '--binary': binary, i = args[i + 1], i + 2
        elif a == '--config': config, i = args[i + 1], i + 2
        elif a == '--shot': shot, i = args[i + 1], i + 2
        elif a == '--seedconn': seedconn, i = args[i + 1], i + 2
        else:
            positional.append(a); i += 1
    if len(positional) == 1:
        png_arg = positional[0]
        out = png_arg[:-4] + '.json' if png_arg.endswith('.png') else png_arg + '.json'
    elif len(positional) == 2: png_arg, out = positional
    else: sys.exit(__doc__)
    if shot is None: shot = os.path.basename(png_arg)[:-4]
    png = png_arg if png_arg.endswith('.png') else 'build/%s/shots/%s.png' % (host_triple(), shot)

    metrics = read_metrics(config)
    # one folder per pass, named after the json it writes: the three contrast
    # passes run concurrently under `make -j`, and each replay makes its own
    # conndb/, files/ and shots as it goes
    text, line = run_headless(binary, script, shot, seedconn,
                              rundir=re.sub(r'\.json$', '.run', out))
    nodes, S = parse(text)
    S.setdefault('nTab', 1)
    S['tabW'] = metrics.get('NG_TAB_W', 160)
    S['tabbarH'] = metrics.get('NG_TABBAR_H', 30)
    class Nodes(dict):
        def __getitem__(self, k):
            if k not in self:
                raise KeyError('no node "%s" in the layout (has: %s)'
                               % (k, ', '.join(sorted(self))))
            return dict.__getitem__(self, k)
    N = Nodes(nodes)

    def edbar_of(S):
        b = S.get('edBar')
        return b if isinstance(b, list) else [0, 0, 0, 0, 0, 0, 0]
    S['edBar'] = edbar_of(S)

    env = dict(inset=inset, at=at, editor_text=editor_text, hot=hot,
               grid_row=grid_row, N=N, S=S)
    regions, skipped = {}, []
    for name, ex in EXPR.items():
        try:
            box = eval(ex, {'__builtins__': {}}, env)
        except (KeyError, TypeError, IndexError) as e:
            skipped.append((name, None, 'cannot derive from this layout (%s)' % e))
            continue
        if not box or box[2] - box[0] < 1 or box[3] - box[1] < 1:
            skipped.append((name, box, 'no room in this layout for a sample at least 1x1'))
            continue
        regions[name] = dict(rect=box, expr=ex)

    # A dialog paints over the tree. A rectangle that names the editor may name
    # whatever the panel filled it with, so it is not a sample of the editor:
    # say that, rather than report a ratio for a surface that is not there.
    panel = S.get('mPanel')
    if panel:
        mine = ('panel-box', 'path-field', 'path-field-text', 'panel-at-row',
                'path-offer', 'path-offer-hi', 'path-offer-hi-text',
                'path-offer-text', 'path-reason-text',
                'connect-browse', 'connect-browse-text')
        for name in list(regions):
            if name in mine: continue
            b = regions[name]['rect']
            if (b[0] < panel[0] + panel[2] and b[2] > panel[0] and
                b[1] < panel[1] + panel[3] and b[3] > panel[1]):
                skipped.append((name, b, 'the open dialog paints over this rectangle'))
                del regions[name]

    doc = dict(shot=shot, script=script, script_line=line,
               window=[S['w'], S['h']], regions=regions,
               skipped=[dict(name=n, rect=b, why=w) for n, b, w in skipped])
    with open(out, 'w') as f:
        json.dump(doc, f, indent=1, sort_keys=True)
    print('%s: %d regions from the app\'s own geometry (shot %s at script line %d, window %dx%d)'
          % (out, len(regions), shot, line, S['w'], S['h']))
    for n in sorted(regions):
        b = regions[n]['rect']
        print('  %-14s [%d,%d %dx%d]' % (n, b[0], b[1], b[2] - b[0], b[3] - b[1]))
    for n, b, w in skipped:
        print('  %-14s skipped: %s' % (n, w))


if __name__ == '__main__':
    main()
