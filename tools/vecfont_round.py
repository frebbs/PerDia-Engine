#!/usr/bin/env python3
"""tools/vecfont_round.py: draws the vector font's ROUND face and writes its table.

The display and reading faces (src/render/vecfont_glyphs.c) are written by
hand: a few straight strokes between whole grid points. The round face's
bowls and shoulders are ARCS, and an arc in a stroke font is a chain of short
chords whose ends are sines and cosines, so this script works them out and
writes the table, src/render/vecfont_glyphs_round.c. To change a glyph, change
it HERE and run the script; never edit the table by hand.

    tools/vecfont_round.py            prints the table (the .c file) to stdout
    tools/vecfont_round.py --write    writes src/render/vecfont_glyphs_round.c
    tools/vecfont_round.py --check    exit status 1 when that file is out of date

A glyph below is a list of POLYLINES, each a list of (x, y) points in grid
units (render/vecfont.h draws the grid: y 0 the cap height, 2 the x-height,
6 the baseline, 8 the descenders; y grows DOWN). arc() gives the points of a
piece of an ellipse; angles are in degrees with 0 to the right and, because y
grows down, 90 at the BOTTOM, 180 to the left and 270 at the top. Every point
is then rounded to a quarter of a unit (STEP), the glyph is moved so its
leftmost point is at x = 0, and its width is its rightmost point.

The table's format is render/vecfont_glyphs.h's: one character a coordinate,
counted in quarter units and written in base 36 ('0'..'9' then 'a'..'z':
'6' is 1.5 units, 'g' is 16 quarters = 4 units), a 4-character token for a
stroke and a 2-character token to go on from the last stroke's end.

Python 3, standard library only.
"""
import math
import pathlib
import sys

STEP = 4                      # table steps in one grid unit: a quarter unit each
MAX_SEGMENTS = 32             # VECFONT_MAX_SEGMENTS (render/vecfont.h)
MAX_WIDTH = 4                 # VECFONT_MAX_WIDTH, in units
BOTTOM = 8                    # VECFONT_BOTTOM_ROW
DIGITS = "0123456789abcdefghijklmnopqrstuvwxyz"
OUTPUT = pathlib.Path(__file__).resolve().parent.parent / "src/render/vecfont_glyphs_round.c"


def arc(cx, cy, rx, ry, a0, a1, n, full=2.0):
    """n chords of the ellipse round (cx, cy) with radii rx, ry, from angle a0 to a1.

    'full' above 2 makes it a SUPERELLIPSE: fuller in its four "corners", the way
    a type designer draws an O that is taller than wide (a true ellipse of that
    shape looks pointed at the top and bottom). 2 is the plain ellipse.
    """
    pts = []
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        c, s = math.cos(a), math.sin(a)
        pts.append((cx + rx * math.copysign(abs(c) ** (2.0 / full), c),
                    cy + ry * math.copysign(abs(s) ** (2.0 / full), s)))
    return pts


FULL = 2.5    # the capitals' and digits' tall rounds (O, C, G, Q, D, 0)
BOWL = 2.3    # the lower-case bowls


def mirror(polys, about):
    """The polylines flipped left to right about the upright line x = about."""
    return [[(2 * about - x, y) for (x, y) in p] for p in polys]


def dot(x, y):
    """A dot: a stroke one step long (the line's own thickness makes it a blob)."""
    return [(x, y), (x, y + 0.25)]


def glyphs():
    g = {}
    stem = lambda x, y0, y1: [(x, y0), (x, y1)]
    bowl_r = arc(1.4, 4, 1.6, 2, 210, 510, 12, BOWL)     # joins a stem at x = 0 (b, p)
    bowl_l = arc(1.6, 4, 1.6, 2, 330, 30, 12, BOWL)      # joins a stem at x = 3 (d, q, g)
    arch = arc(1.5, 3.5, 1.5, 1.5, 180, 360, 6) + [(3, 6)]   # the shoulder of n and h

    # ---- lower case: bowls 3 wide on the x-height ----
    g['a'] = [arc(1.35, 3.35, 1.4, 1.35, 205, 360, 5) + [(2.75, 6)],
              [(2.75, 4), (1.375, 4)] + arc(1.375, 5, 1.375, 1, 270, 0, 9)[1:]]
    g['b'] = [stem(0, 0, 6), bowl_r]
    g['c'] = [arc(1.5, 4, 1.5, 2, 315, 45, 10, BOWL)]
    g['d'] = [stem(3, 0, 6), bowl_l]
    g['e'] = [[(0, 4), (3, 4)] + arc(1.5, 4, 1.5, 2, 360, 45, 11, BOWL)[1:]]
    g['f'] = [arc(1.6, 1.25, 0.85, 1.25, 310, 180, 4) + [(0.75, 6)], [(0, 2), (2, 2)]]
    g['g'] = [bowl_l, stem(3, 2, 6.5) + arc(1.5, 6.5, 1.5, 1.5, 0, 140, 5)[1:]]
    g['h'] = [stem(0, 0, 6), arch]
    g['i'] = [stem(0, 2, 6), dot(0, 0.5)]
    g['j'] = [stem(1, 2, 6.5) + arc(0, 6.5, 1, 1.5, 0, 110, 4)[1:], dot(1, 0.5)]
    g['k'] = [stem(0, 0, 6), [(2.5, 2), (0, 4.5)], [(1, 3.5), (2.75, 6)]]
    g['l'] = [[(0, 0), (0, 5.25)] + arc(0.75, 5.25, 0.75, 0.75, 180, 90, 3)[1:]]
    g['m'] = [stem(0, 2, 6), arc(1, 3, 1, 1, 180, 360, 4) + [(2, 6)], arc(3, 3, 1, 1, 180, 360, 4) + [(4, 6)]]
    g['n'] = [stem(0, 2, 6), arch]
    g['o'] = [arc(1.5, 4, 1.5, 2, 0, 360, 14, BOWL)]
    g['p'] = [stem(0, 2, 8), bowl_r]
    g['q'] = [stem(3, 2, 8), bowl_l]
    g['r'] = [stem(0, 2, 6), arc(1.25, 3.5, 1.25, 1.5, 180, 305, 4)]
    # Two small bowls joined by a slanting spine: bowls that met level in the middle read as a 'z'.
    g['s'] = [arc(1.25, 2.9, 1.25, 0.9, 325, 135, 6) + arc(1.25, 5.1, 1.25, 0.9, 315, 505, 6)]
    g['t'] = [[(0.75, 0.5), (0.75, 5)] + arc(1.75, 5, 1, 1, 180, 75, 4)[1:], [(0, 2), (2, 2)]]
    g['u'] = [[(0, 2), (0, 4.5)] + arc(1.5, 4.5, 1.5, 1.5, 180, 0, 6)[1:], stem(3, 2, 6)]
    g['v'] = [[(0, 2), (1.5, 6), (3, 2)]]
    g['w'] = [[(0, 2), (1, 6), (2, 3), (3, 6), (4, 2)]]
    g['x'] = [[(0, 2), (2.75, 6)], [(2.75, 2), (0, 6)]]
    g['y'] = [[(0, 2), (1.5, 6)], [(3, 2), (1.25, 6.75), (0.75, 7.5), (0, 8)]]
    g['z'] = [[(0, 2), (2.75, 2), (0, 6), (2.75, 6)]]

    # ---- capitals: 6 rows high, the round ones 4 wide ----
    g['A'] = [[(0, 6), (2, 0), (4, 6)], [(0.75, 4), (3.25, 4)]]
    g['B'] = [stem(0, 0, 6), [(0, 0), (1.75, 0)] + arc(1.75, 1.5, 1.4, 1.5, 270, 450, 6)[1:] + [(0, 3)],
              arc(1.9, 4.5, 1.6, 1.5, 270, 450, 6) + [(0, 6)]]
    g['C'] = [arc(2, 3, 2, 3, 315, 45, 12, FULL)]
    g['D'] = [stem(0, 0, 6), [(0, 0), (1.5, 0)] + arc(1.5, 3, 2.25, 3, 270, 450, 8, FULL)[1:] + [(0, 6)]]
    g['E'] = [[(3, 0), (0, 0), (0, 6), (3, 6)], [(0, 3), (2.5, 3)]]
    g['F'] = [[(3, 0), (0, 0), (0, 6)], [(0, 3), (2.5, 3)]]
    g['G'] = [arc(2, 3, 2, 3, 315, 0, 14, FULL) + [(2.25, 3)]]
    g['H'] = [stem(0, 0, 6), stem(3.5, 0, 6), [(0, 3), (3.5, 3)]]
    g['I'] = [stem(0, 0, 6)]
    g['J'] = [stem(2.25, 0, 4.25) + arc(1.125, 4.25, 1.125, 1.75, 0, 150, 5)[1:]]
    g['K'] = [stem(0, 0, 6), [(3.25, 0), (0, 3.75)], [(1.2, 2.4), (3.5, 6)]]
    g['L'] = [[(0, 0), (0, 6), (2.75, 6)]]
    g['M'] = [[(0, 6), (0, 0), (2, 4), (4, 0), (4, 6)]]
    g['N'] = [[(0, 6), (0, 0), (3.5, 6), (3.5, 0)]]
    g['O'] = [arc(2, 3, 2, 3, 0, 360, 16, FULL)]
    g['P'] = [stem(0, 0, 6), [(0, 0), (1.75, 0)] + arc(1.75, 1.75, 1.5, 1.75, 270, 450, 6)[1:] + [(0, 3.5)]]
    g['Q'] = g['O'] + [[(2.5, 4.5), (4, 6.5)]]
    g['R'] = g['P'] + [[(1.5, 3.5), (3.25, 6)]]
    g['S'] = [arc(1.75, 1.5, 1.6, 1.5, 325, 90, 8) + arc(1.75, 4.5, 1.75, 1.5, 270, 520, 8)[1:]]
    g['T'] = [[(0, 0), (3.5, 0)], stem(1.75, 0, 6)]
    g['U'] = [[(0, 0), (0, 4)] + arc(1.75, 4, 1.75, 2, 180, 0, 7, BOWL)[1:] + [(3.5, 0)]]
    g['V'] = [[(0, 0), (1.75, 6), (3.5, 0)]]
    g['W'] = [[(0, 0), (1, 6), (2, 1.5), (3, 6), (4, 0)]]
    g['X'] = [[(0, 0), (3.5, 6)], [(3.5, 0), (0, 6)]]
    g['Y'] = [[(0, 0), (1.75, 3), (3.5, 0)], stem(1.75, 3, 6)]
    g['Z'] = [[(0, 0), (3.5, 0), (0, 6), (3.5, 6)]]

    # ---- digits: 3 wide ----
    g['0'] = [arc(1.5, 3, 1.5, 3, 0, 360, 16, FULL)]
    g['1'] = [[(0, 1.25), (1.25, 0), (1.25, 6)]]
    g['2'] = [arc(1.5, 1.6, 1.5, 1.6, 190, 405, 7) + [(0, 6), (3, 6)]]
    g['3'] = [arc(1.4, 1.5, 1.4, 1.5, 200, 450, 8) + arc(1.4, 4.5, 1.6, 1.5, 270, 520, 8)[1:]]
    g['4'] = [[(2.25, 6), (2.25, 0), (0, 4.25), (3, 4.25)]]
    g['5'] = [[(2.75, 0), (0.5, 0), (0.25, 2.75)] + arc(1.4, 4.1, 1.6, 1.9, 225, 515, 10)]
    g['6'] = [arc(3, 4.1, 3, 4.1, 255, 180, 4) + arc(1.5, 4.1, 1.5, 1.9, 180, 540, 12)[1:]]
    g['7'] = [[(0, 0), (3, 0), (1, 6)]]
    g['8'] = [arc(1.5, 1.4, 1.3, 1.4, 90, 450, 10), arc(1.5, 4.4, 1.5, 1.6, 270, 630, 12)]
    g['9'] = [arc(1.5, 1.9, 1.5, 1.9, 0, 360, 12) + arc(0, 1.9, 3, 4.1, 0, 75, 4)[1:]]

    # ---- signs ----
    comma = [(0.5, 5.75), (0.5, 6.25), (0, 7)]
    brace = [arc(1.5, 0.75, 0.75, 0.75, 270, 180, 2) + [(0.75, 2.75)] + arc(0, 2.75, 0.75, 0.75, 0, 90, 2)[1:] +
             arc(0, 4.25, 0.75, 0.75, 270, 360, 2)[1:] + [(0.75, 6.25)] + arc(1.5, 6.25, 0.75, 0.75, 180, 90, 2)[1:]]
    g['!'] = [stem(0, 0, 4.25), dot(0, 5.75)]
    g['"'] = [stem(0, 0, 1.75), stem(1, 0, 1.75)]
    g['#'] = [[(1.25, 0.75), (0.75, 5.25)], [(2.75, 0.75), (2.25, 5.25)], [(0, 2.25), (3.5, 2.25)], [(0, 3.75), (3.5, 3.75)]]
    g['$'] = [arc(1.75, 1.875, 1.5, 1.125, 325, 90, 7) + arc(1.75, 4.125, 1.75, 1.125, 270, 520, 7)[1:], stem(1.75, 0, 6)]
    g['%'] = [arc(0.9, 1.15, 0.9, 1.15, 0, 360, 8), arc(3.1, 4.85, 0.9, 1.15, 0, 360, 8), [(3.25, 0), (0.75, 6)]]
    g['&'] = [[(3.5, 6), (0.8, 1.7)] + arc(1.6, 1.25, 0.85, 1.25, 160, 420, 7)[1:] +
              arc(1.5, 4.4, 1.5, 1.6, 205, 15, 7) + [(3.4, 3.4)]]
    g["'"] = [stem(0, 0, 1.75)]
    g['('] = [arc(2, 3.5, 2, 4, 235, 125, 5)]
    g[')'] = mirror(g['('], 1)
    g['*'] = [stem(1.25, 0.25, 2.75), [(0.25, 0.75), (2.25, 2.25)], [(2.25, 0.75), (0.25, 2.25)]]
    g['+'] = [[(0, 3.5), (3, 3.5)], stem(1.5, 2, 5)]
    g[','] = [comma]
    g['-'] = [[(0, 3.5), (2, 3.5)]]
    g['.'] = [dot(0, 5.75)]
    g['/'] = [[(0, 6), (2.5, 0)]]
    g[':'] = [dot(0, 3), dot(0, 5.75)]
    g[';'] = [dot(0.5, 3), comma]
    g['<'] = [[(2.75, 1.25), (0, 3.5), (2.75, 5.75)]]
    g['='] = [[(0, 2.75), (3, 2.75)], [(0, 4.25), (3, 4.25)]]
    g['>'] = mirror(g['<'], 1.375)
    g['?'] = [arc(1.25, 1.4, 1.25, 1.4, 190, 460, 8) + [(1, 4.25)], dot(1, 5.75)]
    g['@'] = [arc(2.1, 3.4, 0.85, 1.1, 0, 360, 8),
              [(2.95, 2.4), (2.95, 4)] + arc(3.475, 4, 0.525, 0.6, 180, 0, 3)[1:] + arc(2, 3.4, 2, 2.9, 12, -310, 14)]
    g['['] = [[(1, 0), (0, 0), (0, 7), (1, 7)]]
    g['\\'] = [[(0, 0), (2.5, 6)]]
    g[']'] = mirror(g['['], 0.5)
    g['^'] = [[(0, 2), (1.25, 0), (2.5, 2)]]
    g['_'] = [[(0, 7), (3.5, 7)]]
    g['`'] = [[(0, 0), (0.75, 1)]]
    g['{'] = brace
    g['|'] = [stem(0, 0, 7.5)]
    g['}'] = mirror(brace, 0.75)
    g['~'] = [arc(0.75, 3.5, 0.75, 0.5, 180, 360, 4) + arc(2.25, 3.5, 0.75, 0.5, 180, 0, 4)[1:]]
    return g


def collinear(a, b, c):
    """True when b lies on the straight way from a to c (so b can be left out)."""
    cross = (b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0])
    dot_ = (b[0] - a[0]) * (c[0] - b[0]) + (b[1] - a[1]) * (c[1] - b[1])
    return cross == 0 and dot_ > 0


def quantise(polys):
    """The polylines in whole steps, moved to x = 0, without points that add nothing; and the width."""
    out = []
    for p in polys:
        q = []
        for (x, y) in p:
            # floor(v + 0.5), not round(): Python's round() sends a half to the even
            # number, which would round the two sides of a symmetric glyph differently.
            pt = (math.floor(x * STEP + 0.5), math.floor(y * STEP + 0.5))
            if q and q[-1] == pt:
                continue                      # two points rounded to the same place
            if len(q) >= 2 and collinear(q[-2], q[-1], pt):
                q.pop()                       # three in a row on one line: one stroke, not two
            q.append(pt)
        if len(q) >= 2:
            out.append(q)
    left = min(x for q in out for (x, _) in q)
    out = [[(x - left, y) for (x, y) in q] for q in out]
    width = max(x for q in out for (x, _) in q)
    return out, width


def tokens(polys):
    """The stroke string of quantised polylines (the format of render/vecfont_glyphs.h)."""
    toks = []
    for q in polys:
        toks.append(DIGITS[q[0][0]] + DIGITS[q[0][1]] + DIGITS[q[1][0]] + DIGITS[q[1][1]])
        toks.extend(DIGITS[x] + DIGITS[y] for (x, y) in q[2:])
    return toks


HEADER = '''/* =============================================================================
 * render/vecfont_glyphs_round.c: the strokes of every glyph of the ROUND face
 *
 * GENERATED by tools/vecfont_round.py: the face is drawn there, as arcs and
 * lines, and that script works out the chords and writes this file. Change a
 * glyph in the script and run "tools/vecfont_round.py --write"; an edit made
 * here is lost the next time.
 *
 * Constant data only: one entry per ASCII code, as in vecfont_glyphs.c (codes
 * not listed stay zero: no glyph). What differs is the STEP: a coordinate
 * character here counts QUARTER units, in base 36 ('0'..'9', then 'a' = 10 up
 * to 'z' = 35), so '6' is 1.5 units and 'g' is 16 quarters, 4 units; a curve
 * is a chain of short chords between such points. The number after the
 * strokes is the glyph's width, in quarter units too. vecfont_glyphs.h
 * explains the format; vecfont.c multiplies by the step when it reads.
 *
 * 'const' twice over, as in vecfont_glyphs.c: the table and the strings it
 * points to are read-only memory for the whole run.
 * ============================================================================= */

#include "render/vecfont_glyphs.h"

const VecFontEntry VECFONT_ROUND_GLYPHS[128] = {
    [' '] = {"", 8},
'''


def build():
    lines = [HEADER]
    total = 0
    for code in range(33, 127):
        ch = chr(code)
        polys, width = quantise(glyphs_table[ch])
        toks = tokens(polys)
        low = max(y for q in polys for (_, y) in q)
        if len(toks) > MAX_SEGMENTS or width > MAX_WIDTH * STEP or low > BOTTOM * STEP:
            sys.exit(f"glyph {ch!r}: {len(toks)} strokes, width {width}, lowest {low}: outside the limits")
        total += len(toks)
        name = {"'": "\\'", "\\": "\\\\"}.get(ch, ch)
        lines.append(f"    ['{name}'] = {{\"{' '.join(toks)}\", {width}}},\n")
    lines.append("};\n")
    return "".join(lines), total


glyphs_table = glyphs()

if __name__ == "__main__":
    text, total = build()
    if "--write" in sys.argv:
        OUTPUT.write_text(text)
        print(f"{OUTPUT}: 94 glyphs, {total} strokes")
    elif "--check" in sys.argv:
        if not OUTPUT.exists() or OUTPUT.read_text() != text:
            sys.exit(f"{OUTPUT} is out of date: run tools/vecfont_round.py --write")
    else:
        sys.stdout.write(text)
