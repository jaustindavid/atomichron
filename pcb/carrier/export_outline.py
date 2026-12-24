#!/usr/bin/env python3
"""Mechanical outline of a generated board, as DXF, for modelling an enclosure.

    <KiCad's python3> pcb/carrier/export_outline.py <board> [out.dxf]

Reads out/<board>.kicad_pcb (run gen_board.py first) and writes a
millimetre DXF seen from the component side, x to the right and y UP,
with the origin at the board's lower-left corner (the corner of its
bounding rectangle: the real corner is rounded off). Layers:

    BOARD     the board edge
    HOLES     mounting holes, at their drilled diameter
    SWITCH    each switch's body and plunger, from the footprint's
              fabrication drawing: the plunger is the part that crosses
              the board edge
    PHOTON    the Photon 2's outline (it stands on sockets above the board)
    PARTS     body outlines of everything else, for clearance
    PINS      every through-hole pad's drill, for lining things up

Only the outlines KiCad's footprints carry are drawn, and those are
nominal: check a real part before trusting a tight fit.
"""
import math
import os
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
if len(sys.argv) < 2: sys.exit(__doc__)
name = sys.argv[1]
board = pcbnew.LoadBoard(os.path.join(HERE, "out", name + ".kicad_pcb"))
mm = pcbnew.ToMM

# The board's extent, from the centre lines of its edge (KiCad's own
# bounding box includes the width of the line the edge is drawn with).
ex, ey = [], []
for d in board.GetDrawings():
    if d.GetClass() == "PCB_SHAPE" and d.GetLayer() == pcbnew.Edge_Cuts:
        for v in (d.GetStart(), d.GetEnd()): ex.append(mm(v.x)); ey.append(mm(v.y))
X0, YB = min(ex), max(ey)
W, H = max(ex) - min(ex), max(ey) - min(ey)
def pt(v): return (mm(v.x) - X0, YB - mm(v.y))        # KiCad's y runs down

out = ["0", "SECTION", "2", "HEADER", "9", "$ACADVER", "1", "AC1009",
       "9", "$INSUNITS", "70", "4", "9", "$MEASUREMENT", "70", "1", "0", "ENDSEC",
       "0", "SECTION", "2", "ENTITIES"]

def line(a, b, layer):
    out.extend(["0", "LINE", "8", layer, "10", "%.4f" % a[0], "20", "%.4f" % a[1], "11", "%.4f" % b[0], "21", "%.4f" % b[1]])

def circle(c, r, layer):
    out.extend(["0", "CIRCLE", "8", layer, "10", "%.4f" % c[0], "20", "%.4f" % c[1], "40", "%.4f" % r])

def arc(s, m, e, layer):
    """Arc through three points. DXF arcs run counter-clockwise."""
    ax, ay, bx, by, cx, cy = s[0], s[1], m[0], m[1], e[0], e[1]
    d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by))
    if abs(d) < 1e-9: return line(s, e, layer)
    ux = ((ax * ax + ay * ay) * (by - cy) + (bx * bx + by * by) * (cy - ay) + (cx * cx + cy * cy) * (ay - by)) / d
    uy = ((ax * ax + ay * ay) * (cx - bx) + (bx * bx + by * by) * (ax - cx) + (cx * cx + cy * cy) * (bx - ax)) / d
    r = math.hypot(ax - ux, ay - uy)
    ang = lambda p: math.degrees(math.atan2(p[1] - uy, p[0] - ux)) % 360.0
    a_s, a_m, a_e = ang(s), ang(m), ang(e)
    if (a_m - a_s) % 360.0 > (a_e - a_s) % 360.0: a_s, a_e = a_e, a_s      # mid not on the ccw run: swap
    out.extend(["0", "ARC", "8", layer, "10", "%.4f" % ux, "20", "%.4f" % uy, "40", "%.4f" % r, "50", "%.4f" % a_s, "51", "%.4f" % a_e])

def shape(it, layer):
    k = it.GetShape()
    if k == pcbnew.SHAPE_T_SEGMENT:
        line(pt(it.GetStart()), pt(it.GetEnd()), layer)
    elif k == pcbnew.SHAPE_T_RECT:
        a, b = pt(it.GetStart()), pt(it.GetEnd())
        c = [(a[0], a[1]), (b[0], a[1]), (b[0], b[1]), (a[0], b[1])]
        for i in range(4): line(c[i], c[(i + 1) % 4], layer)
    elif k == pcbnew.SHAPE_T_ARC:
        arc(pt(it.GetStart()), pt(it.GetArcMid()), pt(it.GetEnd()), layer)
    elif k == pcbnew.SHAPE_T_CIRCLE:
        circle(pt(it.GetCenter()), mm(it.GetRadius()), layer)
    elif k == pcbnew.SHAPE_T_POLY:
        o = it.GetPolyShape().Outline(0)
        p = [pt(o.CPoint(i)) for i in range(o.PointCount())]
        for i in range(len(p)): line(p[i], p[(i + 1) % len(p)], layer)

for d in board.GetDrawings():
    if d.GetClass() == "PCB_SHAPE" and d.GetLayer() == pcbnew.Edge_Cuts: shape(d, "BOARD")

report = []
for fp in board.GetFootprints():
    ref = fp.GetReference()
    layer = "SWITCH" if ref.startswith("SW") else "PHOTON" if ref == "A1" else "PARTS"
    for it in fp.GraphicalItems():
        if it.GetClass() == "PCB_SHAPE" and it.GetLayer() == pcbnew.F_Fab: shape(it, layer)
    for pad in fp.Pads():
        c, r = pt(pad.GetPosition()), mm(pad.GetDrillSize().x) / 2.0
        if r <= 0: continue
        if ref.startswith("H") and not pad.GetNumber():
            circle(c, r, "HOLES"); report.append(("hole", ref, c, 2 * r))
        else:
            circle(c, r, "PINS")
    if layer == "SWITCH":
        px, py = [], []
        for it in fp.GraphicalItems():
            if it.GetClass() == "PCB_SHAPE" and it.GetLayer() == pcbnew.F_Fab:
                for v in (it.GetStart(), it.GetEnd()):
                    p = pt(v); px.append(p[0]); py.append(p[1])
        # The plunger is whatever lies beyond the body's front face; on
        # this footprint that is the part past the board edge.
        beyond = [y for x, y in zip(px, py) if x > W + 0.01]
        report.append(("switch", ref, fp.GetValue(), min(px), max(px), min(py), max(py),
                       (min(beyond) + max(beyond)) / 2.0 if beyond else None))

out.extend(["0", "ENDSEC", "0", "EOF"])
path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "out", name + "_outline.dxf")
with open(path, "w") as f: f.write("\n".join(out) + "\n")

print("%s: board %.2f x %.2f mm, origin at its lower-left corner, y up -> %s" % (name, W, H, path))
for r in report:
    if r[0] == "hole": print("  hole %-3s at (%.2f, %.2f), dia %.1f" % (r[1], r[2][0], r[2][1], r[3]))
for r in report:
    if r[0] == "switch":
        print("  %s %-5s body and plunger span x %.2f..%.2f, y %.2f..%.2f; plunger axis at y = %s; board edge at x = %.2f"
              % (r[1], r[2], r[3], r[4], r[5], r[6], "%.2f" % r[7] if r[7] is not None else "?", W))
