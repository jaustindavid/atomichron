#!/usr/bin/env python3
"""Desk case for a Waveshare 2.9" e-paper module, a XIAO ESP32, the USB-C
charger board and one 21700 cell. It leans back so the display faces up
at whoever is sitting in front of it.

Three printed parts, none needing supports:

  tub    printed on its back. A box open at the front: the cell lies
         along the bottom, the charger stands against the back at the
         left end with its socket through the left side, and the XIAO
         goes in the space above the cell. Its top and bottom walls are
         what the display module's board rests on.
  bezel  printed face down. Window, a pocket for the module, four M3
         holes. Screwed to the tub, it traps the module.
  clamp  a bar screwed across the USB socket, so that plugging and
         unplugging pushes on printed bosses, not on the board's rails.

Why no back cover: everything loads from the front before the bezel goes
on, so the back can be one flat wall on the print bed. The charge port is
the only thing needed from outside.

The box itself is square, so the display, the screws and the cell bay
are all built square to the face. The lean is two wedges added to it: a
thin one under the front, and a heel behind, which fills the space from
the tilted back of the box to an upright plane through its top rear edge.
Seen from the side the clock is a wedge with a vertical back, standing
on the whole depth of the heel and the box.

The heel is also where the tub lies on the print bed, so in printing the
box leans LEAN degrees. That is a gentle overhang for walls, but it would
turn the flat roof of the charge-port opening into a sloped one. So the
charger is the one thing NOT built square to the face: it stands against
the upright back, inside the heel, and its opening prints with a flat
roof as it did on the 7.5" case. It also puts the plug level in use.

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
LEAN = 15.0                   # degrees back from upright
WALL = 3.2
BACK = 1.6                    # the tub's back wall
CORNER_R = 3.0
CHAMFER = 1.0                 # on every sharp outside edge, measured along each face
FACE_T = 1.6                  # bezel in front of the glass
POCKET_D = MOD_STACK + 0.2
POCKET_CLR = 0.3              # round the board
POCKET_EXTRA_R = 1.2          # more at the right end: the ribbon folds round there, proud of the edge
REST = 1.5                    # how far the board's long edges sit on the walls
BORDER_Y = 3.5                # face above and below the board
BORDER_R = 9.0                # face right of the board; holds the screws
WINDOW_GAP = 0.5              # window is this much larger than the lit area; covers the "or less"
BEVEL = 0.8

BAY_W = CELL_D + 0.4
BAY_L = 76.0                  # between end walls; see spring check below
BAY_END_WALL = 2.4
TERM_RECESS = 0.6
TERM_CLR = 0.4
DIVIDER_T, DIVIDER_H = 1.2, 13.4   # keeps the cell out of the space above it

CHG_PAD = 1.2
USB_RECESS_W, USB_RECESS_H = 13.0, 7.5   # for the plug's moulded body
USB_WEB = 1.0
BOSS = 6.4                    # clamp bosses, square
CLAMP_T = 2.4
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
BAY_TOP = BACK + BAY_W                 # cell bay walls stop here
DT = BAY_TOP + COMP_CLR                # tub depth; the board's back lies on it
BZ = FACE_T + POCKET_D                 # bezel thickness
ZF = DT + BZ                           # front of the clock
BAY_X0 = WALL + CHG_L + 0.3 + BAY_END_WALL
BAY_X1 = BAY_X0 + BAY_L                # the tub's right wall starts here
CELL_Y = CAV_Y0 + BAY_W / 2
CELL_Z = BACK + CELL_D / 2 + 0.15
TAN = math.tan(math.radians(LEAN))
SIN, COS = math.sin(math.radians(LEAN)), math.cos(math.radians(LEAN))
# The charger, in the stand frame: flat against the upright back.
CHG_YS = 22.6                          # centre line, above the desk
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


def make_tub():
    m = box(0, 0, 0, W, H, DT) ^ outline(0, DT)
    # One cavity: the wiring zone at the left, the cell bay and the space
    # above it. The right wall is everything beyond the bay.
    m -= box(WALL, CAV_Y0, BACK, BAY_X1, CAV_Y1, DT + 1)

    # Cell bay: an end wall at the left (the tub's own wall is the right
    # one) and a low divider above, both stopping short of the display
    # board so its parts clear them.
    ex0 = BAY_X0 - BAY_END_WALL
    m += box(ex0, CAV_Y0, BACK, BAY_X0, CAV_Y0 + BAY_W + DIVIDER_T, BAY_TOP)
    m += box(ex0, CAV_Y0 + BAY_W, BACK, BAY_X1, CAV_Y0 + BAY_W + DIVIDER_T, BACK + DIVIDER_H)
    hw = (TERM_W + TERM_CLR) / 2
    for xa, xb in ((BAY_X0 - TERM_RECESS, BAY_X0 + 0.01), (BAY_X1 - 0.01, BAY_X1 + TERM_RECESS)):
        # Terminal well: slides in from the open front, sits on a ledge so
        # its centre is on the cell's axis.
        m -= box(xa, CELL_Y - hw, CELL_Z - TERM_H / 2 - 0.2, xb, CELL_Y + hw, DT + 1)
    # Let the left terminal's tail and wire out over its end wall. (The
    # right one comes up in the 4 mm between the wall top and the board.)
    m -= box(ex0 - 1, CELL_Y - 2.5, BAY_TOP - 5, BAY_X0, CELL_Y + 2.5, DT + 1)

    m += base(0, DT) + heel()

    # Charger bay. Everything from here to the end of the charger is in
    # the stand frame: upright back wall BACK thick, and the board flat
    # against it. First open the way from the box's cavity back into the
    # heel, only behind the wiring zone, so the heel beyond the board's
    # inner end is left as its stop.
    chw = CHG_W / 2 + 0.25
    reach = BOSS_DY + BOSS / 2 + 0.3
    m -= from_stand(box(WALL, CHG_YS - reach, BACK, CHG_X1, CHG_YS + reach, 60)) \
        ^ box(WALL, CAV_Y0, -2 * H, CHG_X1, CAV_Y1, BACK + 0.01)
    # A pad under the socket end, a rail each side.
    rail_top = PAD_TOP + 3.0
    feat = box(WALL, CHG_YS - chw, BACK - 0.5, WALL + 20, CHG_YS + chw, PAD_TOP)
    feat += box(WALL, CHG_YS - chw - 1.2, BACK - 0.5, CHG_X1, CHG_YS - chw, rail_top)
    feat += box(WALL, CHG_YS + chw, BACK - 0.5, CHG_X1, CHG_YS + chw + 1.2, rail_top)
    # Bosses for the clamp bar, level with the top of the socket.
    cuts = Manifold()
    for sgn in (-1, 1):
        by = CHG_YS + sgn * BOSS_DY
        feat += box(CLAMP_CX - BOSS / 2, by - BOSS / 2, BACK - 0.5,
                    CLAMP_CX + BOSS / 2, by + BOSS / 2, BOSS_TOP)
        cuts += cyl(CLAMP_CX, by, 0.8, BOSS_TOP + 1, SCREW_PILOT_D)
    # Socket opening, and outside it a recess for the plug's moulded body.
    uz = PAD_TOP + CHG_PCB_T + USB_SOCKET_H / 2
    cuts += box(-1, CHG_YS - USB_RECESS_W / 2, uz - USB_RECESS_H / 2,
                WALL - USB_WEB, CHG_YS + USB_RECESS_W / 2, uz + USB_RECESS_H / 2)
    cuts += box(-1, CHG_YS - USB_SOCKET_W / 2 - 0.3, uz - USB_SOCKET_H / 2 - 0.3,
                WALL + 1, CHG_YS + USB_SOCKET_W / 2 + 0.3, uz + USB_SOCKET_H / 2 + 0.3)
    # Vent slots through the upright back, behind the charger's inner end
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
    """In place: across the two bosses and the top of the socket."""
    y0, y1 = CHG_YS - BOSS_DY - BOSS / 2, CHG_YS + BOSS_DY + BOSS / 2
    m = box(CLAMP_CX - BOSS / 2, y0, BOSS_TOP, CLAMP_CX + BOSS / 2, y1, BOSS_TOP + CLAMP_T)
    for s in (-1, 1):
        m -= cyl(CLAMP_CX, CHG_YS + s * BOSS_DY, BOSS_TOP - 1, BOSS_TOP + CLAMP_T + 1, SCREW_CLEAR_D)
    return from_stand(m)


def stand_ins():
    """The bought parts, for interference checks only."""
    parts = {}
    parts["board"] = box(PCB_X0, PCB_Y0, DT, PCB_X1, PCB_Y1, DT + MOD_PCB_T)
    parts["glass"] = box(PCB_X0 + 5, PCB_Y0 + 0.65, DT + MOD_PCB_T,
                         PCB_X0 + 84, PCB_Y1 - 0.65, DT + MOD_STACK)
    x0 = BAY_X0 + BUTTON_H + TERM_T
    parts["cell"] = Manifold.cylinder(CELL_L, CELL_D / 2, CELL_D / 2, 64) \
        .rotate((0, 90, 0)).translate((x0, CELL_Y, CELL_Z))
    parts["charger"] = from_stand(box(WALL, CHG_YS - CHG_W / 2, PAD_TOP,
                                      WALL + CHG_L, CHG_YS + CHG_W / 2, PAD_TOP + CHG_PCB_T))
    parts["socket"] = from_stand(box(WALL, CHG_YS - USB_SOCKET_W / 2, PAD_TOP + CHG_PCB_T,
                                     WALL + 7.3, CHG_YS + USB_SOCKET_W / 2, BOSS_TOP))
    # Whatever stands on the back of the display board, bar the plug.
    parts["board parts"] = box(PCB_X0 + 3, PCB_Y0 + REST + 0.5, DT - COMP_CLR + 0.2,
                               PCB_X1 - 1, PCB_Y1 - REST - 0.5, DT)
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
    print(f"space above the cell: {BAY_X1 - BAY_X0:.1f} x {CAV_Y1 - CAV_Y0 - BAY_W - DIVIDER_T:.1f} "
          f"x {DT - BACK:.1f} deep (a XIAO is 21 x 17.8, so it goes in on edge)")
    clamp_front = stand_point(0, CHG_YS + BOSS_DY, BOSS_TOP + CLAMP_T)[2]
    print(f"wiring zone: {BAY_X0 - BAY_END_WALL - WALL:.1f} wide; at least "
          f"{DT - clamp_front:.1f} deep between the clamp and the display board")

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
        ("room above the socket to the cavity", not solid_at(tub, *sp(WALL + 10, CHG_YS, BOSS_TOP + 6))),
        ("stop behind the charger", solid_at(tub, *sp(CHG_X1 + 0.6, CHG_YS - 6, PAD_TOP + 0.5))),
        ("rail beside the charger", solid_at(tub, *sp(WALL + 24, CHG_YS + CHG_W / 2 + 0.85, PAD_TOP + 1))),
        ("clamp boss pilot", not solid_at(tub, *sp(CLAMP_CX, CHG_YS + BOSS_DY, BOSS_TOP - 2))),
        ("skin behind the boss pilot", solid_at(tub, *sp(CLAMP_CX, CHG_YS + BOSS_DY, 0.4))),
        ("vent slot", not solid_at(tub, *sp(WALL + 24, CHG_YS, BACK / 2))),
        ("heel behind the cell", solid_at(tub, W / 2, CELL_Y, -2.0)),
        ("no heel above the top rear edge", not solid_at(tub, W / 2, H + 0.5, -0.5)),
        ("left terminal well", not solid_at(tub, BAY_X0 - 0.3, CELL_Y, CELL_Z)),
        ("right terminal well", not solid_at(tub, BAY_X1 + 0.3, CELL_Y, CELL_Z)),
        ("ledge under the terminal", solid_at(tub, BAY_X0 - 0.3, CELL_Y, CELL_Z - TERM_H / 2 - 0.5)),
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
    items.append((70.0, at(BAY_X0 + 2 + CELL_L / 2, CELL_Y, CELL_Z)))                  # cell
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
