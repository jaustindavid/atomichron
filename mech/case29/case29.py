#!/usr/bin/env python3
"""Desk case for a Waveshare 2.9" e-paper module, a XIAO ESP32, the USB-C
charger board and one 21700 cell. It leans back so the display faces up
at whoever is sitting in front of it.

Three printed parts, none needing supports:

  tub    printed back down. A box open at the front: the cell lies along
         the bottom, the charger lies flat on the back wall at the left
         end with its socket through the left side, and the XIAO goes in
         the space above the cell. Its top and bottom walls are what the
         display module's board rests on.
  bezel  printed face down. Window, a pocket for the module, four M3
         holes. Screwed to the tub, it traps the module.
  clamp  a bar screwed across the USB socket, so that plugging and
         unplugging pushes on printed bosses, not on the board's rails.

Why no back cover: everything loads from the front before the bezel goes
on, so the back can be one flat wall on the print bed. The charge port is
the only thing needed from outside.

The lean comes from the bottom, which is cut on a slope: set down on it,
the case tips back by LEAN degrees. It cannot come from a foot behind the
back wall, which is flat on the bed.

Frame used throughout: looking at the FRONT of the clock, x to the right,
y up, z towards you. z = 0 is the back of the tub. y = 0 is the bottom of
the box before the sloped base is added below it.

THE MODULE'S NUMBERS ARE FROM THE DATA SHEET AND FROM MEMORY, not yet
from the part. Check the ones marked CHECK before printing.

Run:  mech/.venv/bin/python mech/case29/case29.py [out_dir]
"""
import math
import sys
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, JoinType, Manifold

# ---- the display module (front view) -------------------------------------
MOD_W, MOD_H = 89.5, 38.0     # CHECK board outline
MOD_PCB_T = 1.6
MOD_STACK = 2.8               # CHECK back of the board to the front of the glass
ACT_W, ACT_H = 66.9, 29.06    # lit area
ACT_X0 = 9.7                  # CHECK board's left edge to the lit area
ACT_Y0 = (MOD_H - ACT_H) / 2  # CHECK board's bottom edge to the lit area
COMP_CLR = 4.0                # CHECK tallest part on the back of the board, bar the plug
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
LEAN = 12.0                   # degrees back from upright
WALL = 3.2
BACK = 1.6                    # the tub's back wall
CORNER_R = 3.0
FACE_T = 1.6                  # bezel in front of the glass
POCKET_D = MOD_STACK + 0.2
POCKET_CLR = 0.3              # round the board
POCKET_EXTRA_R = 0.7          # more at the right end, where the ribbon folds round
REST = 1.5                    # how far the board's long edges sit on the walls
BORDER_Y = 3.5                # face above and below the board
BORDER_R = 9.0                # face right of the board; holds the screws
WINDOW_GAP = 0.5              # window is this much larger than the lit area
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
CHG_Y = (CAV_Y0 + CAV_Y1) / 2          # charger centre line
PAD_TOP = BACK + CHG_PAD
BOSS_TOP = PAD_TOP + CHG_PCB_T + USB_SOCKET_H     # level with the socket's top
BOSS_DY = CHG_W / 2 + 0.25 + 1.2 + BOSS / 2       # boss centres, from CHG_Y
CLAMP_CX = WALL + CLAMP_X
TAN = math.tan(math.radians(LEAN))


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
    pts = [(-ZF, -ZF * TAN), (0.0, 0.0), (-ZF, 0.0)]
    cs = CrossSection([pts])
    if cs.area() < 0:
        cs = CrossSection([pts[::-1]])
    wedge = cs.extrude(W).rotate((0, 90, 0))
    return wedge ^ box(-1, -ZF, z0, W + 1, 1, z1)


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

    # Charger, flat on the back wall with its socket through the left
    # side: a pad under the socket end, a rail each side, and the cell
    # bay's end wall (lengthened) as the stop behind it.
    chw = CHG_W / 2 + 0.25
    rail_top = PAD_TOP + 3.0
    m += box(WALL, CHG_Y - chw, BACK, WALL + 20, CHG_Y + chw, PAD_TOP)
    m += box(WALL, CHG_Y - chw - 1.2, BACK, WALL + CHG_L + 0.3, CHG_Y - chw, rail_top)
    m += box(WALL, CHG_Y + chw, BACK, WALL + CHG_L + 0.3, CHG_Y + chw + 1.2, rail_top)
    m += box(ex0, CAV_Y0, BACK, ex0 + 1.2, CHG_Y + chw + 1.2, rail_top)
    # Bosses for the clamp bar, level with the top of the socket.
    for s in (-1, 1):
        by = CHG_Y + s * BOSS_DY
        m += box(CLAMP_CX - BOSS / 2, by - BOSS / 2, BACK, CLAMP_CX + BOSS / 2, by + BOSS / 2, BOSS_TOP)
        m -= cyl(CLAMP_CX, by, 0.8, BOSS_TOP + 1, SCREW_PILOT_D)
    # Socket opening, and outside it a recess for the plug's moulded body.
    uz = PAD_TOP + CHG_PCB_T + USB_SOCKET_H / 2
    m -= box(-1, CHG_Y - USB_RECESS_W / 2, uz - USB_RECESS_H / 2,
             WALL - USB_WEB, CHG_Y + USB_RECESS_W / 2, uz + USB_RECESS_H / 2)
    m -= box(-1, CHG_Y - USB_SOCKET_W / 2 - 0.3, uz - USB_SOCKET_H / 2 - 0.3,
             WALL + 1, CHG_Y + USB_SOCKET_W / 2 + 0.3, uz + USB_SOCKET_H / 2 + 0.3)
    # Vent slots through the back wall, under the charger's inner end
    # where it overhangs the pad. The charge light shows through them.
    for dy in (-4.0, 0.0, 4.0):
        m -= box(WALL + 21, CHG_Y + dy - 0.8, -1, WALL + 27, CHG_Y + dy + 0.8, BACK + 0.01)

    for x, y in screws():
        m -= cyl(x, y, DT - SCREW_PILOT_DEPTH, DT + 1, SCREW_PILOT_D)
    return m + base(0, DT)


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
    return m + base(DT, ZF)


def make_clamp():
    """In place: across the two bosses and the top of the socket."""
    y0, y1 = CHG_Y - BOSS_DY - BOSS / 2, CHG_Y + BOSS_DY + BOSS / 2
    m = box(CLAMP_CX - BOSS / 2, y0, BOSS_TOP, CLAMP_CX + BOSS / 2, y1, BOSS_TOP + CLAMP_T)
    for s in (-1, 1):
        m -= cyl(CLAMP_CX, CHG_Y + s * BOSS_DY, BOSS_TOP - 1, BOSS_TOP + CLAMP_T + 1, SCREW_CLEAR_D)
    return m


def stand_ins():
    """The bought parts, for interference checks only."""
    parts = {}
    parts["board"] = box(PCB_X0, PCB_Y0, DT, PCB_X1, PCB_Y1, DT + MOD_PCB_T)
    parts["glass"] = box(PCB_X0 + 5, PCB_Y0 + 0.65, DT + MOD_PCB_T,
                         PCB_X0 + 84, PCB_Y1 - 0.65, DT + MOD_STACK)
    x0 = BAY_X0 + BUTTON_H + TERM_T
    parts["cell"] = Manifold.cylinder(CELL_L, CELL_D / 2, CELL_D / 2, 64) \
        .rotate((0, 90, 0)).translate((x0, CELL_Y, CELL_Z))
    parts["charger"] = box(WALL, CHG_Y - CHG_W / 2, PAD_TOP,
                           WALL + CHG_L, CHG_Y + CHG_W / 2, PAD_TOP + CHG_PCB_T)
    parts["socket"] = box(WALL, CHG_Y - USB_SOCKET_W / 2, PAD_TOP + CHG_PCB_T,
                          WALL + 7.3, CHG_Y + USB_SOCKET_W / 2, BOSS_TOP)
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

    print(f"outside {W:.1f} wide x {H:.1f} tall x {ZF:.1f} deep, "
          f"plus a base {ZF * TAN:.1f} deep at the front; leans {LEAN:.0f} deg")
    x0, y0, x1, y1 = window_rect()
    print(f"window {x1 - x0:.1f} x {y1 - y0:.1f}, its left edge {x0:.1f} from the case's left")
    room = BAY_L + 2 * TERM_RECESS - 2 * TERM_T - BUTTON_H
    print(f"spring length with the {CELL_L} mm cell: {room - CELL_L:.1f} "
          f"(free {SPRING_FREE}, solid {SPRING_SOLID})")
    print(f"space above the cell: {BAY_X1 - BAY_X0:.1f} x {CAV_Y1 - CAV_Y0 - BAY_W - DIVIDER_T:.1f} "
          f"x {DT - BACK:.1f} deep (a XIAO is 21 x 17.8, so it goes in on edge)")
    print(f"wiring zone: {BAY_X0 - BAY_END_WALL - WALL:.1f} wide; "
          f"{DT - BOSS_TOP - CLAMP_T:.1f} deep in front of the clamp")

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
    probes = [
        ("socket opening is open", not solid_at(tub, WALL / 2, CHG_Y, uz)),
        ("plug recess is open", not solid_at(tub, 0.5, CHG_Y + 5.5, uz)),
        ("web behind the recess", solid_at(tub, WALL - 0.5, CHG_Y + 5.5, uz)),
        ("left terminal well", not solid_at(tub, BAY_X0 - 0.3, CELL_Y, CELL_Z)),
        ("right terminal well", not solid_at(tub, BAY_X1 + 0.3, CELL_Y, CELL_Z)),
        ("ledge under the terminal", solid_at(tub, BAY_X0 - 0.3, CELL_Y, CELL_Z - TERM_H / 2 - 0.5)),
        ("board rests on the bottom wall", solid_at(tub, W / 2, PCB_Y0 + 0.7, DT - 0.1)),
        ("board rests on the top wall", solid_at(tub, W / 2, PCB_Y1 - 0.7, DT - 0.1)),
        ("clamp boss pilot", not solid_at(tub, CLAMP_CX, CHG_Y + BOSS_DY, BOSS_TOP - 2)),
        ("skin under the boss pilot", solid_at(tub, CLAMP_CX, CHG_Y + BOSS_DY, 0.4)),
        ("bezel screw pilot", not solid_at(tub, SCREW_X, SCREW_Y, DT - 5)),
        ("vent slot", not solid_at(tub, WALL + 24, CHG_Y, BACK / 2)),
        ("base under the front", solid_at(bezel, W / 2, -ZF * TAN + 1.0, ZF - 0.5)),
        ("no base under the back", not solid_at(tub, W / 2, -0.5, 0.5)),
        ("window is open", not solid_at(bezel, (x0 + x1) / 2, (y0 + y1) / 2, ZF - 0.5)),
        ("face over the glass edge", solid_at(bezel, x0 - 1.5, (y0 + y1) / 2, ZF - 0.5)),
        ("pocket is open", not solid_at(bezel, PCB_X0 + 1, PCB_Y0 + 1, DT + 1)),
    ]
    for label, good in probes:
        if not good:
            print("PROBE FAILED:", label)
            ok = False
    print(f"{len(probes)} probes, {sum(g for _, g in probes)} good")

    # Will it stand? Centre of mass of the printed parts (taken as 60%
    # solid PETG) and the bought ones, then how much further back it would
    # have to tip before going over its back bottom edge.
    items = []
    for m in (tub, bezel):
        t = to_trimesh(m)
        items.append((t.volume / 1000 * 1.27 * 0.6, t.center_mass))
    items.append((70.0, np.array([BAY_X0 + 2 + CELL_L / 2, CELL_Y, CELL_Z])))          # cell
    items.append((12.0, np.array([(PCB_X0 + PCB_X1) / 2, (PCB_Y0 + PCB_Y1) / 2, DT + 1])))  # display
    items.append((6.0, np.array([WALL + 10, CHG_Y, 8.0])))                              # charger, XIAO
    mass = sum(w for w, _ in items)
    cg = sum(w * c for w, c in items) / mass
    back_margin = math.degrees(math.atan2(cg[2], cg[1])) - LEAN
    front = np.array([ZF, -ZF * TAN])
    fwd_margin = math.degrees(math.atan2(front[0] - cg[2], cg[1] - front[1])) + LEAN
    print(f"about {mass:.0f} g; tips over backwards after {back_margin:.0f} deg more, "
          f"forwards after {fwd_margin:.0f} deg")
    ok &= back_margin > 10
    print("checks passed" if ok else "CHECKS FAILED")

    # Each part is written lying as it prints.
    flat = {
        "tub": tub.translate((0, ZF * TAN, 0)),                              # back down
        "bezel": bezel.rotate((0, 180, 0)).translate((W, ZF * TAN, ZF)),     # face down
        "clamp": clamp.translate((0, 0, -BOSS_TOP)),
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
