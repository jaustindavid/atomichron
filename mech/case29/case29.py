#!/usr/bin/env python3
"""Desk case for a Waveshare 2.9" e-paper module, a XIAO ESP32, the USB-C
charger board and one 21700 cell. It leans back so the display faces up
at whoever is sitting in front of it.

Three printed parts, none needing supports:

  tub    printed on its back. Open at the front and hollow right down
         to the desk and back to the upright rear wall: the cell lies in
         that bottom rear corner, the charger stands against the rear
         wall at the left end with its socket through the left side, and
         the XIAO and the display's wiring have the rest. The display
         module's board rests on a sill along the bottom of the opening
         and on the top wall, which has a lip to hold the wiring in.
  bezel  printed face down. Window, a pocket for the module, four M3
         holes. Screwed to the tub, it traps the module.
  clamp  a bar across the USB socket that holds the charger board down.
         Its lower end tucks under a printed bridge and its upper end
         takes one screw.

Why no back cover: everything loads from the front before the bezel goes
on, so the back can be one flat wall on the print bed. The charge port is
the only thing needed from outside.

The outside is a square box (the face, the screws and the display are
square to it) with two wedges added: a thin one under the front, and a
heel behind, from the tilted back of the box to an upright plane through
its top rear edge. Seen from the side the clock is a wedge with a
vertical back, standing on the whole depth of the heel and the box.

The inside does not follow the box. The first print kept the cell square
to the face, against the box's own back and bottom walls, which left it
wrapped in solid plastic with little room for the display's wiring. Now
the inside is hollowed to a thin wall along the desk and a thin upright
rear wall, and the cell, the charger and everything that holds them are
built square to those, in the bottom rear corner.

The tub lies on its upright rear wall to print, so that wall's features
(charger pad and rails, the charge-port opening with its flat roof, the
cell's end wall) are plain upward extrusions. What is square to the face
instead leans LEAN degrees on the bed; anything of that kind which juts
into the opening (sill, screw rib, lip, cell stops) gets a 45 degree
underside so it prints without support.

Two frames:
  case   looking at the FRONT of the clock, x to the right, y up the
         face, z out of the face. z = 0 is the back of the box, y = 0 its
         bottom.
  stand  the clock as it stands: same x, Y straight up from the desk, Z
         level and forward. Z = 0 is the upright back, Y = 0 the desk.
         This is also how the tub lies on the bed (Z up).
Everything is assembled in the case frame; from_stand() brings in what is
built in the stand frame.

The module's numbers were measured on the part (2027-01-01), except the
size of the lit area, which is the data sheet's.

Run:  mech/.venv/bin/python mech/case29/case29.py [out_dir]
"""
import math
import sys
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, JoinType, Manifold

# ---- the display module (front view), measured ---------------------------
MOD_W, MOD_H = 89.4, 38.4     # board outline
MOD_PCB_T = 1.6
MOD_STACK = 3.0               # back of the board to the front of the glass
ACT_W, ACT_H = 66.9, 29.06    # lit area (data sheet)
ACT_X0 = 7.5                  # board's left edge to the lit area, "or slightly less"
ACT_Y0 = 4.2                  # board's bottom edge to the lit area, "or less"
# Behind the board: an inductor stands 2.8 (5.8 overall). The plug at the
# left end stands 5.9 (8.9 overall) and overhangs the left edge; it is
# over the wiring zone, which is open to the full depth.
COMP_CLR = 4.0
WIRE_ZONE = 15.0              # room left of the board for the plug and its wires

# ---- measured earlier, for the 7.5" case ----------------------------------
SPRING_FREE, SPRING_SOLID = 9.4, 2.5
BUTTON_H = 1.6                # the plain terminal's dimple
TERM_W, TERM_H, TERM_T = 10.0, 9.0, 0.1
CHG_W, CHG_L = 17.2, 28.0     # USB-C charger board
CHG_PCB_T = 1.0
USB_SOCKET_W, USB_SOCKET_H = 9.0, 3.2

CELL_D, CELL_L = 21.3, 70.6   # 21700; given as 21 x 70.6

# ---- chosen ----------------------------------------------------------------
LEAN = 20.0                   # degrees back from upright (the first print was 15)
WALL = 3.2
BACK = 1.6                    # the tub's upright rear wall
FLOOR = 2.0                   # the wall along the desk
BOX_D = 23.3                  # depth of the box behind the display board; with
                              # the heel this keeps the first print's 45 mm footprint
CORNER_R = 3.0
CHAMFER = 1.0                 # on every sharp outside edge, measured along each face
FACE_T = 1.0                  # bezel in front of the glass (the first print was 1.6)
POCKET_D = MOD_STACK + 0.2
POCKET_CLR = 0.3              # round the board
POCKET_EXTRA_R = 1.2          # more at the right end: the ribbon folds round there, proud of the edge
REST = 1.5                    # how far the board's long edges sit on the sill and top wall
SILL_D = 2.0                  # depth of the sill under the board's bottom edge
LIP = 3.0                     # lip down from the top wall, under the board's top edge
LIP_T = 1.2                   # its thickness at the tip
BORDER_Y = 3.5                # face above and below the board
BORDER_R = 9.0                # face right of the board; holds the screws
WINDOW_GAP = 0.5              # window is this much larger than the lit area; covers the "or less"
BEVEL = 0.8

BAY_L = 76.0                  # between end walls; see spring check below
BAY_END_WALL = 2.4
TERM_RECESS = 0.6
TERM_CLR = 0.4
CELL_CLR = 0.2                # cell to the desk wall and to the rear wall
STOP_H = 6.0                  # the stops in front of the cell stand this far off the desk wall

CHG_PAD = 1.2
USB_RECESS_W, USB_RECESS_H = 13.0, 7.5   # for the plug's moulded body
USB_WEB = 1.0
BOSS = 6.4                    # clamp bosses, square
CLAMP_T = 2.4
BRIDGE_T, BRIDGE_L = 1.6, 5.0  # the bridge the clamp's lower end tucks under
CLAMP_X = 4.0                 # clamp centre line, in from the wall's inner face

SCREW_X, SCREW_Y = 4.5, 3.6   # bezel screws, from the outer edges
SCREW_CLEAR_D = 3.4
SCREW_PILOT_D = 2.8           # M3 cuts its own thread
SCREW_PILOT_DEPTH = 12.0

# ---- derived ---------------------------------------------------------------
PCB_X0 = WALL + WIRE_ZONE + POCKET_CLR
PCB_X1 = PCB_X0 + MOD_W
PCB_Y0 = BORDER_Y + POCKET_CLR
PCB_Y1 = PCB_Y0 + MOD_H
W = PCB_X1 + POCKET_EXTRA_R + BORDER_R
H = PCB_Y1 + POCKET_CLR + BORDER_Y
CAV_Y0, CAV_Y1 = PCB_Y0 + REST, PCB_Y1 - REST
DT = BOX_D                             # the board's back lies at z = DT
BZ = FACE_T + POCKET_D                 # bezel thickness
ZF = DT + BZ                           # front of the clock
BAY_X0 = WALL + CHG_L + 0.3 + BAY_END_WALL
BAY_X1 = BAY_X0 + BAY_L                # the tub's right wall starts here
# The cell's axis, in the stand frame: in the bottom rear corner.
CELL_YS = FLOOR + CELL_CLR + CELL_D / 2
CELL_ZS = BACK + CELL_CLR + CELL_D / 2
TAN = math.tan(math.radians(LEAN))
SIN, COS = math.sin(math.radians(LEAN)), math.cos(math.radians(LEAN))
# The charger, in the stand frame: flat against the upright back.
CHG_YS = 21.0                          # centre line, above the desk
PAD_TOP = BACK + CHG_PAD               # Z of the pad the board lies on
BOSS_TOP = PAD_TOP + CHG_PCB_T + USB_SOCKET_H     # level with the socket's top
BOSS_DY = CHG_W / 2 + 0.25 + 1.2 + BOSS / 2       # boss centres, from CHG_YS
CLAMP_CX = WALL + CLAMP_X
CHG_X1 = WALL + CHG_L + 0.3            # inner end of the charger's bay


def from_stand(m):
    """Stand frame to case frame: lean it back about the rear desk edge."""
    return m.rotate((LEAN, 0, 0)).translate((0, H * SIN * SIN, -H * SIN * COS))


def to_stand(m):
    return m.translate((0, -H * SIN * SIN, H * SIN * COS)).rotate((-LEAN, 0, 0))


def stand_point(x, ys, zs):
    """A stand-frame point, in the case frame."""
    return (x, ys * COS - zs * SIN + H * SIN * SIN, ys * SIN + zs * COS - H * SIN * COS)


def case_to_stand(y, z):
    """A case-frame (y, z) in the stand frame, as (Y, Z)."""
    y, z = y - H * SIN * SIN, z + H * SIN * COS
    return y * COS + z * SIN, -y * SIN + z * COS


def box(x0, y0, z0, x1, y1, z1):
    return Manifold.cube((x1 - x0, y1 - y0, z1 - z0)).translate((x0, y0, z0))


def cyl(x, y, z0, z1, d):
    return Manifold.cylinder(z1 - z0, d / 2, d / 2, 48).translate((x, y, z0))


def outline(z0, z1):
    """Outer shape as a prism: top corners rounded, bottom ones square so
    they meet the sloped base cleanly."""
    cs = CrossSection.square((W - 2 * CORNER_R, H - 2 * CORNER_R)) \
        .translate((CORNER_R, CORNER_R)).offset(CORNER_R, JoinType.Round, 2.0, 64)
    cs += CrossSection.square((W, H / 2))
    return cs.extrude(z1 - z0).translate((0, 0, z0))


def base(z0, z1):
    """The sloped base between z0 and z1: everything between y = 0 and the
    plane y = -z tan(LEAN), on which the clock stands."""
    # Drawn in (u, v) = (-z, y) and turned +90 deg about y, which sends
    # the extrusion to x and u to -z.
    # Anticlockwise; a clockwise outline gives an empty shape.
    cs = CrossSection([[(-ZF, -ZF * TAN), (0.0, 0.0), (-ZF, 0.0)]])
    assert cs.area() > 0
    wedge = cs.extrude(W).rotate((0, 90, 0))
    return wedge ^ box(-1, -ZF, z0, W + 1, 1, z1)


def heel():
    """Behind the box: from its tilted back to the upright plane through
    its top rear edge, down to the desk. Built in the stand frame."""
    # Anticlockwise in (-Z, Y); a clockwise outline gives an empty shape.
    cs = CrossSection([[(0.0, 0.0), (0.0, H * COS), (-H * SIN, 0.0)]])
    assert cs.area() > 0
    m = from_stand(cs.extrude(W).rotate((0, 90, 0)))
    return m ^ outline(-2 * H, 0.001)      # same rounded top corners as the box


def halfspace(n, d):
    """Everything with n . p <= d (case frame), as a very large block."""
    n = np.asarray(n, float)
    n /= np.linalg.norm(n)
    a = np.cross(n, (1.0, 0.0, 0.0) if abs(n[0]) < 0.9 else (0.0, 1.0, 0.0))
    a /= np.linalg.norm(a)
    b = np.cross(n, a)                      # a x b = n, so this is a rotation
    big = box(-400, -400, -800, 400, 400, 0)
    return big.transform(np.column_stack([a, b, n, n * d]))


def halfspace_stand(ny, nz, d):
    """Everything with ny*Y + nz*Z <= d, given in the stand frame."""
    length = math.hypot(ny, nz)
    ny, nz, d = ny / length, nz / length, d / length
    n = (0.0, ny * COS - nz * SIN, ny * SIN + nz * COS)
    return halfspace(n, d + n[1] * H * SIN * SIN - n[2] * H * SIN * COS)


_CHAMFERS = None


def chamfers():
    """What is left of space after a chamfer on every sharp outside edge.

    The outside of the assembled clock is convex: a prism along z (the
    outline, with its two rounded top corners) cut off by three planes,
    the front, the upright back and the desk. Every sharp edge is where
    two of those faces meet, and a chamfer there is one more cut, square
    to the bisector of the two faces. The rounded corners count as a run
    of narrow faces, so the front and back edges are chamfered round
    them too; the fillets themselves are left alone.
    """
    global _CHAMFERS
    if _CHAMFERS is not None:
        return _CHAMFERS
    left, right, top = ((-1, 0, 0), 0.0), ((1, 0, 0), W), ((0, 1, 0), H)
    front = ((0, 0, 1), ZF)
    desk = ((0, -COS, -SIN), 0.0)           # through the box's bottom rear edge
    back = ((0, SIN, -COS), H * SIN)        # through its top rear edge
    sides = [left, right, top]
    for k in range(12):                     # tangent planes round each fillet
        a = math.radians((k + 0.5) * 90 / 12)
        for sx, cx in ((1, W - CORNER_R), (-1, CORNER_R)):
            n = (sx * math.sin(a), math.cos(a), 0)
            sides.append((n, n[0] * cx + n[1] * (H - CORNER_R) + CORNER_R))
    pairs = [(sd, cap) for sd in sides for cap in (front, back)]
    pairs += [(desk, other) for other in (left, right, back, front)]
    m = box(-300, -300, -300, 300, 300, 300)
    for (n1, d1), (n2, d2) in pairs:
        n1, n2 = np.asarray(n1, float), np.asarray(n2, float)
        length = np.linalg.norm(n1 + n2)
        half = math.acos(max(-1.0, min(1.0, float(n1 @ n2)))) / 2   # half the angle between normals
        m ^= halfspace(n1 + n2, (d1 + d2) / length - CHAMFER * math.sin(half))
    _CHAMFERS = m
    return m


def screws():
    return [(SCREW_X, SCREW_Y), (W - SCREW_X, SCREW_Y),
            (SCREW_X, H - SCREW_Y), (W - SCREW_X, H - SCREW_Y)]


def window_rect():
    x0 = PCB_X0 + ACT_X0 - WINDOW_GAP
    y0 = PCB_Y0 + ACT_Y0 - WINDOW_GAP
    return x0, y0, x0 + ACT_W + 2 * WINDOW_GAP, y0 + ACT_H + 2 * WINDOW_GAP


def interior():
    """The hollow: inside the left wall, the wall along the desk, the
    upright rear wall, the top wall and the thick right wall."""
    return box(WALL, -100, -100, BAY_X1, CAV_Y1, DT + 1) \
        ^ from_stand(box(-1, FLOOR, BACK, W + 1, 300, 300))


def front_ledge(x0, x1, depth):
    """Solid along the bottom of the opening, `depth` deep behind the
    display board, with a 45 degree underside running back to the desk
    wall so it prints without support."""
    ys, zs = case_to_stand(CAV_Y0, DT - depth)
    return box(x0, -100, -100, x1, CAV_Y0, DT) ^ halfspace_stand(1, -1, ys - zs) ^ interior()


def make_tub():
    m = (box(0, 0, 0, W, H, DT) ^ outline(0, DT)) + base(0, DT) + heel()
    m -= interior()

    # Sill: the display board's bottom edge rests on it.
    m += front_ledge(WALL, BAY_X1, SILL_D)
    # The bottom left bezel screw needs more to bite into than the sill.
    # (The other three go into the top wall and the thick right wall.)
    m += front_ledge(WALL, SCREW_X + SCREW_PILOT_D / 2 + 1.3, SCREW_PILOT_DEPTH + 1.5)
    # Lip down from the top wall, flush with the opening: it holds the
    # wiring in while the bezel goes on, and supports the board's top
    # edge over a wider strip. Its underside is 45 degrees on the bed.
    ys, zs = case_to_stand(CAV_Y1 - LIP, DT - LIP_T)
    m += box(WALL, CAV_Y1 - LIP, -100, BAY_X1, CAV_Y1 + 0.5, DT) \
        ^ halfspace_stand(-1, -1, -(ys + zs)) ^ interior()

    # ---- from here on, everything is built in the stand frame ----
    feat, cuts = Manifold(), Manifold()

    # Cell: in the corner of the desk wall and the rear wall, between an
    # end wall on the left and the tub's own right wall.
    ex0 = CHG_X1
    feat += box(ex0, FLOOR - 0.5, BACK - 0.5, BAY_X0,
                CELL_YS + CELL_D / 2 + 1.0, CELL_ZS + TERM_H / 2 + 2.0)
    hw = (TERM_W + TERM_CLR) / 2
    for xa, xb in ((BAY_X0 - TERM_RECESS, BAY_X0 + 0.01), (BAY_X1 - 0.01, BAY_X1 + TERM_RECESS)):
        # Terminal well: slides in from the front, sits on a ledge so its
        # centre is on the cell's axis.
        cuts += box(xa, CELL_YS - hw, CELL_ZS - TERM_H / 2 - 0.2, xb, CELL_YS + hw, 300)
    # Two stops in front of the cell, so it stays in its corner when the
    # clock is handled. Low enough to lift the cell over; each has a 45
    # degree underside back to the desk wall.
    zr = CELL_ZS + CELL_D / 2 + 0.3
    for x0 in (BAY_X0 + 8, BAY_X1 - 18):
        stop = box(x0, FLOOR - 0.5, zr - STOP_H - 1, x0 + 10, FLOOR + STOP_H, zr + 1.4)
        m += from_stand(stop) ^ halfspace_stand(1, -1, FLOOR + STOP_H - zr)

    # Charger, flat against the rear wall with its socket through the
    # left side: a pad under the socket end, a rail each side, and a stop
    # behind it that joins the cell's end wall.
    chw = CHG_W / 2 + 0.25
    rail_top = PAD_TOP + 3.0
    feat += box(WALL, CHG_YS - chw, BACK - 0.5, WALL + 20, CHG_YS + chw, PAD_TOP)
    feat += box(WALL, CHG_YS - chw - 1.2, BACK - 0.5, CHG_X1, CHG_YS - chw, rail_top)
    feat += box(WALL, CHG_YS + chw, BACK - 0.5, CHG_X1, CHG_YS + chw + 1.2, rail_top)
    feat += box(CHG_X1, FLOOR - 0.5, BACK - 0.5, CHG_X1 + 1.2, CHG_YS + chw + 1.2, rail_top)
    # The clamp bar lies across the top of the socket. Above the charger
    # it is screwed to a boss level with the socket's top. Below, it tucks
    # under a bridge between two posts: a screw there would sit behind the
    # sill, where a driver cannot reach it squarely. The bridge is 7 mm
    # long and prints unsupported.
    by = CHG_YS + BOSS_DY
    feat += box(CLAMP_CX - BOSS / 2, by - BOSS / 2, BACK - 0.5,
                CLAMP_CX + BOSS / 2, by + BOSS / 2, BOSS_TOP)
    cuts += cyl(CLAMP_CX, by, 0.8, BOSS_TOP + 1, SCREW_PILOT_D)
    by = CHG_YS - BOSS_DY
    under, over = BOSS_TOP + CLAMP_T + 0.25, BOSS_TOP + CLAMP_T + 0.25 + BRIDGE_T
    for sgn in (-1, 1):
        xin = CLAMP_CX + sgn * (BOSS / 2 + 0.3)
        feat += box(min(xin, xin + sgn * 1.6), by - BRIDGE_L / 2, BACK - 0.5,
                    max(xin, xin + sgn * 1.6), by + BRIDGE_L / 2, over)
    feat += box(CLAMP_CX - BOSS / 2 - 1.9, by - BRIDGE_L / 2, under,
                CLAMP_CX + BOSS / 2 + 1.9, by + BRIDGE_L / 2, over)
    # Socket opening, and outside it a recess for the plug's moulded body.
    uz = PAD_TOP + CHG_PCB_T + USB_SOCKET_H / 2
    cuts += box(-1, CHG_YS - USB_RECESS_W / 2, uz - USB_RECESS_H / 2,
                WALL - USB_WEB, CHG_YS + USB_RECESS_W / 2, uz + USB_RECESS_H / 2)
    cuts += box(-1, CHG_YS - USB_SOCKET_W / 2 - 0.3, uz - USB_SOCKET_H / 2 - 0.3,
                WALL + 1, CHG_YS + USB_SOCKET_W / 2 + 0.3, uz + USB_SOCKET_H / 2 + 0.3)
    # Vent slots through the rear wall, behind the charger's inner end
    # where it overhangs the pad. The charge light shows through them.
    for dy in (-4.0, 0.0, 4.0):
        cuts += box(WALL + 21, CHG_YS + dy - 0.8, -1, WALL + 27, CHG_YS + dy + 0.8, BACK + 0.01)
    m = m + from_stand(feat) - from_stand(cuts)

    for x, y in screws():
        m -= cyl(x, y, DT - SCREW_PILOT_DEPTH, DT + 1, SCREW_PILOT_D)
    return m ^ chamfers()


def make_bezel():
    m = box(0, 0, DT, W, H, ZF) ^ outline(DT, ZF)
    # Pocket for the module: the board's outline, as deep as board and glass.
    m -= box(PCB_X0 - POCKET_CLR, PCB_Y0 - POCKET_CLR, DT - 1,
             PCB_X1 + POCKET_EXTRA_R, PCB_Y1 + POCKET_CLR, DT + POCKET_D)
    # Window, with a bevel opening towards the viewer.
    x0, y0, x1, y1 = window_rect()
    m -= box(x0, y0, DT, x1, y1, ZF + 1)
    ww, wh = x1 - x0, y1 - y0
    bevel = CrossSection.square((ww, wh), True).extrude(
        BEVEL, 0, 0.0, ((ww + 2 * BEVEL) / ww, (wh + 2 * BEVEL) / wh))
    m -= bevel.translate(((x0 + x1) / 2, (y0 + y1) / 2, ZF - BEVEL + 0.001))
    for x, y in screws():
        m -= cyl(x, y, DT - 1, ZF + 1, SCREW_CLEAR_D)
    return (m + base(DT, ZF)) ^ chamfers()


def make_clamp():
    """In place: under the bridge, across the top of the socket, on the boss."""
    y0, y1 = CHG_YS - BOSS_DY - BRIDGE_L / 2 - 1.0, CHG_YS + BOSS_DY + BOSS / 2
    m = box(CLAMP_CX - BOSS / 2, y0, BOSS_TOP, CLAMP_CX + BOSS / 2, y1, BOSS_TOP + CLAMP_T)
    m -= cyl(CLAMP_CX, CHG_YS + BOSS_DY, BOSS_TOP - 1, BOSS_TOP + CLAMP_T + 1, SCREW_CLEAR_D)
    return from_stand(m)


def stand_ins():
    """The bought parts, for interference checks only."""
    parts = {}
    parts["board"] = box(PCB_X0, PCB_Y0, DT, PCB_X1, PCB_Y1, DT + MOD_PCB_T)
    parts["glass"] = box(PCB_X0 + 5, PCB_Y0 + 0.65, DT + MOD_PCB_T,
                         PCB_X0 + 84, PCB_Y1 - 0.65, DT + MOD_STACK)
    x0 = BAY_X0 + BUTTON_H + TERM_T
    parts["cell"] = from_stand(Manifold.cylinder(CELL_L, CELL_D / 2, CELL_D / 2, 64)
                               .rotate((0, 90, 0)).translate((x0, CELL_YS, CELL_ZS)))
    parts["charger"] = from_stand(box(WALL, CHG_YS - CHG_W / 2, PAD_TOP,
                                      WALL + CHG_L, CHG_YS + CHG_W / 2, PAD_TOP + CHG_PCB_T))
    parts["socket"] = from_stand(box(WALL, CHG_YS - USB_SOCKET_W / 2, PAD_TOP + CHG_PCB_T,
                                     WALL + 7.3, CHG_YS + USB_SOCKET_W / 2, BOSS_TOP))
    # Whatever stands on the back of the display board, bar the plug.
    # ASSUMED: nothing within REST + LIP of the board's top edge, which is
    # where the lip lies against it.
    parts["board parts"] = box(PCB_X0 + 3, PCB_Y0 + REST + 0.5, DT - COMP_CLR + 0.2,
                               PCB_X1 - 1, PCB_Y1 - REST - LIP - 0.3, DT)
    return parts


def to_trimesh(m):
    mesh = m.to_mesh()
    return trimesh.Trimesh(vertices=np.asarray(mesh.vert_properties)[:, :3],
                           faces=np.asarray(mesh.tri_verts), process=True)


def solid_at(m, x, y, z):
    return (m ^ Manifold.cube((0.02, 0.02, 0.02), True).translate((x, y, z))).volume() > 1e-7


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent / "out"
    out.mkdir(parents=True, exist_ok=True)
    tub, bezel, clamp = make_tub(), make_bezel(), make_clamp()
    parts = {"tub": tub, "bezel": bezel, "clamp": clamp}

    st = to_trimesh(to_stand(tub + bezel)).bounds
    print(f"box {W:.1f} wide x {H:.1f} up the face x {ZF:.1f} deep; leans {LEAN:.0f} deg")
    print(f"standing: {st[1][1] - st[0][1]:.1f} tall, {st[1][2] - st[0][2]:.1f} deep at the desk, "
          f"{ZF / COS:.1f} deep at the top rear edge's height")
    x0, y0, x1, y1 = window_rect()
    print(f"window {x1 - x0:.1f} x {y1 - y0:.1f}, its left edge {x0:.1f} from the case's left")
    room = BAY_L + 2 * TERM_RECESS - 2 * TERM_T - BUTTON_H
    print(f"spring length with the {CELL_L} mm cell: {room - CELL_L:.1f} "
          f"(free {SPRING_FREE}, solid {SPRING_SOLID})")
    def rim(ys):            # Z of the display board's back, at height ys
        return (DT + H * SIN * COS - SIN * ys) / COS
    print(f"cell axis {CELL_YS:.1f} above the desk, {CELL_ZS:.1f} from the back; "
          f"{rim(CELL_YS) - CELL_ZS - CELL_D / 2:.1f} free between it and the display board, "
          f"{rim(CELL_YS + CELL_D / 2 + 8) - BACK:.1f} deep above it")
    hollow = interior() ^ box(-100, -100, -100, 200, 200, DT)
    free = hollow - tub - clamp
    for sname, part in stand_ins().items():
        if sname not in ("board", "glass", "board parts"):
            free -= part
    print(f"free space inside, with the cell and charger in: {free.volume() / 1000:.0f} cm3")

    ok = True
    for name, m in parts.items():
        t = to_trimesh(m)
        print(f"{name}: volume {m.volume() / 1000:.1f} cm3, watertight "
              f"{t.is_watertight}, pieces {len(m.decompose())}")
        ok &= t.is_watertight and len(m.decompose()) == 1
    for a, b in (("tub", "bezel"), ("tub", "clamp"), ("bezel", "clamp")):
        v = (parts[a] ^ parts[b]).volume()
        print(f"overlap {a}/{b}: {v:.3f} mm3")
        ok &= v < 0.01
    for sname, s in stand_ins().items():
        for name, m in parts.items():
            v = (m ^ s).volume()
            if v > 0.01:
                print(f"CLASH {sname} with {name}: {v:.2f} mm3")
                ok = False

    uz = PAD_TOP + CHG_PCB_T + USB_SOCKET_H / 2
    sp = stand_point
    probes = [
        ("socket opening is open", not solid_at(tub, *sp(WALL / 2, CHG_YS, uz))),
        ("plug recess is open", not solid_at(tub, *sp(0.5, CHG_YS + 5.5, uz))),
        ("web behind the recess", solid_at(tub, *sp(WALL - 0.5, CHG_YS + 5.5, uz))),
        ("upright back behind the charger", solid_at(tub, *sp(WALL + 10, CHG_YS, BACK / 2))),
        ("pad under the socket", solid_at(tub, *sp(WALL + 10, CHG_YS, PAD_TOP - 0.3))),
        ("room for the charger board", not solid_at(tub, *sp(WALL + 24, CHG_YS, PAD_TOP + 0.5))),
        ("room in front of the socket", not solid_at(tub, *sp(WALL + 10, CHG_YS, BOSS_TOP + 6))),
        ("stop behind the charger", solid_at(tub, *sp(CHG_X1 + 0.6, CHG_YS - 6, PAD_TOP + 0.5))),
        ("rail beside the charger", solid_at(tub, *sp(WALL + 24, CHG_YS + CHG_W / 2 + 0.85, PAD_TOP + 1))),
        ("clamp boss pilot", not solid_at(tub, *sp(CLAMP_CX, CHG_YS + BOSS_DY, BOSS_TOP - 2))),
        ("skin behind the boss pilot", solid_at(tub, *sp(CLAMP_CX, CHG_YS + BOSS_DY, 0.4))),
        ("bridge over the clamp's lower end", solid_at(
            tub, *sp(CLAMP_CX, CHG_YS - BOSS_DY, BOSS_TOP + CLAMP_T + 0.25 + BRIDGE_T / 2))),
        ("open under the bridge", not solid_at(tub, *sp(CLAMP_CX, CHG_YS - BOSS_DY, BOSS_TOP - 2))),
        ("post beside the bridge", solid_at(tub, *sp(CLAMP_CX + BOSS / 2 + 1.1, CHG_YS - BOSS_DY, BOSS_TOP - 2))),
        ("vent slot", not solid_at(tub, *sp(WALL + 24, CHG_YS, BACK / 2))),
        ("desk wall under the cell", solid_at(tub, *sp(W / 2, FLOOR / 2, CELL_ZS))),
        ("rear wall behind the cell", solid_at(tub, *sp(W / 2, CELL_YS, BACK / 2))),
        ("hollow where the cell lies", not solid_at(tub, *sp(W / 2, CELL_YS, CELL_ZS))),
        ("hollow in front of the cell", not solid_at(tub, *sp(W / 2, CELL_YS, CELL_ZS + CELL_D / 2 + 5))),
        ("stop in front of the cell", solid_at(tub, *sp(BAY_X0 + 13, FLOOR + 3, CELL_ZS + CELL_D / 2 + 1.0))),
        ("no stop between the two", not solid_at(tub, *sp(W / 2, FLOOR + 3, CELL_ZS + CELL_D / 2 + 1.0))),
        ("cell's end wall", solid_at(tub, *sp(BAY_X0 - 1.5, CELL_YS + 8, CELL_ZS))),
        ("lip under the board's top edge", solid_at(tub, W / 2, CAV_Y1 - LIP + 0.6, DT - 0.4)),
        ("lip is only a lip", not solid_at(tub, W / 2, CAV_Y1 - LIP + 0.6, DT - LIP_T - 3.0)),
        ("sill is only a sill", not solid_at(tub, W / 2, CAV_Y0 - 0.6, DT - SILL_D - 3.0)),
        ("rib round the bottom left screw", solid_at(tub, SCREW_X + 2.0, SCREW_Y, DT - 8)),
        ("no rib beyond that screw", not solid_at(tub, SCREW_X + 5.0, SCREW_Y, DT - 8)),
        ("no heel above the top rear edge", not solid_at(tub, W / 2, H + 0.5, -0.5)),
        ("left terminal well", not solid_at(tub, *sp(BAY_X0 - 0.3, CELL_YS, CELL_ZS))),
        ("right terminal well", not solid_at(tub, *sp(BAY_X1 + 0.3, CELL_YS, CELL_ZS))),
        ("ledge under the terminal", solid_at(tub, *sp(BAY_X0 - 0.3, CELL_YS, CELL_ZS - TERM_H / 2 - 0.5))),
        ("board rests on the bottom wall", solid_at(tub, W / 2, PCB_Y0 + 0.7, DT - 0.1)),
        ("board rests on the top wall", solid_at(tub, W / 2, PCB_Y1 - 0.7, DT - 0.1)),
        ("bezel screw pilot", not solid_at(tub, SCREW_X, SCREW_Y, DT - 5)),
        ("base under the front", solid_at(bezel, W / 2, -ZF * TAN + 2.0, ZF - 1.5)),
        ("chamfer on the front top edge", not solid_at(bezel, W / 2, H - 0.2, ZF - 0.2)),
        ("chamfer on the rear desk edge", not solid_at(tub, *sp(W / 2, 0.2, 0.2))),
        ("chamfer on the front left edge", not solid_at(bezel, 0.2, H / 2, ZF - 0.2)),
        ("chamfer round the front of a fillet", not solid_at(
            bezel, W - CORNER_R + (CORNER_R - 0.25) * 0.7071, H - CORNER_R + (CORNER_R - 0.25) * 0.7071, ZF - 0.2)),
        ("fillet itself untouched", solid_at(
            bezel, W - CORNER_R + (CORNER_R - 0.25) * 0.7071, H - CORNER_R + (CORNER_R - 0.25) * 0.7071, ZF - 2.5)),
        ("no chamfer at the bezel seam", solid_at(tub, 0.2, H / 2, DT - 0.2)),
        ("no base under the box's back edge", not solid_at(tub, W / 2, -0.5, 0.5)),
        ("window is open", not solid_at(bezel, (x0 + x1) / 2, (y0 + y1) / 2, ZF - 0.5)),
        ("face over the glass edge", solid_at(bezel, x0 - 1.5, (y0 + y1) / 2, ZF - 0.5)),
        ("pocket is open", not solid_at(bezel, PCB_X0 + 1, PCB_Y0 + 1, DT + 1)),
    ]
    for label, good in probes:
        if not good:
            print("PROBE FAILED:", label)
            ok = False
    print(f"{len(probes)} probes, {sum(g for _, g in probes)} good")

    # Will it stand? Centre of mass of the printed parts (taken as 40%
    # solid PETG: walls plus light infill) and the bought ones, in the
    # stand frame, then how far it must be tipped to go over the rear or
    # the front edge of what it stands on.
    items = []
    for m in (tub, bezel):
        t = to_trimesh(to_stand(m))
        items.append((t.volume / 1000 * 1.27 * 0.4, t.center_mass))

    def at(x, y, z):        # a case-frame point, in the stand frame
        return to_trimesh(to_stand(box(x - .5, y - .5, z - .5, x + .5, y + .5, z + .5))).center_mass
    items.append((70.0, np.array([BAY_X0 + 2 + CELL_L / 2, CELL_YS, CELL_ZS])))        # cell
    items.append((12.0, at((PCB_X0 + PCB_X1) / 2, (PCB_Y0 + PCB_Y1) / 2, DT + 1)))     # display
    items.append((6.0, at(WALL + 10, H / 2, 8.0)))                                     # charger, XIAO
    mass = sum(w for w, _ in items)
    cg = sum(w * c for w, c in items) / mass
    back_margin = math.degrees(math.atan2(cg[2], cg[1]))
    foot = H * SIN + ZF / COS          # desk contact, rear edge to front edge
    fwd_margin = math.degrees(math.atan2(foot - cg[2], cg[1]))
    print(f"about {mass:.0f} g, standing on {foot:.1f} mm of depth; goes over backwards "
          f"after {back_margin:.0f} deg of tipping, forwards after {fwd_margin:.0f} deg")
    ok &= back_margin > 15 and fwd_margin > 15
    print("checks passed" if ok else "CHECKS FAILED")

    # Each part is written lying as it prints.
    flat = {
        "tub": to_stand(tub),                                               # upright back down
        "bezel": bezel.rotate((0, 180, 0)).translate((W, ZF * TAN, ZF)),     # face down
        "clamp": to_stand(clamp).translate((0, 0, -BOSS_TOP)),
    }
    for name, m in flat.items():
        t = to_trimesh(m)
        assert abs(t.bounds[0][2]) < 1e-6, (name, t.bounds[0])
        t.export(out / f"case29_{name}.stl")
    asm = trimesh.util.concatenate([to_trimesh(m) for m in parts.values()])
    asm.export(out / "case29_assembled.stl")
    print(f"wrote {out}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
